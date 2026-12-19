# -*- coding: utf-8 -*-
"""ST-Link（ST-LINK_CLI）设备识别、Option Bytes/WRP 检查、全片备份、刷写与回读校验。

只依赖系统已安装的 ST-LINK_CLI.exe，不修改其安装。
"""
from __future__ import annotations

import ctypes
import hashlib
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path
from typing import Callable

Log = Callable[[str], None]
Progress = Callable[[int, int], None]

DEFAULT_CLI = r"C:\Program Files (x86)\STMicroelectronics\STM32 ST-LINK Utility\ST-LINK Utility\ST-LINK_CLI.exe"
DEFAULT_SWD_FREQ_KHZ = 480
FLASH_BASE = 0x08000000
FLASH_SIZE = 0x100000
OPTCR_ADDR = 0x40023C14
F407_DEV_ID = "0x413"
F407_WRP_UNLOCKED = 0xFFF
DUMP_CHUNK = 0x40000  # 256 KiB：1 MiB 仅 4 次连接，兼顾速度与进度条更新

_R32_LINE = re.compile(r"^(0x[0-9A-Fa-f]{8})\s*:\s*([0-9A-Fa-f\s]*)$")
_PROBE_HDR = re.compile(r"^ST-LINK Probe\s+(\d+)\s*:", re.I)

_NON_RETRYABLE_MARKERS = (
    "write protected",
    "may be protected",
    "verification...error",
    "verification error",
    "file not found",
    "cannot open",
    "file not supported",
    "argument error",
    "syntax error",
    "device flash size: unknown",
    "error occurred while",
    "memory programming error",
    "differences found",
    "difference found @",
)

_RETRYABLE_MARKERS = (
    "no target connected",
    "unable to connect",
    "cannot connect",
    "connection refused",
    "no st-link detected",
    "no st-link ready",
    "usb communication error",
    "st-link usb",
)

_BANNER_PREFIXES = (
    "stm32 st-link cli",
    "stm32 st-link command line interface",
)


class STLinkError(RuntimeError):
    pass


def _app_base_dir() -> Path:
    if getattr(sys, "frozen", False):
        return Path(sys.executable).resolve().parent
    return Path(__file__).resolve().parent


def find_cli(explicit: str | None = None) -> str | None:
    candidates: list[str | Path] = []
    if explicit:
        candidates.append(explicit)
    base = _app_base_dir()
    # 便携版优先使用随包自带的 tools\stlink\ST-LINK_CLI.exe，免装 ST-LINK Utility
    candidates.append(base / "tools" / "stlink" / "ST-LINK_CLI.exe")
    candidates.append(base / "stlink" / "ST-LINK_CLI.exe")
    candidates.append(DEFAULT_CLI)
    candidates.append(os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
                                   r"STMicroelectronics\STM32 ST-LINK Utility\ST-LINK Utility\ST-LINK_CLI.exe"))
    for c in candidates:
        if c and Path(c).is_file():
            return str(c)
    return None


def _decode_cli(raw: bytes) -> str:
    enc = "mbcs" if os.name == "nt" else "utf-8"
    return raw.decode(enc, "replace")


def _is_progress_noise(line: str) -> bool:
    if "%" not in line:
        return False
    # 过滤 ST-LINK_CLI CP437 进度条字符（在 GBK/mbcs 下表现为 0xB0/0xDB -> 北/圹 等）
    if any(ch in line for ch in ("北", "圹", "░", "▓", "█")):
        return True
    return bool(re.match(r"^[\d%\s.\-_=|#]+$", line))


def _tail(txt: str, max_chars: int = 500) -> str:
    lines = []
    for raw in txt.replace("\r", "\n").splitlines():
        s = raw.strip()
        if not s:
            continue
        if s.lower().startswith(_BANNER_PREFIXES):
            continue
        if _is_progress_noise(s):
            continue
        lines.append(s)
    joined = " | ".join(lines)
    if len(joined) > max_chars:
        return "..." + joined[-max_chars:]
    return joined


