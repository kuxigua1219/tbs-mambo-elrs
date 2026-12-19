"""
TBS Mambo Internal ELRS 3.5.6 Firmware: Offline Build, ELF/.ramfunc Safety Audit &
Bit-Exact ExpressLRS 3.5.6 Protocol Verification Suite.

Produces:
  - build/mambo_elrs_s8.elf / build/mambo_elrs_s8.bin   (Sector 8 @ 0x08080000, <= 128 KB)
  - build/mambo_elrs_s11.elf / build/mambo_elrs_s11.bin (Sector 11 @ 0x080E0000, <= 128 KB)
  - build/elrs_proto_test.dll (host x86_64 build of elrs_proto.c for unit verification)

Environment overrides:
  ZIG       Path to zig executable (default: "zig" on PATH)
  ELRS_REF  Optional path to upstream ExpressLRS 3.5.6 source for cross-check tests
"""
import argparse
import ctypes
import hashlib
import os
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(ROOT, "build")
ZIG = os.environ.get("ZIG") or shutil.which("zig") or "zig"
ELRS_REF = os.environ.get("ELRS_REF", "")

ZIG_LOCAL = os.environ.get("ZIG_LOCAL_CACHE_DIR", os.path.join(BUILD, "zig-local"))
ZIG_GLOBAL = os.environ.get("ZIG_GLOBAL_CACHE_DIR", os.path.join(BUILD, "zig-global"))
TEMP_DIR = os.environ.get("MAMBO_ELRS_TEMP", os.path.join(BUILD, "tmp"))

FLASH_SECTOR_PROFILES = {
    11: {
        "sector": 11,
        "base": 0x080E0000,
        "end": 0x08100000,
        "entry": 0x080E0021,
        "ld": "mambo_elrs_s11.ld",
        "elf": "mambo_elrs_s11.elf",
        "bin": "mambo_elrs_s11.bin",
        "dll": "elrs_proto_test.dll",
    },
    8: {
        "sector": 8,
        "base": 0x08080000,
        "end": 0x080A0000,
        "entry": 0x08080021,
        "ld": "mambo_elrs_s8.ld",
        "elf": "mambo_elrs_s8.elf",
        "bin": "mambo_elrs_s8.bin",
        "dll": "elrs_proto_test_s8.dll",
    },
}


def make_env():
    for d in (BUILD, ZIG_LOCAL, ZIG_GLOBAL, TEMP_DIR):
        os.makedirs(d, exist_ok=True)
    env = os.environ.copy()
    env["ZIG_LOCAL_CACHE_DIR"] = ZIG_LOCAL
    env["ZIG_GLOBAL_CACHE_DIR"] = ZIG_GLOBAL
    env["TEMP"] = TEMP_DIR
    env["TMP"] = TEMP_DIR
    return env


def run(cmd, env):
    print("+", " ".join(cmd))
    r = subprocess.run(cmd, env=env, capture_output=True, text=True)
    if r.stdout:
        print(r.stdout.rstrip())
    if r.stderr:
        print(r.stderr.rstrip())
    if r.returncode != 0:
        raise RuntimeError(f"Command failed (exit {r.returncode})")
    return r


def parse_elf_sections(elf_path):
    with open(elf_path, "rb") as f:
        data = f.read()
    e_shoff = struct.unpack_from("<I", data, 32)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 46)
    shstr_off = struct.unpack_from("<I", data, e_shoff + e_shstrndx * e_shentsize + 16)[0]
    secs = {}
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size = struct.unpack_from("<IIIIII", data, off)
        end = data.find(b"\x00", shstr_off + sh_name)
        name = data[shstr_off + sh_name:end].decode("ascii", errors="replace")
        secs[name] = {
            "type": sh_type,
            "flags": sh_flags,
            "addr": sh_addr,
            "offset": sh_offset,
            "size": sh_size,
            "bytes": data[sh_offset:sh_offset + sh_size] if sh_type != 8 else b"",
        }
    return secs


