# -*- coding: utf-8 -*-
"""本地固件加载、识别与校验。"""
from __future__ import annotations

import hashlib
import struct
from dataclasses import dataclass, field
from pathlib import Path

from . import crsf

KIND_ELRS = "elrs"          # 内置 ELRS 固件（S8/S11，WiFi / ST-Link 单扇区）
KIND_FULL = "full"          # 1 MiB 整片镜像（ST-Link 整片恢复）
KIND_MAIN = "main"          # 主控分区包（USB HID / ST-Link，从 0x0800C000 起）
KIND_UNKNOWN = "unknown"


@dataclass
class Firmware:
    path: Path
    data: bytes
    sha256: str
    kind: str = KIND_UNKNOWN
    sp: int = 0
    entry: int = 0
    magic: int = 0
    sector: int | None = None
    layout: str | None = None   # KIND_MAIN 专用："prefixed"(含 S0–S2 前导) / "payload"(纯主控内容)
    notes: list[str] = field(default_factory=list)

    @property
    def size(self) -> int:
        return len(self.data)

    def header_ok(self) -> bool:
        return self.sp == crsf.ELRS_SP and self.magic == crsf.ELRS_MAGIC


_ELRS_ENTRY_ADDRS = {0x08080020, 0x080E0020}   # 去掉 Thumb 位后的 ELRS 扇区入口


def _is_main_vector(d: bytes, off: int, mapped_len: int) -> bool:
    """判断 off 处是否为主控应用中断向量表。

    判定条件（故意收紧，避免把 S8/S11 固件误当成主控包）：
      * SP 必须是 F407 实际 SRAM/CCM 的合法栈顶；
      * Entry 带 Thumb 位、落在主控区，且位于该文件映射后的内容范围内；
      * 已知 ELRS 扇区入口一律排除。
    """
    if len(d) < off + 8:
        return False
    sp, entry = struct.unpack("<II", d[off:off + 8])
    sp_ok = (0x10000000 < sp <= 0x10010000) or (0x20000000 < sp <= 0x20020000)
    if not sp_ok or not entry & 1:
        return False
    addr = entry & ~1
    if addr in _ELRS_ENTRY_ADDRS:
        return False
    if not crsf.MAIN_BASE <= addr < crsf.FLASH_BASE + crsf.MAIN_REGION_END:
        return False
    return (addr - crsf.MAIN_BASE) < mapped_len


def _classify(fw: Firmware) -> None:
    d = fw.data
    if len(d) >= 16:
        fw.sp, fw.entry, fw.magic = struct.unpack("<III", d[:12])
    if fw.header_ok() and fw.entry in crsf.ELRS_ENTRIES.values():
        if not 64 <= len(d) <= crsf.ELRS_SECTOR_SIZE:
            # 超出单扇区的 ELRS 镜像直接拒绝，避免覆盖相邻扇区（S9/S10）
            raise ValueError("elrs_size_out_of_sector")
        fw.kind = KIND_ELRS
        fw.sector = {v: k for k, v in crsf.ELRS_ENTRIES.items()}[fw.entry]
        return
    if len(d) == crsf.FLASH_SIZE:
        fw.kind = KIND_FULL
        return
    if len(d) % crsf.CHUNK:
        fw.kind = KIND_UNKNOWN
        return
    # 结构识别而非尺寸猜测：偏移 0 是主控向量 → 纯 payload；
    # 偏移 0xC000 是主控向量 → 含 S0–S2 前导的整包；两者都不是则拒绝（布局无法判定）。
    if _is_main_vector(d, 0, len(d)):
        fw.kind = KIND_MAIN
        fw.layout = "payload"
        return
    if len(d) > crsf.S3_BASE and _is_main_vector(d, crsf.S3_BASE, len(d) - crsf.S3_BASE):
        fw.kind = KIND_MAIN
        fw.layout = "prefixed"
        return
    fw.kind = KIND_UNKNOWN


def load(path: str | Path, max_size: int = 16 * 1024 * 1024) -> Firmware:
    p = Path(path)
    data = p.read_bytes()
    if not data:
        raise ValueError("empty_file")
    if len(data) > max_size:
        raise ValueError("file_too_large")
    fw = Firmware(path=p, data=data, sha256=hashlib.sha256(data).hexdigest().upper())
    _classify(fw)
    return fw


def main_region_data(fw: Firmware) -> bytes:
    """主控区（0x0800C000 起）内容：USB 与 ST-Link 共用同一提取规则。"""
    if fw.kind != KIND_MAIN:
        raise ValueError("not_main_package")
    data = fw.data[crsf.S3_BASE:] if fw.layout == "prefixed" else fw.data
    if not data:
        raise ValueError("empty_file")
    if len(data) % crsf.CHUNK:
        raise ValueError("length_not_aligned")
    if len(data) > crsf.MAIN_REGION_END - crsf.S3_BASE:
        raise ValueError("payload_out_of_main_region")
    return data


def main_payload(fw: Firmware, start: int, length: int) -> bytes:
    """取出 USB 主控刷写负载并做分区护栏校验（仅接受主控包）。"""
    if start != crsf.S3_BASE:
        raise ValueError("start_must_be_0xC000")
    if length <= 0 or length % crsf.CHUNK:
        raise ValueError("length_not_aligned")
    if start + length > crsf.MAIN_REGION_END:
        raise ValueError("payload_out_of_main_region")
    data = main_region_data(fw)
    if length > len(data):
        raise ValueError("payload_beyond_file")
    return data[:length]


def describe(fw: Firmware) -> dict[str, str]:
    info = {
        "name": fw.path.name,
        "size": str(fw.size),
        "sha256": fw.sha256,
        "kind": fw.kind,
    }
    if fw.kind == KIND_ELRS:
        info["sector"] = "S%d" % fw.sector
        info["entry"] = "0x%08X" % fw.entry
        info["sp"] = "0x%08X" % fw.sp
    if fw.kind == KIND_MAIN:
        info["layout"] = fw.layout or ""
    return info
