# -*- coding: utf-8 -*-
"""USB HID 主控刷写通道（移植自真机验证过的 flash_oneclick.py）。

护栏：
  * 只允许写主控可写分区 S3–S9（0x0800C000..0x080BFFFF），payload 必须 48 B 对齐；
  * 头帧被接受（开始擦除）后的失败，只有用户显式提供整片备份并勾选自动回退时才回写；
  * 回读比对：payload 必须一致；有整片备份时再比对 S0–S2 / 间隙 / S10 / S11
    （S11 允许「全 0xFF」或「与备份一致」）。
"""
from __future__ import annotations

import hashlib
import time
from dataclasses import dataclass
from typing import Callable

from . import crsf

Log = Callable[[str], None]
Progress = Callable[[int, int], None]

ASK_DEBOUNCE = 0.2
STALE_ASK = 0.4

WAKE = [
    bytes.fromhex("0a 06 00 00 00 00 c5 74 62 73 31 5f 01 fc 0e"),
    bytes.fromhex("0a 12 63 74 62 73 31 53 52 2c b7"),
    bytes.fromhex("0a 02 31 74 62 73 31 12 57 b2 87"),
]
PING = bytes.fromhex("c8 04 28 00 10 86")


class UsbFlashError(RuntimeError):
    def __init__(self, message: str, erased: bool = False) -> None:
        super().__init__(message)
        self.erased = erased


@dataclass
class UsbOptions:
    start: int = crsf.S3_BASE
    length: int = 0xA3FE0
    data_deadline: float = 120.0
    auto_reset: bool = True
    auto_rollback: bool = False
    backup: bytes | None = None       # 1 MiB 整片备份（可选）
    backup_path: str | None = None    # 自动回退时写回该文件
    reset_cb: Callable[[], None] | None = None  # HID 不健康时的 ST-Link 复位


def _hid():
    try:
        import hid  # type: ignore
    except Exception as exc:  # noqa: BLE001
        raise UsbFlashError("hidapi_unavailable: %s" % exc) from exc
    return hid


def hid_devices() -> list[dict]:
    """列出 TBS HID 设备（用于设备自动识别）。"""
    hid = _hid()
    out = []
    for d in hid.enumerate(crsf.VID, crsf.PID):
        out.append({
            "product": d.get("product_string") or "",
            "serial": d.get("serial_number") or "",
            "path": d.get("path"),
        })
    return out