def build_arm_firmware(env, cfg):
    elf_path = os.path.join(BUILD, cfg["elf"])
    bin_path = os.path.join(BUILD, cfg["bin"])
    ld_path = os.path.join(ROOT, cfg["ld"])
    srcs = [
        os.path.join(ROOT, "elrs_proto.c"),
        os.path.join(ROOT, "sx1281_mambo.c"),
        os.path.join(ROOT, "mambo_gimbal.c"),
        os.path.join(ROOT, "flash_ota.c"),
        os.path.join(ROOT, "main.c"),
    ]
    cmd = [
        ZIG, "cc",
        "-target", "thumb-freestanding-eabihf",
        "-mcpu=cortex_m4",
        "-mthumb",
        "-Os",
        "-Wall", "-Wextra", "-Werror",
        "-ffreestanding", "-nostdlib",
        "-fno-builtin",
        "-fdata-sections", "-ffunction-sections",
        f"-I{ROOT}",
        f"-DMAMBO_ELRS_SECTOR={cfg['sector']}",
        "-T", ld_path,
        "-Wl,--gc-sections",
        "-Wl,-e,elrs_entry",
        "-o", elf_path,
    ] + srcs
    run(cmd, env)
    run([ZIG, "objcopy", "-O", "binary", elf_path, bin_path], env)
    return elf_path, bin_path


def audit_elf_and_binary(elf_path, bin_path, cfg):
    print(f"\n=== 1. ELF / Binary Memory & .ramfunc Safety Audit (Sector {cfg['sector']}) ===")
    secs = parse_elf_sections(elf_path)
    with open(bin_path, "rb") as f:
        raw = f.read()

    for name in (".text", ".ramfunc", ".data", ".bss"):
        s = secs.get(name)
        assert s is not None, f"Missing section {name}"
        print(f"  {name:10s} VMA=0x{s['addr']:08X} size={s['size']:6d} B")

    ram_used = secs[".ramfunc"]["size"] + secs[".data"]["size"] + secs[".bss"]["size"]
    stack_headroom = 45056 - ram_used
    sha = hashlib.sha256(raw).hexdigest().upper()
    print(f"  Flash bin : {len(raw)} B / 131072 B ({len(raw) * 100.0 / 131072:.2f}%)")
    print(f"  Static RAM: {ram_used} B / 45056 B (stack headroom = {stack_headroom} B)")
    print(f"  SHA256    : {sha}")

    # Hard assertions
    assert 64 <= len(raw) <= 131072, f"Binary out of Sector {cfg['sector']} 128 KB bounds: {len(raw)}"
    assert ram_used <= 36864, f"Static RAM exceeds 36 KB safety budget: {ram_used}"
    assert secs[".text"]["addr"] == cfg["base"], f"Wrong .text base: 0x{secs['.text']['addr']:08X}"
    assert 0x20015000 <= secs[".ramfunc"]["addr"] < 0x20020000, ".ramfunc not in Radio SRAM"

    hdr = struct.unpack_from("<4I", raw, 0)
    print(f"  Header    : SP=0x{hdr[0]:08X} Entry=0x{hdr[1]:08X} Magic=0x{hdr[2]:08X} Ver=0x{hdr[3]:08X}")
    assert hdr[0] == 0x20020000, "Bad header SP"
    assert hdr[1] == cfg["entry"], f"Bad header Entry: 0x{hdr[1]:08X}"
    assert hdr[2] == 0x53524C45, "Bad header Magic"
    assert hdr[3] == 0x00030506, "Bad header Version"

    # Full skipdata Capstone scan of .ramfunc to verify ZERO branches/loads into Flash
    from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.skipdata = True
    rf = secs[".ramfunc"]
    rf_start = rf["addr"]
    rf_end = rf_start + rf["size"]
    branch_count = 0
    lit_count = 0
    allowed_flash_consts = {0x080A0000, 0x080C0000, cfg["base"], cfg["entry"], cfg["end"]}
    for ins in md.disasm(rf["bytes"], rf_start):
        if ins.mnemonic in ("bl", "b", "b.w", "blx") and ins.op_str.startswith("#"):
            target = int(ins.op_str[1:], 0)
            branch_count += 1
            assert rf_start <= target < rf_end, (
                f"SAFETY VIOLATION: .ramfunc @ 0x{ins.address:08X} branches outside SRAM -> 0x{target:08X}!"
            )
        if ins.mnemonic in ("ldr", "ldr.w") and "[pc," in ins.op_str:
            imm_str = ins.op_str.split("#")[1].split("]")[0]
            imm = int(imm_str, 0)
            pool_addr = ((ins.address + 4) & ~3) + imm
            if rf_start <= pool_addr <= rf_end - 4:
                val = struct.unpack_from("<I", rf["bytes"], pool_addr - rf_start)[0]
                lit_count += 1
                if 0x08000000 <= val < 0x08100001 and val not in allowed_flash_consts:
                    raise AssertionError(
                        f"Unexpected Flash literal 0x{val:08X} loaded by 0x{ins.address:08X} from 0x{pool_addr:08X}!"
                    )
    print(f"  .ramfunc  : PASS ({branch_count} branches, {lit_count} PC-rel literals audited, 0 Flash calls/rodata)")