def _short_path_win(path: str) -> str:
    if os.name != "nt":
        return path
    try:
        buf = ctypes.create_unicode_buffer(32768)
        n = ctypes.windll.kernel32.GetShortPathNameW(path, buf, len(buf))
        if 0 < n < len(buf):
            return buf.value
    except Exception:  # noqa: BLE001
        pass
    return path


def _cli_path(path: str | Path) -> str:
    """将路径转换为 ANSI/MBCS 版 ST-LINK_CLI.exe 可安全读取的字符串。"""
    p = Path(path)
    s = str(p)
    if os.name != "nt":
        return s
    try:
        if s.encode("mbcs").decode("mbcs") == s:
            return s
    except UnicodeError:
        pass
    if p.exists():
        return _short_path_win(s)
    parent = _short_path_win(str(p.parent))
    return str(Path(parent) / p.name)


def _parse_probe_info(txt: str) -> dict[str, str]:
    info: dict[str, str] = {"raw": txt}
    for key, pat in (
        ("sn", r"ST-LINK SN:\s*(\S+)"),
        ("fw", r"ST-LINK Firmware version:\s*(\S+)"),
        ("device_id", r"Device ID:\s*(\S+)"),
        ("flash", r"Device flash Size:\s*([^\r\n]+)"),
        ("family", r"Device family:\s*([^\r\n]+)"),
        ("voltage", r"Target voltage\s*=\s*(\S+)"),
        ("rdp", r"RDP\s*:\s*([^\r\n]+)"),
        ("bor", r"BOR\s*:\s*([^\r\n]+)"),
        ("wrp", r"WRP\s*:\s*(0x[0-9A-Fa-f]+|[0-9A-Fa-f]+)"),
    ):
        m = re.search(pat, txt)
        if m:
            info[key] = m.group(1).strip()
    m_opt = re.search(r"0x40023C14\s*:\s*([0-9A-Fa-f]{8})", txt, re.I)
    if m_opt:
        info["optcr"] = "0x" + m_opt.group(1).upper()
    return info


