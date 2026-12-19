# -*- coding: utf-8 -*-
"""WiFi（原厂 Mambo WiFi WebSocket /ws）通道：ELRS 参数配置与无线刷写。

仅用 Python 标准库实现 RFC6455 客户端，功能对应原离线网页工具：
  连接握手（自动 0x7C→0x32）、读取设备信息与配置、保存配置、清空短语、
  重启 ELRS / 切回原厂 TBS、WiFi OTA 刷写本地固件（CRC32 + 分片 ACK 校验）。
"""
from __future__ import annotations

import base64
import hashlib
import os
import queue
import socket
import struct
import threading
import time
from typing import Callable

from . import crsf

Log = Callable[[str], None]
Progress = Callable[[int, int], None]

RATE_NAMES = ["F1000", "F500", "D500", "D250", "500Hz", "333Hz Full",
              "250Hz", "150Hz", "100Hz Full", "50Hz"]
TLM_NAMES = ["Std", "Off", "1:128", "1:64", "1:32", "1:16", "1:8", "1:4", "1:2", "Race"]
POWER_NAMES = ["10 mW", "25 mW", "50 mW", "100 mW", "250 mW", "500 mW", "1000 mW"]
FULLRES_RATES = (5, 8)  # 333Hz Full / 100Hz Full（OTA8）


class WifiError(RuntimeError):
    pass


# ---------------------------------------------------------------------- WebSocket
class WebSocket:
    GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

    def __init__(self, url: str, timeout: float = 5.0) -> None:
        if not url.startswith("ws://"):
            raise WifiError("only ws:// supported: " + url)
        rest = url[5:]
        hostport, _, path = rest.partition("/")
        self.path = "/" + path if path else "/"
        if ":" in hostport:
            host, port = hostport.rsplit(":", 1)
            self.host, self.port = host, int(port)
        else:
            self.host, self.port = hostport, 80
        self.timeout = timeout
        self.sock: socket.socket | None = None

    def connect(self) -> None:
        self.sock = socket.create_connection((self.host, self.port), timeout=self.timeout)
        self.sock.settimeout(self.timeout)
        key = base64.b64encode(os.urandom(16)).decode()
        req = (
            "GET %s HTTP/1.1\r\nHost: %s:%d\r\nUpgrade: websocket\r\n"
            "Connection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n" % (self.path, self.host, self.port, key)
        )
        self.sock.sendall(req.encode("ascii"))
        resp = b""
        while b"\r\n\r\n" not in resp:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise WifiError("ws_handshake_closed")
            resp += chunk
            if len(resp) > 16384:
                raise WifiError("ws_handshake_too_large")
        head = resp.split(b"\r\n\r\n", 1)[0].decode("latin1", "replace")
        if " 101 " not in head.split("\r\n", 1)[0] + " ":
            raise WifiError("ws_handshake_rejected: " + head.split("\r\n", 1)[0])
        accept = base64.b64encode(hashlib.sha1((key + self.GUID).encode()).digest()).decode()
        if accept not in head:
            raise WifiError("ws_bad_accept")
        self._rxbuf = resp.split(b"\r\n\r\n", 1)[1]
        # 握手完成后改为阻塞读取：空闲不是断线，请求超时由 _wait 控制
        self.sock.settimeout(None)

    def close(self) -> None:
        if self.sock is not None:
            try:
                self.sock.shutdown(socket.SHUT_RDWR)  # 唤醒阻塞中的接收线程
            except OSError:
                pass
            try:
                self.sock.close()
            except OSError:
                pass
            self.sock = None

    def _send_frame(self, opcode: int, payload: bytes) -> None:
        if self.sock is None:
            raise WifiError("ws_not_connected")
        header = bytearray([0x80 | opcode])
        n = len(payload)
        if n < 126:
            header.append(0x80 | n)
        elif n < 65536:
            header.append(0x80 | 126)
            header += struct.pack(">H", n)
        else:
            header.append(0x80 | 127)
            header += struct.pack(">Q", n)
        mask = os.urandom(4)
        header += mask
        masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        self.sock.sendall(bytes(header) + masked)

    def send_binary(self, payload: bytes) -> None:
        self._send_frame(0x2, payload)

    def _read_exact(self, n: int) -> bytes:
        if self.sock is None:
            raise WifiError("ws_not_connected")
        while len(self._rxbuf) < n:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise WifiError("ws_closed")
            self._rxbuf += chunk
        out, self._rxbuf = self._rxbuf[:n], self._rxbuf[n:]
        return out

    def recv_message(self) -> tuple[int, bytes]:
        """返回 (opcode, payload)；自动应答 ping、处理分片。"""
        opcode = 0
        payload = bytearray()
        while True:
            hdr = self._read_exact(2)
            fin = bool(hdr[0] & 0x80)
            op = hdr[0] & 0x0F
            masked = bool(hdr[1] & 0x80)
            n = hdr[1] & 0x7F
            if n == 126:
                n = struct.unpack(">H", self._read_exact(2))[0]
            elif n == 127:
                n = struct.unpack(">Q", self._read_exact(8))[0]
            if n > 1024 * 1024:
                raise WifiError("ws_frame_too_large")
            mask = self._read_exact(4) if masked else b""
            data = self._read_exact(n)
            if masked:
                data = bytes(b ^ mask[i % 4] for i, b in enumerate(data))
            if op == 0x9:
                self._send_frame(0xA, data)
                continue
            if op == 0xA:
                continue
            if op == 0x8:
                raise WifiError("ws_closed_by_peer")
            if op:
                opcode = op
            payload += data
            if fin:
                return opcode, bytes(payload)


