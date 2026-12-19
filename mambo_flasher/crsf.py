# -*- coding: utf-8 -*-
"""CRSF / TBS 刷写协议常量与编解码（纯标准库，无设备副作用）。

来源：项目内已验证的 `verify_s8_usb/validate_usb_update.py`（USB 主控刷写）
与 `mambo_elrs_s11/mambo_elrs_wifi_ota.html`（WiFi ELRS OTA）。
"""
from __future__ import annotations

# ------------------------------------------------------------------ HID / CRSF
VID = 0x04D8
PID = 0xF94C
REPORT = 64
SYNC = 0xC8
ADDR_USB = 0x10
ADDR_MAIN = 0xEA
ADDR_TX = 0xEE
ADDR_HOST = 0xEA

TYPE_PING = 0x28
TYPE_INFO = 0x29
TYPE_DIRECT_COMMAND = 0x32
TYPE_FW_UPDATE = 0x38
TYPE_MSPR = 0x7B
TYPE_MSPW = 0x7C

CMD_HEADER = 0x01
CMD_ASK_BYTES = 0x02
CMD_FW_DATA = 0x03
CMD_RANGE_DONE = 0x04
CMD_DOWNLOAD_FINISHED = 0x06
CMD_ERASE_PROGRESS = 0x07

CHUNK = 48
WINDOW = 6144
MAIN_HWID = 0x00041001
MAIN_FWID = 0x011E

# ------------------------------------------------------------------ Flash 布局
FLASH_BASE = 0x08000000
FLASH_SIZE = 0x100000
MAIN_BASE = 0x0800C000
S3_BASE = 0xC000
S9_BASE = 0xA0000
S10_BASE = 0xC0000
S11_BASE = 0xE0000
# bootloader 可写的主控分区：0x0800C000..0x080BFFFF（扇区 3..9）
MAIN_REGION_END = 0xC0000

ELRS_SP = 0x20020000
ELRS_MAGIC = 0x53524C45  # "ELRS"
ELRS_ENTRIES = {8: 0x08080021, 11: 0x080E0021}
ELRS_SECTOR_ADDR = {8: 0x08080000, 11: 0x080E0000}
ELRS_SECTOR_SIZE = 0x20000

# ------------------------------------------------------------------ WiFi OTA
OTA_CRSF_MAGIC = 0xE5
CMD_PING = 0x01
CMD_SET_CFG = 0x02
CMD_OTA_BEGIN = 0x10
CMD_OTA_CHUNK = 0x11
CMD_OTA_FINISH = 0x12
CMD_REBOOT_TBS = 0x20
CMD_REBOOT_ELRS = 0x21
RSP_ACK = 0x80
RSP_NACK = 0x81


# ------------------------------------------------------------------ CRC
def crc8_d5(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0xD5) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def crc8_ba(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0xBA) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def reverse8(v: int) -> int:
    return int(f"{v & 0xFF:08b}"[::-1], 2)


def reverse32(v: int) -> int:
    return int(f"{v & 0xFFFFFFFF:032b}"[::-1], 2)


def crc32_tbs_legacy(data: bytes) -> int:
    """TBS 主控刷写头帧使用的 legacy CRC32（与官方抓包逐字节一致）。"""
    crc = 0xFFFFFFFF
    for b in data:
        rev = reverse8(b)
        for _ in range(8):
            if ((crc & 0x80000000) >> 8) ^ (rev & 0x80):
                crc = ((crc << 1) & 0xFFFFFFFF) ^ 0x04C11DB7
            else:
                crc = (crc << 1) & 0xFFFFFFFF
            rev = (rev << 1) & 0xFF
    return reverse32(crc) ^ 0xFFFFFFFF


def crc32_std(data: bytes) -> int:
    """WiFi OTA 使用的标准 CRC32（多项式反射 0xEDB88320）。"""
    crc = 0xFFFFFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xEDB88320 if crc & 1 else crc >> 1
    return (~crc) & 0xFFFFFFFF


# ------------------------------------------------------------------ 帧构造
def frame(payload: bytes) -> bytes:
    """payload 以 CRSF type 开头，含 dest/origin/数据，不含 sync/len/crc。"""
    return bytes([SYNC, len(payload) + 1]) + payload + bytes([crc8_d5(payload)])


def enter_bootloader() -> bytes:
    payload = bytes([TYPE_DIRECT_COMMAND, ADDR_MAIN, ADDR_USB, 0x0A, 0x0A])
    inner = payload + bytes([crc8_ba(payload)])
    return frame(inner)