class UsbFlasher:
    def __init__(self, payload: bytes, options: UsbOptions,
                 log: Log, progress: Progress | None = None) -> None:
        self.payload = payload
        self.opt = options
        self.log = log
        self.progress = progress or (lambda a, b: None)
        self.dev = None
        self.erased = False

    # ------------------------------------------------------------ HID 基础
    @staticmethod
    def _is_bootloader_dev(d: dict) -> bool:
        prod = (d.get("product_string") or "").upper()
        ser = (d.get("serial_number") or "").upper()
        return ("BOOTLOADER" in prod) or (ser == "00000000001A")

    def _open(self, timeout: float = 20.0, prefer_bootloader: bool = False):
        hid = _hid()
        start_t = time.time()
        end = start_t + timeout
        boot_wait_end = start_t + min(timeout, 10.0)
        last = ""
        logged_wait = False
        while time.time() < end:
            try:
                devs = hid.enumerate(crsf.VID, crsf.PID)
            except Exception as exc:  # noqa: BLE001
                last, devs = repr(exc), []
            target = None
            if devs:
                if prefer_bootloader:
                    for d in devs:
                        if self._is_bootloader_dev(d):
                            target = d
                            break
                    if target is None:
                        if time.time() < boot_wait_end:
                            if not logged_wait:
                                self.log("waiting for TBS BOOTLOADER HID re-enumeration...")
                                logged_wait = True
                            time.sleep(0.2)
                            continue
                        self.log("bootloader product/serial not seen after 10 s; falling back to first TBS HID")
                        target = devs[0]
                else:
                    target = devs[0]
            if target is not None:
                dev = hid.device()
                try:
                    dev.open_path(target["path"])
                    dev.set_nonblocking(True)
                    self.log("HID opened: %s (%s)" % (
                        target.get("product_string") or "",
                        target.get("serial_number") or "",
                    ))
                    return dev
                except Exception as exc:  # noqa: BLE001
                    last = repr(exc)
                    time.sleep(0.2)
                    continue
            time.sleep(0.2)
        raise UsbFlashError("hid_open_failed: " + last)

    @staticmethod
    def _send(dev, frame: bytes) -> int:
        return dev.write(bytes([0]) + frame + bytes(crsf.REPORT - len(frame)))

    @staticmethod
    def _drain(dev, seconds: float) -> list[bytes]:
        out: list[bytes] = []
        end = time.time() + seconds
        while time.time() < end:
            try:
                raw = dev.read(crsf.REPORT)
            except OSError:
                time.sleep(0.005)
                continue
            if not raw:
                time.sleep(0.002)
                continue
            pkt = crsf.parse_frame(bytes(raw))
            if pkt:
                out.append(pkt)
        return out

    @staticmethod
    def _main_info(pkts: list[bytes]) -> bytes | None:
        for p in pkts:
            if len(p) > 5 and p[2] == crsf.TYPE_INFO and p[4] == crsf.ADDR_MAIN:
                return p
        return None

    def _health(self, dev, seconds: float = 10.0) -> bool:
        end = time.time() + seconds
        r = -1
        while time.time() < end:
            r = self._send(dev, PING)
            info = self._main_info(self._drain(dev, 0.4))
            if r >= 0 and info:
                self.log("HID healthy: " + info.hex(" "))
                return True
            time.sleep(0.2)
        self.log("HID unhealthy (write ret %s)" % r)
        return False

    # ------------------------------------------------------------ 刷写
    def _probe_health(self) -> bool:
        """与基准脚本一致的前置健康检查：打开 HID 并 ping 主控。"""
        try:
            dev = self._open(timeout=8.0)
        except UsbFlashError as exc:
            self.log("HID open failed: %s" % exc)
            return False
        self.dev = dev
        try:
            return self._health(dev)
        finally:
            self._close()

    def run(self) -> None:
        self.log("payload %d B, sha256 %s" % (
            len(self.payload), hashlib.sha256(self.payload).hexdigest().upper()))
        try:
            healthy = self._probe_health()
            if not healthy and self.opt.auto_reset and self.opt.reset_cb is not None:
                self.log("HID unhealthy: ST-Link reset, then retry")
                self.opt.reset_cb()
                time.sleep(4.0)
                healthy = self._probe_health()
            if not healthy:
                raise UsbFlashError("hid_unhealthy_no_write", erased=False)
            self._flash()
        finally:
            self._close()

    def _close(self) -> None:
        if self.dev is not None:
            try:
                self.dev.close()
            except Exception:  # noqa: BLE001
                pass
            self.dev = None

    def _flash(self) -> None:
        dev = self._open()
        self.dev = dev
        for _ in range(10):
            for f in WAKE:
                self._send(dev, f)
                time.sleep(0.01)
        for i in range(9):
            r = self._send(dev, crsf.enter_bootloader())
            self._drain(dev, 0.2)
            self.log("ENTER %d ret %d" % (i, r))
        self._close()
        time.sleep(0.8)
        dev = self._open(timeout=20.0, prefer_bootloader=True)
        self.dev = dev
        for _ in range(10):
            for f in WAKE:
                self._send(dev, f)
                time.sleep(0.01)
        for _ in range(3):
            self._send(dev, PING)
            mi = self._main_info(self._drain(dev, 0.4))
            if mi:
                self.log("boot info: " + mi.hex(" "))
            time.sleep(2.1)
        tw, next_ping = time.time(), time.time() + 2.0
        while time.time() - tw < 5.6:
            if time.time() >= next_ping:
                self._send(dev, PING)
                next_ping += 2.0
            self._drain(dev, 0.2)

        hdr = crsf.fw_header(self.payload)
        self.log("header " + hdr.hex(" "))
        self.log("HEADER ret %s" % self._send(dev, hdr))
        accepted = False
        th = time.time()
        while time.time() - th < 8.0 and not accepted:
            for p in self._drain(dev, 0.3):
                if len(p) > 5 and p[2] == crsf.TYPE_FW_UPDATE and p[5] in (
                        crsf.CMD_ERASE_PROGRESS, crsf.CMD_ASK_BYTES):
                    accepted = True
                    self.erased = True
                    self.log("ACCEPTED (erase started)")
        if not accepted:
            raise UsbFlashError("header_rejected", erased=False)

        deadline = time.time() + self.opt.data_deadline
        final_deadline: float | None = None
        served: dict[tuple[int, int], tuple[float, int]] = {}
        pending: list | None = None
        done = False
        final_seen = False
        final_chk_ok = False
        header_crc = crsf.crc32_tbs_legacy(self.payload)
        last_erase = -1

        def serve(s: int, e: int) -> None:
            n = (e - s) // crsf.CHUNK
            base = s // crsf.CHUNK
            for i in range(n):
                a = base + i
                fr = crsf.fw_data(i, self.payload[a * crsf.CHUNK:(a + 1) * crsf.CHUNK], n & 0xFF)
                rr = -1
                for _ in range(3):
                    rr = self._send(dev, fr)
                    if rr >= 0:
                        break
                    time.sleep(0.05)
                if rr < 0:
                    raise UsbFlashError("data_frame_write_failed", erased=True)
                time.sleep(0.001)
            rd = -1
            for _ in range(3):
                rd = self._send(dev, crsf.range_done())
                if rd >= 0:
                    break
                time.sleep(0.05)
            if rd < 0:
                raise UsbFlashError("range_done_write_failed", erased=True)
            cnt = served.get((s, e), (0.0, 0))[1] + 1
            served[(s, e)] = (time.time(), cnt)
            if cnt > 8:
                raise UsbFlashError("window_repeated_too_many_times", erased=True)
            self.progress(e, len(self.payload))

        while time.time() < deadline and not done:
            try:
                raw = dev.read(crsf.REPORT)
            except OSError:
                raw = []
            now = time.time()
            if not raw:
                if pending is not None and now - pending[1] >= ASK_DEBOUNCE:
                    serve(pending[0], pending[2])
                    pending = None
                time.sleep(0.002)
                continue
            p = crsf.parse_frame(bytes(raw))
            if not p or len(p) < 6 or p[2] != crsf.TYPE_FW_UPDATE:
                continue
            sub = p[5]
            if sub == crsf.CMD_ERASE_PROGRESS:
                if p[6] != last_erase:
                    last_erase = p[6]
                    self.log("ERASE %d" % p[6])
            elif sub == crsf.CMD_ASK_BYTES and len(p) >= 14:
                s = int.from_bytes(p[6:10], "big")
                e = min(int.from_bytes(p[10:14], "big"), len(self.payload))
                if s == 0 and e == 0:
                    chk = int.from_bytes(p[14:18], "big") if len(p) >= 18 else -1
                    final_seen = True
                    final_chk_ok = chk == header_crc
                    self.log("FINAL ASK chk=%08X match=%s" % (chk, final_chk_ok))
                    if final_chk_ok:
                        self.progress(len(self.payload), len(self.payload))
                        if final_deadline is None:
                            final_deadline = now + 8.0
                            deadline = min(deadline, final_deadline)
                        continue
                    break
                if e <= s or s % crsf.CHUNK or (e - s) % crsf.CHUNK:
                    continue
                last = served.get((s, e))
                if last is not None and now - last[0] < STALE_ASK:
                    continue
                if pending is not None and pending[0] == s and pending[2] == e:
                    pending[1] = now
                else:
                    pending = [s, now, e]
            elif sub == crsf.CMD_DOWNLOAD_FINISHED:
                self.log("DOWNLOAD_FINISHED")
                done = True
        if not done and final_seen and final_chk_ok:
            rem = (final_deadline - time.time()) if final_deadline is not None else 8.0
            if rem > 0:
                time.sleep(rem)
            self.log("no DOWNLOAD_FINISHED within 8 s after FINAL ASK (CRC matched)")
        if not done and not final_seen:
            raise UsbFlashError("data_stage_timeout", erased=True)
        if not done and not final_chk_ok:
            raise UsbFlashError("final_crc_mismatch", erased=True)
        self.progress(len(self.payload), len(self.payload))
        self.log("flash data stage complete (ack=%s)" % done)

    # ------------------------------------------------------------ 回读校验
    @staticmethod
    def verify_readback(data: bytes, payload: bytes, start: int,
                        backup: bytes | None, log: Log) -> bool:
        ok = True
        got = data[start:start + len(payload)]
        if got != payload:
            diff = sum(1 for a, b in zip(got, payload) if a != b)
            log("payload DIFF %d B" % diff)
            ok = False
        else:
            log("payload OK (%d B)" % len(payload))
        if backup is not None and len(backup) == crsf.FLASH_SIZE:
            for name, a, b in (
                ("S0-S2", 0, crsf.S3_BASE),
                ("gap", start + len(payload), crsf.S10_BASE),
                ("S10", crsf.S10_BASE, crsf.S11_BASE),
            ):
                same = data[a:b] == backup[a:b]
                log("%s %s" % (name, "OK" if same else "DIFF"))
                ok = ok and same
            s11, s11_bk = data[crsf.S11_BASE:], backup[crsf.S11_BASE:]
            if s11 == s11_bk:
                log("S11 OK (matches backup)")
            elif s11 == b"\xff" * len(s11):
                log("S11 erased (accepted)")
            else:
                log("S11 DIFF")
                ok = False
        else:
            log("no full-chip backup supplied: skipped S0-S2/gap/S10/S11 comparison")
        return ok