class STLink:
    def __init__(self, cli_path: str | None = None, log: Log | None = None,
                 freq_khz: int = DEFAULT_SWD_FREQ_KHZ,
                 temp_dir: str | Path | None = None) -> None:
        self.cli = find_cli(cli_path)
        if not self.cli:
            raise STLinkError("stlink_cli_not_found")
        self.log = log or (lambda s: None)
        self.freq_khz = freq_khz
        self.temp_dir = Path(temp_dir) if temp_dir is not None else None

    def _conn_args(self) -> list[str]:
        args = ["-NoPrompt", "-c", "SWD"]
        if self.freq_khz > 0:
            args.append("FREQ=%d" % self.freq_khz)
        args.append("HOTPLUG")
        return args

    # ------------------------------------------------------------- 基础调用
    def run(self, args: list[str], retries: int = 4, delay: float = 0.35,
            require_connect: bool = True, timeout: int = 300,
            log_cmd: bool = False) -> str:
        full_args = list(args)
        if "-NoPrompt" not in full_args:
            full_args.insert(0, "-NoPrompt")
        if log_cmd:
            self.log("ST-LINK_CLI " + " ".join(full_args))
        last_txt = ""
        last_rc: int | str = "?"
        attempts = max(1, retries)
        for attempt in range(attempts):
            try:
                out = subprocess.run(
                    [self.cli, *full_args],
                    stdin=subprocess.DEVNULL,
                    capture_output=True,
                    timeout=timeout,
                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                )
            except Exception as exc:  # noqa: BLE001
                last_txt = repr(exc)
                last_rc = "exc"
                if attempt + 1 < attempts:
                    time.sleep(delay)
                    continue
                break
            txt = _decode_cli(out.stdout) + _decode_cli(out.stderr)
            last_txt = txt
            last_rc = out.returncode
            if out.returncode == 0 and (not require_connect or "Connected via SWD" in txt):
                if log_cmd:
                    summary = _tail(txt, 360)
                    if summary:
                        self.log("ST-LINK: " + summary)
                return txt
            low = txt.lower()
            # 已开始擦写/编程或命中不可重试错误：立即中止，绝不盲目重复刷写
            non_retryable = (
                any(m in low for m in _NON_RETRYABLE_MARKERS)
                or "flash programming:" in low
                or "erasing sector" in low
                or "programming memory" in low
            )
            retryable = (not non_retryable) and (
                out.returncode == 2 or any(m in low for m in _RETRYABLE_MARKERS)
            )
            if not retryable or attempt + 1 >= attempts:
                break
            if log_cmd:
                self.log("ST-LINK retry %d/%d (rc=%s): %s" % (
                    attempt + 1, attempts, out.returncode, _tail(txt, 180)))
            time.sleep(delay)
        msg = "stlink_failed (rc=%s): %s" % (last_rc, _tail(last_txt))
        if last_rc == 2 and "no target connected" in last_txt.lower():
            msg += "（请先插 USB 选 Agent HID 模式保持开机，再检查三线 SWD 接线后重试）"
        raise STLinkError(msg)

    # ------------------------------------------------------------- 探测与 Option Bytes
    def list_probes(self) -> list[dict[str, str]]:
        """仅枚举 USB ST-Link 探针（-List），不触发任何 SWD 总线通信。"""
        try:
            out = subprocess.run(
                [self.cli, "-NoPrompt", "-List"],
                stdin=subprocess.DEVNULL,
                capture_output=True,
                timeout=15,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
        except Exception as exc:  # noqa: BLE001
            raise STLinkError("stlink_list_failed: %s" % exc) from exc
        txt = _decode_cli(out.stdout) + _decode_cli(out.stderr)
        probes: list[dict[str, str]] = []
        cur: dict[str, str] | None = None
        for raw in txt.replace("\r", "\n").splitlines():
            s = raw.strip()
            m_hdr = _PROBE_HDR.match(s)
            if m_hdr:
                cur = {"index": m_hdr.group(1)}
                probes.append(cur)
                continue
            if cur is not None:
                m_sn = re.match(r"^SN\s*:\s*(\S+)", s, re.I)
                if m_sn:
                    cur["sn"] = m_sn.group(1)
                    continue
                m_fw = re.match(r"^FW\s*:\s*(\S+)", s, re.I)
                if m_fw:
                    cur["fw"] = m_fw.group(1)
        return probes

    def probe(self) -> dict[str, str]:
        txt = self.run(
            self._conn_args() + ["-rOB", "-r32", "0x%08X" % OPTCR_ADDR, "4"],
            retries=2,
            timeout=20,
            log_cmd=False,
        )
        return _parse_probe_info(txt)

    def read_ob(self) -> dict:
        """读取目标芯片信息、Option Bytes 及原始 FLASH_OPTCR（0x40023C14）。"""
        txt = self.run(
            self._conn_args() + ["-rOB", "-r32", "0x%08X" % OPTCR_ADDR, "4"],
            retries=3,
            timeout=20,
            log_cmd=True,
        )
        info = _parse_probe_info(txt)
        optcr_val = int(info["optcr"], 16) if "optcr" in info else None
        wrp_val: int | None = None
        if optcr_val is not None:
            wrp_val = (optcr_val >> 16) & 0xFFF
        elif "wrp" in info:
            try:
                wrp_val = int(info["wrp"], 16) & 0xFFF
            except ValueError:
                wrp_val = None
        is_f407 = info.get("device_id", "").lower() == F407_DEV_ID
        flash_str = info.get("flash", "")
        flash_unknown = (not flash_str) or ("unknown" in flash_str.lower())
        rdp_level0 = "level 0" in info.get("rdp", "").lower()
        wrp_locked = bool(is_f407 and wrp_val is not None and wrp_val != F407_WRP_UNLOCKED)
        return {
            **info,
            "optcr_val": optcr_val,
            "wrp_val": wrp_val,
            "is_f407": is_f407,
            "flash_unknown": flash_unknown,
            "rdp_level0": rdp_level0,
            "wrp_locked": wrp_locked,
        }

    def unlock_wrp(self) -> dict:
        """仅在 STM32F407 且 RDP Level 0 时，将 nWRP[11:0] 解锁为原厂默认 0x00000FFF。"""
        ob = self.read_ob()
        if not ob["is_f407"]:
            raise STLinkError("wrp_unlock_unsupported_device: %s" % ob.get("device_id", "?"))
        if not ob["rdp_level0"]:
            raise STLinkError("rdp_not_level0_refuse_ob_write: %s" % ob.get("rdp", "?"))
        txt = self.run(
            self._conn_args() + ["-OB", "WRP=0x00000FFF", "-rOB", "-r32", "0x%08X" % OPTCR_ADDR, "4"],
            retries=2,
            timeout=30,
            log_cmd=True,
        )
        info = _parse_probe_info(txt)
        optcr_val = int(info["optcr"], 16) if "optcr" in info else None
        wrp_val = ((optcr_val >> 16) & 0xFFF) if optcr_val is not None else (
            int(info["wrp"], 16) & 0xFFF if "wrp" in info else None
        )
        if wrp_val != F407_WRP_UNLOCKED:
            raise STLinkError("wrp_unlock_verify_failed: optcr=%s wrp=%s" % (
                info.get("optcr", "?"), info.get("wrp", "?")))
        self.log("ST-Link WRP unlocked & verified: WRP=0x00000FFF, FLASH_OPTCR=%s" % info.get("optcr", "?"))
        return {
            **info,
            "optcr_val": optcr_val,
            "wrp_val": wrp_val,
            "is_f407": True,
            "flash_unknown": False,
            "rdp_level0": True,
            "wrp_locked": False,
        }

    # ------------------------------------------------------------- 读
    def _read_r32(self, addr: int, size: int, chunk: int = 0x3FF0,
                  progress: Progress | None = None) -> bytes:
        buf = bytearray()
        pos, end = addr, addr + size
        while pos < end:
            n = min(chunk, end - pos)
            txt = self.run(
                self._conn_args() + ["-r32", "0x%08X" % pos, "%X" % n],
                retries=4,
                timeout=60,
                log_cmd=False,
            )
            nxt, got = pos, bytearray()
            for raw in txt.splitlines():
                m = _R32_LINE.match(raw.strip())
                if not m:
                    continue
                a = int(m.group(1), 16)
                if a != nxt:
                    raise STLinkError("read_not_contiguous: 0x%08X" % a)
                for tok in m.group(2).split():
                    if len(tok) != 8:
                        raise STLinkError("read_bad_word: " + tok)
                    got += int(tok, 16).to_bytes(4, "little")
                    nxt += 4
            if len(got) != n:
                raise STLinkError("read_short: 0x%08X %d/%d" % (pos, len(got), n))
            buf += got
            pos += n
            if progress:
                progress(len(buf), size)
        return bytes(buf)

    def _read_dump(self, addr: int, size: int, chunk: int = DUMP_CHUNK,
                   progress: Progress | None = None,
                   temp_dir: str | Path | None = None) -> bytes:
        tdir = Path(temp_dir) if temp_dir is not None else (
            self.temp_dir if self.temp_dir is not None else Path(tempfile.gettempdir())
        )
        tdir.mkdir(parents=True, exist_ok=True)
        buf = bytearray()
        pos, end = addr, addr + size
        step = max(0x4000, chunk - (chunk % 4))
        while pos < end:
            n = min(step, end - pos)
            tmp = tdir / ("st_dump_%d_%d_%08X.bin" % (
                os.getpid(), threading.get_ident(), pos))
            try:
                if tmp.exists():
                    tmp.unlink()
                self.run(
                    self._conn_args() + ["-Dump", "0x%08X" % pos, "0x%X" % n, _cli_path(tmp)],
                    retries=3,
                    timeout=120,
                    log_cmd=False,
                )
                if not tmp.is_file():
                    raise STLinkError("dump_file_missing: %s" % tmp)
                got = tmp.read_bytes()
            finally:
                try:
                    if tmp.exists():
                        tmp.unlink()
                except OSError:
                    pass
            if len(got) != n:
                raise STLinkError("dump_short: 0x%08X %d/%d" % (pos, len(got), n))
            buf += got
            pos += n
            if progress:
                progress(len(buf), size)
        return bytes(buf)

    def read(self, addr: int, size: int, chunk: int = DUMP_CHUNK,
             progress: Progress | None = None,
             temp_dir: str | Path | None = None) -> bytes:
        if addr % 4 or size % 4 or size <= 0:
            raise STLinkError("read_align")
        if size <= 4096:
            return self._read_r32(addr, size, progress=progress)
        try:
            return self._read_dump(addr, size, chunk=chunk, progress=progress, temp_dir=temp_dir)
        except (STLinkError, OSError) as exc:
            self.log("ST-Link -Dump fallback to -r32: %s" % exc)
            return self._read_r32(addr, size, chunk=0x3FF0, progress=progress)

    def read_word(self, addr: int) -> int:
        return int.from_bytes(self.read(addr, 4), "little")

    # ------------------------------------------------------------- 写 / 擦除 / 校验 / 复位
    def program(self, image: str | Path, addr: int) -> str:
        img = Path(image)
        if not img.is_file():
            raise STLinkError("image_not_found: %s" % img)
        self.log("ST-Link program: %s -> 0x%08X (%d B)" % (img.name, addr, img.stat().st_size))
        txt = self.run(
            self._conn_args() + ["-P", _cli_path(img), "0x%08X" % addr, "-V"],
            retries=4,
            timeout=300,
            log_cmd=True,
        )
        if "Verification...OK" not in txt and "Verification OK" not in txt:
            raise STLinkError("program_verify_failed: " + _tail(txt))
        return txt

    def cmp_file(self, image: str | Path, addr: int) -> str:
        img = Path(image)
        if not img.is_file():
            raise STLinkError("image_not_found: %s" % img)
        txt = self.run(
            self._conn_args() + ["-CmpFile", _cli_path(img), "0x%08X" % addr],
            retries=3,
            timeout=180,
            log_cmd=True,
        )
        if "No difference found" not in txt:
            raise STLinkError("cmp_mismatch: " + _tail(txt))
        return txt

    def erase_sector(self, sector: int) -> str:
        if not 0 <= sector <= 11:
            raise STLinkError("bad_sector")
        return self.run(self._conn_args() + ["-SE", str(sector)], retries=3, timeout=120, log_cmd=True)

    def reset(self) -> str:
        return self.run(self._conn_args() + ["-Rst"], retries=3, timeout=30, log_cmd=True)

    def halt(self) -> str:
        return self.run(self._conn_args() + ["-Halt"], retries=3, timeout=30, log_cmd=True)

    # ------------------------------------------------------------- 高级流程
    def backup_full(self, dest: str | Path, passes: int = 2,
                    progress: Progress | None = None) -> str:
        """全片备份，多读几遍且 SHA256 一致才落盘。返回 SHA256。"""
        passes = max(1, passes)
        datas: list[bytes] = []
        for i in range(passes):
            self.log("backup pass %d/%d" % (i + 1, passes))

            def prog(done: int, total: int, _i: int = i) -> None:
                if progress:
                    progress(_i * total + done, total * passes)

            datas.append(self.read(FLASH_BASE, FLASH_SIZE, progress=prog))
        first = datas[0]
        for d in datas[1:]:
            if d != first:
                raise STLinkError("backup_unstable")
        sha = hashlib.sha256(first).hexdigest().upper()
        dest = Path(dest)
        dest.parent.mkdir(parents=True, exist_ok=True)
        tmp = dest.with_suffix(dest.suffix + ".part")
        try:
            tmp.write_bytes(first)
            os.replace(tmp, dest)
        except PermissionError:
            try:
                if tmp.exists():
                    tmp.unlink()
            except OSError:
                pass
            dest.write_bytes(first)
            if hashlib.sha256(dest.read_bytes()).hexdigest().upper() != sha:
                raise STLinkError("backup_write_verify_failed")
        (dest.parent / (dest.name + ".sha256.txt")).write_text(
            "%s  %s\n" % (sha, dest.name), encoding="utf-8")
        return sha

    def verify_region(self, addr: int, expect: bytes,
                      progress: Progress | None = None) -> tuple[bool, int]:
        got = self.read(addr, len(expect), progress=progress)
        if got == expect:
            return True, 0
        diff = sum(1 for a, b in zip(got, expect) if a != b)
        return False, diff