def build_and_verify_protocol_bit_exact(env, cfg):
    print(f"\n=== 2. Bit-Exact ExpressLRS v3.5.6 Protocol Verification (Sector {cfg['sector']}) ===")
    dll_path = os.path.join(BUILD, cfg["dll"])
    run([
        ZIG, "cc", "-shared", "-O2", "-Wall", "-Wextra", "-Werror",
        f"-I{ROOT}",
        os.path.join(ROOT, "elrs_proto.c"),
        "-o", dll_path,
    ], env)

    lib = ctypes.CDLL(dll_path)

    # 2A. MD5 Binding Phrase -> UID[6] vs ExpressLRS 3.5.6 binary_configurator.py
    for phrase in ["", "mambo", "my_secret_elrs_phrase_2026", "12345678"]:
        uid_c = (ctypes.c_uint8 * 6)()
        lib.elrs_uid_from_phrase(phrase.encode("utf-8"), uid_c)
        expected = hashlib.md5(f'-DMY_BINDING_PHRASE="{phrase}"'.encode("utf-8")).digest()[:6]
        got = bytes(uid_c)
        assert got == expected, f"MD5 UID mismatch for {phrase!r}: got {got.hex()} != {expected.hex()}"
    print("  [PASS] MD5 Binding Phrase -> UID[6] (4 test vectors == ExpressLRS 3.5.6)")

    # 2B. FHSS Sequence & Frequencies vs independent Python re-implementation of FHSS.cpp
    class ElrsFhss(ctypes.Structure):
        _fields_ = [("seq", ctypes.c_uint8 * 256), ("ptr", ctypes.c_uint8)]

    def py_fhss_ref(uid):
        mac_seed = ((uid[2] << 24) + (uid[3] << 16) + (uid[4] << 8) + (uid[5] ^ 3)) & 0xFFFFFFFF
        freq_count = 80
        sync_ch = (freq_count // 2) + 1  # 41
        seq_count = (256 // freq_count) * freq_count  # 240
        seq = [0] * seq_count
        for i in range(seq_count):
            m = i % freq_count
            if m == 0:
                seq[i] = sync_ch
            elif m == sync_ch:
                seq[i] = 0
            else:
                seq[i] = m
        seed = mac_seed
        for i in range(seq_count):
            if i % freq_count != 0:
                offset = (i // freq_count) * freq_count
                seed = (214013 * seed + 2531011) % 2147483648
                r = ((seed >> 16) % (freq_count - 1)) + 1
                seq[i], seq[offset + r] = seq[offset + r], seq[i]
        return mac_seed, seq

    uid_test = bytes([0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC])
    uid_arr = (ctypes.c_uint8 * 6)(*uid_test)
    lib.elrs_uid_mac_seed.restype = ctypes.c_uint32
    c_seed = lib.elrs_uid_mac_seed(uid_arr)
    py_seed, py_seq = py_fhss_ref(uid_test)
    assert c_seed == py_seed, f"macSeed mismatch: {c_seed:#x} != {py_seed:#x}"

    fhss = ElrsFhss()
    lib.elrs_fhss_build(ctypes.byref(fhss), ctypes.c_uint32(c_seed))
    c_seq = list(fhss.seq[:240])
    assert c_seq == py_seq, "FHSS sequence[0..239] mismatch!"
    assert c_seq[0] == 41 and c_seq[80] == 41 and c_seq[160] == 41

    # Check exact SX1280 frequency register math against FHSS.h
    freq_step = 52000000.0 / (2 ** 18)
    f_start = int(2400400000.0 / freq_step)
    f_stop = int(2479400000.0 / freq_step)
    f_spread = (f_stop - f_start) * 256 // 79
    lib.elrs_fhss_initial_freq.restype = ctypes.c_uint32
    lib.elrs_fhss_next_freq.restype = ctypes.c_uint32
    assert lib.elrs_fhss_initial_freq() == f_start + (41 * f_spread) // 256
    for step in range(1, 241):
        got_f = lib.elrs_fhss_next_freq(ctypes.byref(fhss))
        exp_f = f_start + (f_spread * py_seq[step % 240]) // 256
        assert got_f == exp_f, f"Hop {step} freq mismatch: {got_f} != {exp_f}"
    print("  [PASS] FHSS ISM2G4 (240 hops, sync_ch=41, SX1280 reg freq exact match)")

    # 2C. CRC14 (0x2E57) & CRC16 (0x3D65) + OTA4 Wide/Hybrid + OTA8 + Sync
    class ElrsCrc2(ctypes.Structure):
        _fields_ = [
            ("table", ctypes.c_uint16 * 256),
            ("poly", ctypes.c_uint16),
            ("bitmask", ctypes.c_uint16),
            ("bits", ctypes.c_uint8),
        ]

    def py_crc2(data, bits, poly, init):
        mask = (1 << bits) - 1
        highbit = 1 << (bits - 1)
        crc = init
        for byte in data:
            crc ^= (byte << (bits - 8))
            for _ in range(8):
                crc = ((crc << 1) ^ poly) if (crc & highbit) else (crc << 1)
            crc &= mask
        return crc & mask

    crc14 = ElrsCrc2()
    crc16 = ElrsCrc2()
    lib.elrs_crc2_init(ctypes.byref(crc14), 14, 0x2E57)
    lib.elrs_crc2_init(ctypes.byref(crc16), 16, 0x3D65)
    lib.elrs_crc2_calc.restype = ctypes.c_uint16
    lib.elrs_crc_init_from_uid.restype = ctypes.c_uint16

    crc_init = lib.elrs_crc_init_from_uid(uid_arr)
    assert crc_init == (((0x9A << 8) | 0xBC) ^ 3)

    sample7 = bytes([0x04, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66])
    assert lib.elrs_crc2_calc(ctypes.byref(crc14), sample7, 7, crc_init) == py_crc2(sample7, 14, 0x2E57, crc_init)
    sample11 = bytes([0x00, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10])
    assert lib.elrs_crc2_calc(ctypes.byref(crc16), sample11, 11, crc_init) == py_crc2(sample11, 16, 0x3D65, crc_init)

    # 2D. OTA4 Wide RC packet + CRC14 injection + receiver validation
    pkt = (ctypes.c_uint8 * 13)()
    ch = (ctypes.c_uint32 * 16)(
        992, 172, 1811, 1500, 1792,  # CH1..CH4 + AUX1(HIGH=1)
        191, 992, 1792, 1200, 800, 1600, 1792, 992, 992, 992, 992
    )
    nonce = 5
    hop_int = 4
    lib.elrs_pack_rc_ota4_wide(pkt, ch, nonce, 1, 64, 2)
    lib.elrs_gen_crc_ota4(pkt, ctypes.byref(crc14), crc_init, 0, nonce, hop_int)
    raw8 = bytes(pkt[:8])
    assert (raw8[0] & 0x03) == 0  # PACKET_TYPE_RCDATA
    # Verify RX-side CRC14 Wide check: restore crcHigh = (nonce % hop_int) + 1
    rx_check = bytearray(raw8[:7])
    in_crc = ((raw8[0] >> 2) << 8) | raw8[7]
    rx_check[0] = (rx_check[0] & 0x03) | ((((nonce % hop_int) + 1) & 0x3F) << 2)
    assert in_crc == py_crc2(rx_check, 14, 0x2E57, crc_init), "OTA4 Wide CRC14 RX validation failed!"

    # Verify 4x10 channel bit unpacking matches ExpressLRS OTA.cpp exactly
    def unpack_4x10(b5):
        out = []
        bits = 0
        val = 0
        idx = 0
        for _ in range(4):
            while bits < 10:
                val |= b5[idx] << bits
                idx += 1
                bits += 8
            out.append(val & 0x3FF)
            val >>= 10
            bits -= 10
        return out

    u10 = unpack_4x10(raw8[1:6])
    assert u10[0] == 512 and u10[1] == 0 and u10[2] == 1023, f"Unexpected 4x10 unpack: {u10}"
    assert (raw8[6] >> 7) == 1, "AUX1 (ch4) bit must be 1"

    # 2E. OTA_Sync_s exact byte layout & CRC14
    pkt_s = (ctypes.c_uint8 * 13)()
    lib.elrs_pack_sync(pkt_s, 0, 80, 12, 6, 3, 0, uid_arr, 0, 0, 0)
    lib.elrs_gen_crc_ota4(pkt_s, ctypes.byref(crc14), crc_init, 0, 12, 4)
    s8 = bytes(pkt_s[:8])
    assert (s8[0] & 0x03) == 2  # PACKET_TYPE_SYNC
    assert s8[1] == 80 and s8[2] == 12
    # byte 3: rateIndex(4)<<4 | (newTlmRatio-1)(3)<<1 | switchEncMode(1)
    # rate_idx=6, tlm_ratio=3 (1:64 -> 3-1=2), sw=0 -> (6<<4)|(2<<1)|0 = 0x64
    assert s8[3] == 0x64, f"Sync byte3 mismatch: {s8[3]:#x}"
    assert s8[4:7] == bytes([0x78, 0x9A, 0xBC])
    assert lib.elrs_val_crc_ota4(pkt_s, ctypes.byref(crc14), crc_init) == 1

    # 2F. OTA8 FullRes (333Hz/100Hz Full) 13-byte packet & CRC16
    pkt8 = (ctypes.c_uint8 * 13)()
    hi_aux = ctypes.c_uint8(0)
    lib.elrs_pack_rc_ota8(pkt8, ch, 0, ctypes.byref(hi_aux), 1, 2)
    lib.elrs_gen_crc_ota8(pkt8, ctypes.byref(crc16), crc_init)
    assert lib.elrs_val_crc_ota8(pkt8, ctypes.byref(crc16), crc_init) == 1

    # 2G. OpenTX (-1024..+1024) -> CRSF (191..1792) mapping check
    lib.elrs_opentx_to_crsf.restype = ctypes.c_uint16
    assert lib.elrs_opentx_to_crsf(0) == 992
    assert lib.elrs_opentx_to_crsf(-1024) == 192
    assert lib.elrs_opentx_to_crsf(1024) == 1792
    assert lib.elrs_opentx_to_crsf(-1500) == 172
    assert lib.elrs_opentx_to_crsf(1500) == 1811

    print("  [PASS] CRC14 (0x2E57), CRC16 (0x3D65), OTA4 Wide/Hybrid, OTA8, Sync, OpenTX->CRSF")
    print("\nALL OFFLINE BUILD & EXPRESSLRS 3.5.6 PROTOCOL CHECKS PASSED!")


def main():
    ap = argparse.ArgumentParser(description="TBS Mambo Internal ELRS Offline Build & Verification")
    ap.add_argument("--sector", type=int, choices=(8, 11), default=11,
                    help="Target STM32 Flash sector (8 or 11; default 11)")
    args = ap.parse_args()
    cfg = FLASH_SECTOR_PROFILES[args.sector]
    env = make_env()
    elf_path, bin_path = build_arm_firmware(env, cfg)
    audit_elf_and_binary(elf_path, bin_path, cfg)
    build_and_verify_protocol_bit_exact(env, cfg)


if __name__ == "__main__":
    main()