# ---------------------------------------------------------------------- OTA 客户端
class WifiOta:
    def __init__(self, log: Log, verbose: Log | None = None,
                 on_drop: Callable[[], None] | None = None) -> None:
        self.log = log
        self.verbose = verbose or (lambda s: None)
        self.on_drop = on_drop or (lambda: None)
        self.ws: WebSocket | None = None
        self.parser = crsf.StreamParser()
        self.active_type = crsf.TYPE_MSPW
        self._rx_thread: threading.Thread | None = None
        self._running = False
        # 每个请求一个独立的单元素队列 + 期望命令，发送前注册，避免快速应答被清除
        self._waiter: tuple[str, int, queue.Queue] | None = None
        self._lock = threading.Lock()
        self.connected = False
        self.config: dict = {}

    # ------------------------------------------------------------ 连接
    def connect(self, url: str, mode: str = "auto", timeout: float = 5.0) -> bool:
        self.close()
        self.parser.reset()
        self.ws = WebSocket(url, timeout=timeout)
        self.ws.connect()
        self.log("WebSocket connected: " + url)
        self._running = True
        self._rx_thread = threading.Thread(target=self._rx_loop, daemon=True)
        self._rx_thread.start()
        ok = self.probe(mode)
        if not ok:
            self.close()
        return ok

    def close(self) -> None:
        self._running = False
        self.connected = False
        if self.ws is not None:
            self.ws.close()
            self.ws = None
        self._fail_waiter("ws_closed")
        if self._rx_thread is not None and self._rx_thread.is_alive():
            self._rx_thread.join(timeout=2.0)
        self._rx_thread = None

    def _rx_loop(self) -> None:
        ws = self.ws
        while self._running and ws is not None:
            try:
                opcode, payload = ws.recv_message()
            except Exception as exc:  # noqa: BLE001
                if self._running:
                    self.log("WS rx stopped: %s" % exc)
                    self._fail_waiter("ws_closed")
                    self.on_drop()
                self.connected = False
                break
            if opcode == 0x1:
                self.log("WS text: " + payload.decode("utf-8", "replace")[:200])
                continue
            if opcode != 0x2:
                continue
            for frame in self.parser.feed(payload):
                self._on_frame(frame)

    def _on_frame(self, frame: bytes) -> None:
        if len(frame) < 6:
            return
        ftype, dest, orig = frame[2], frame[3], frame[4]
        self.verbose("RX type=0x%02X dest=0x%02X orig=0x%02X [%s]" % (
            ftype, dest, orig, frame.hex(" ")))
        waiter = self._waiter
        if ftype == crsf.TYPE_INFO and orig == crsf.ADDR_TX:
            name = frame[5:-1].split(b"\x00", 1)[0].decode("utf-8", "replace")
            if waiter and waiter[0] == "info":
                try:
                    waiter[2].put_nowait(("info", name))
                except queue.Full:
                    pass
            return
        if (ftype in (crsf.TYPE_MSPR, crsf.TYPE_DIRECT_COMMAND)
                and orig == crsf.ADDR_TX and len(frame) >= 8
                and frame[5] == crsf.OTA_CRSF_MAGIC):
            if not (waiter and waiter[0] == "ota"):
                return
            pay = frame[7:-1]
            # 固件应答首字节恒为对应 cmd（见 flash_ota.c），丢弃迟到/错位的 ACK
            if pay and pay[0] != waiter[1]:
                self.verbose("ignore ACK cmd=0x%02X expect=0x%02X" % (pay[0], waiter[1]))
                return
            try:
                waiter[2].put_nowait(("ota", ftype, frame[6], pay))
            except queue.Full:
                pass

    def _fail_waiter(self, reason: str) -> None:
        waiter = self._waiter
        if waiter is not None:
            try:
                waiter[2].put_nowait(("error", reason))
            except queue.Full:
                pass

    def _require_ws(self) -> WebSocket:
        if self.ws is None:
            raise WifiError("ws_not_connected")
        return self.ws

    # ------------------------------------------------------------ 请求
    def ota_request(self, cmd: int, payload: bytes = b"", timeout: float = 1.5,
                    force_type: int | None = None):
        with self._lock:
            ws = self._require_ws()
            ftype = force_type or self.active_type
            q: queue.Queue = queue.Queue(maxsize=1)
            self._waiter = ("ota", cmd, q)   # 发送前注册，快速应答不会被清除
            try:
                ws.send_binary(crsf.ota_frame(ftype, cmd, payload))
                item = q.get(timeout=timeout)
            except queue.Empty:
                raise WifiError("timeout_cmd_0x%02X" % cmd) from None
            finally:
                self._waiter = None
        if item[0] == "error":
            raise WifiError(item[1])
        _, rsp_type, status, pay = item
        return rsp_type, status, pay

    def device_ping(self, dest: int = 0x00, timeout: float = 0.9) -> str:
        with self._lock:
            ws = self._require_ws()
            q: queue.Queue = queue.Queue(maxsize=1)
            self._waiter = ("info", 0, q)
            try:
                ws.send_binary(crsf.crsf_ping(dest))
                item = q.get(timeout=timeout)
            except queue.Empty:
                raise WifiError("ping_timeout_0x%02X" % dest) from None
            finally:
                self._waiter = None
        if item[0] == "error":
            raise WifiError(item[1])
        return item[1]

    # ------------------------------------------------------------ 握手与配置
    def probe(self, mode: str = "auto") -> bool:
        for dest in (0x00, crsf.ADDR_TX):
            try:
                name = self.device_ping(dest)
                self.log("link OK (dest=0x%02X): %s" % (dest, name))
                break
            except WifiError as exc:
                self.log("ping 0x%02X: %s" % (dest, exc))
        candidates = {"msp": [crsf.TYPE_MSPW], "cmd": [crsf.TYPE_DIRECT_COMMAND]}.get(
            mode, [crsf.TYPE_MSPW, crsf.TYPE_DIRECT_COMMAND])
        for ft in candidates:
            try:
                _, status, pay = self.ota_request(crsf.CMD_PING, b"", 1.2, force_type=ft)
            except WifiError as exc:
                self.log("0x%02X no response: %s" % (ft, exc))
                continue
            if status == crsf.RSP_ACK:
                self.active_type = ft
                self.config = self.parse_ping(pay)
                self.connected = True
                self.log("OTA handshake OK via CRSF 0x%02X" % ft)
                return True
        self.connected = False
        return False

    @staticmethod
    def parse_ping(pay: bytes) -> dict:
        cfg: dict = {"raw": pay.hex(" ")}
        if len(pay) < 48 or pay[0] != crsf.CMD_PING:
            return cfg
        cfg["version"] = "%d.%d.%d" % (pay[1], pay[2], pay[3])
        cfg["uid"] = " ".join("%02X" % b for b in pay[4:10])
        cfg["rate"], cfg["tlm"], cfg["sw"], cfg["pwr"] = pay[10], pay[11], pay[12], pay[13]
        cfg["max_kb"] = pay[14]
        flags = pay[15]
        cfg["recovery"] = bool(flags & 0x80)
        cfg["has_phrase"] = bool(flags & 1)
        cfg["dyn"] = 1 if flags & 2 else 0
        cfg["mm"] = 1 if flags & 4 else 0
        cfg["ant"] = 1 if flags & 8 else 0
        cfg["phrase"] = pay[16:48].split(b"\x00", 1)[0].decode("utf-8", "replace")
        return cfg

    def read_config(self) -> dict:
        _, status, pay = self.ota_request(crsf.CMD_PING, b"", 1.5)
        if status != crsf.RSP_ACK:
            raise WifiError("ping_nack")
        self.config = self.parse_ping(pay)
        return self.config

    def save_config(self, cfg: dict, clear_phrase: bool = False) -> bytes:
        phrase = "" if clear_phrase else cfg.get("phrase", "").strip()
        pb = phrase.encode("utf-8")[:31]
        sw = int(cfg.get("sw", 0)) & 0x03
        mm = 0x20 if int(cfg.get("mm", 0)) else 0
        ant = 0x80 if int(cfg.get("ant", 0)) else 0
        pwr = int(cfg.get("pwr", 1)) & 0x0F
        dyn = 0x40 if int(cfg.get("dyn", 0)) else 0
        pay = bytearray(5 + (0 if clear_phrase else len(pb)))
        pay[0] = int(cfg.get("rate", 6))
        pay[1] = int(cfg.get("tlm", 0))
        pay[2] = sw | 0x10 | mm | 0x40 | ant
        pay[3] = pwr | 0x80 | dyn
        pay[4] = 0xFF if clear_phrase else len(pb)
        if not clear_phrase:
            pay[5:] = pb
        _, status, rsp = self.ota_request(crsf.CMD_SET_CFG, bytes(pay), 2.5)
        if status != crsf.RSP_ACK:
            raise WifiError("save_nack code=%s" % (rsp[1] if len(rsp) > 1 else "?"))
        return rsp

    def reboot(self, target: str) -> None:
        cmd = crsf.CMD_REBOOT_TBS if target == "tbs" else crsf.CMD_REBOOT_ELRS
        self.ota_request(cmd, b"", 1.5)

    # ------------------------------------------------------------ 刷写
    def _ota_begin(self, size: int, crc: int) -> None:
        begin = struct.pack("<III", crsf.ELRS_MAGIC, size, crc)
        _, status, pay = self.ota_request(crsf.CMD_OTA_BEGIN, begin, 3.0)
        if status != crsf.RSP_ACK:
            raise WifiError("ota_begin_nack code=%s" % (pay[1] if len(pay) > 1 else "?"))

    def flash(self, image: bytes, progress: Progress | None = None,
              retries: int = 5) -> None:
        progress = progress or (lambda a, b: None)
        crc = crsf.crc32_std(image)
        self.log("OTA_BEGIN %d B crc32=0x%08X" % (len(image), crc))
        self._ota_begin(len(image), crc)
        for off in range(0, len(image), crsf.CHUNK):
            end = min(off + crsf.CHUNK, len(image))
            pay = struct.pack("<I", off) + image[off:end]
            acked = False
            for attempt in range(1, retries + 1):
                try:
                    # 首片等待必须短于固件侧 5 s 的会话等待，否则设备已退出会话
                    _, status, rsp = self.ota_request(
                        crsf.CMD_OTA_CHUNK, pay, 4.0 if off == 0 else 1.8)
                    if (status == crsf.RSP_ACK and len(rsp) >= 5
                            and rsp[0] == crsf.CMD_OTA_CHUNK):
                        ack_off = struct.unpack("<I", rsp[1:5])[0]
                        if ack_off == off:
                            acked = True
                            break
                        self.log("chunk @0x%X ack offset 0x%X, retry %d" % (off, ack_off, attempt))
                        continue
                    self.log("chunk @0x%X NACK, retry %d" % (off, attempt))
                except WifiError as exc:
                    self.log("chunk @0x%X %s, retry %d" % (off, exc, attempt))
                    if off == 0:
                        # 首片丢失可能已让固件退出 OTA 会话：重新 BEGIN（会话内 BEGIN 会安全复位进度）
                        self.log("first chunk lost: re-sending OTA_BEGIN")
                        self._ota_begin(len(image), crc)
            if not acked:
                raise WifiError("chunk_failed@0x%X" % off)
            progress(end, len(image))
        self.log("OTA_FINISH, waiting CRC32 check")
        _, status, pay = self.ota_request(crsf.CMD_OTA_FINISH, b"", 4.0)
        if status != crsf.RSP_ACK:
            raise WifiError("ota_finish_nack code=%s" % (pay[1] if len(pay) > 1 else "?"))
        self.log("WiFi OTA finished OK")