def fw_header(image: bytes, hwid: int = MAIN_HWID, fwid: int = MAIN_FWID) -> bytes:
    import struct
    payload = (
        bytes([TYPE_FW_UPDATE, ADDR_MAIN, ADDR_USB, CMD_HEADER, 0])
        + struct.pack(">IHI", hwid, fwid, len(image))
        + struct.pack(">I", crc32_tbs_legacy(image))
    )
    return frame(payload)


def fw_data(chunk_id: int, data: bytes, total_chunks: int = 0x80) -> bytes:
    """数据帧。total_chunks 与真机验证过的一键脚本一致：窗口内块数（满窗 0x80）。"""
    if not 1 <= len(data) <= CHUNK:
        raise ValueError("invalid firmware chunk length")
    return frame(
        bytes([TYPE_FW_UPDATE, ADDR_MAIN, ADDR_USB, CMD_FW_DATA,
               chunk_id & 0xFF, total_chunks & 0xFF]) + data
    )


def range_done() -> bytes:
    return frame(bytes([TYPE_FW_UPDATE, ADDR_MAIN, ADDR_USB, CMD_RANGE_DONE]))


def crsf_ping(dest: int = ADDR_TX) -> bytes:
    body = bytes([TYPE_PING, dest, ADDR_HOST])
    return bytes([SYNC, len(body) + 1]) + body + bytes([crc8_d5(body)])


def ota_frame(frame_type: int, cmd: int, payload: bytes = b"") -> bytes:
    body = bytes([frame_type, ADDR_TX, ADDR_HOST, OTA_CRSF_MAGIC, cmd]) + payload
    return bytes([SYNC, len(body) + 1]) + body + bytes([crc8_d5(body)])


def parse_frame(raw: bytes) -> bytes | None:
    """在一段 HID report 中找出一个合法 CRSF 帧。"""
    for i, b in enumerate(raw):
        if b != SYNC or i + 2 > len(raw):
            continue
        n = raw[i + 1]
        if not 2 <= n <= 62 or i + 2 + n > len(raw):
            continue
        pkt = raw[i:i + 2 + n]
        if crc8_d5(pkt[2:-1]) == pkt[-1]:
            return pkt
    return None


class StreamParser:
    """字节流 → CRSF 帧（WiFi WebSocket 通道使用）。"""

    VALID_SYNC = (0xC8, 0xEE, 0xEA, 0xEC)

    def __init__(self) -> None:
        self.buf = bytearray()

    def reset(self) -> None:
        self.buf.clear()

    def feed(self, data: bytes) -> list[bytes]:
        self.buf += data
        out: list[bytes] = []
        while len(self.buf) >= 4:
            if self.buf[0] not in self.VALID_SYNC:
                del self.buf[0]
                continue
            flen = self.buf[1]
            if flen < 2 or flen > 62:
                del self.buf[0]
                continue
            if len(self.buf) < flen + 2:
                break
            cand = bytes(self.buf[:flen + 2])
            if crc8_d5(cand[2:flen + 1]) == cand[flen + 1]:
                del self.buf[:flen + 2]
                out.append(cand)
            else:
                del self.buf[0]
        if len(self.buf) > 512:
            del self.buf[:-128]
        return out


def selftest() -> None:
    """离线自检：与官方抓包一致的常量帧。"""
    assert enter_bootloader().hex(" ") == "c8 07 32 ea 10 0a 0a 62 a9"
    assert crc32_tbs_legacy(b"\xff" * 4) == 0x492F023F
    hdr = fw_header(b"\xff" * 4)
    assert hdr[:21].hex(" ") == "c8 14 38 ea 10 01 00 00 04 10 01 01 1e 00 00 00 04 49 2f 02 3f", hdr.hex(" ")
    assert hdr[-1] == crc8_d5(hdr[2:-1])
    assert parse_frame(bytes([0]) + hdr + bytes(REPORT - len(hdr))) == hdr
    assert len(fw_data(0, b"\x00" * 48)) == 57
    p = StreamParser()
    assert p.feed(crsf_ping()) == [crsf_ping()]
    assert p.feed(b"\x00\x01" + crsf_ping()[:3]) == []
    assert p.feed(crsf_ping()[3:]) == [crsf_ping()]


if __name__ == "__main__":
    selftest()
    print("crsf selftest PASS")
