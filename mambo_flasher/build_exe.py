# -*- coding: utf-8 -*-
r"""PyInstaller 打包与便携版装配脚本。

用法：
  python -B mambo_flasher/build_exe.py
  python -B mambo_flasher/build_exe.py --zip dist/MamboFlasher-portable.zip
可选环境变量：
  MAMBO_BUILD_TEMP     自定义构建临时目录（默认 mambo_flasher/build）
  STLINK_UTILITY_DIR   ST-LINK Utility 安装目录（用于装配便携 tools\stlink）
  STLINK_DRIVER_DIR    ST-Link USB 驱动目录
"""
from __future__ import annotations

import os
import shutil
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
BUILD_TEMP = Path(os.environ.get("MAMBO_BUILD_TEMP") or (ROOT / "build"))

STLINK_UTILITY_DIR = Path(os.environ.get(
    "STLINK_UTILITY_DIR",
    r"C:\Program Files (x86)\STMicroelectronics\STM32 ST-LINK Utility\ST-LINK Utility",
))
STLINK_DRIVER_DIR = Path(os.environ.get(
    "STLINK_DRIVER_DIR",
    r"C:\Program Files (x86)\STMicroelectronics\STM32 ST-LINK Utility\ST-LINK_USB_V2_1_Driver",
))
SYSWOW64_DIR = Path(r"C:\Windows\SysWOW64")

PORTABLE_README = """Mambo 刷写工具（便携版 / Portable）
==================================================

1. 开箱即用
   - 解压整个 MamboFlasher 文件夹到任意目录后，直接双击 MamboFlasher.exe 即可运行（首次会弹出 Windows 管理员授权 UAC，点「是」即可）。
   - 无需安装 Python、无需安装 STM32 ST-LINK Utility（已内置在 tools\\stlink\\）。
   - 若新电脑首次插 ST-Link 无法识别，请运行 tools\\stlink\\driver\\dpinst_amd64.exe 安装官方驱动。

2. 内置固件目录（firmware\\）
   - 当前内置固件：firmware\\Mambo_FTX1.3.0_ELRS3.5.6_S8.bin（TBS Mambo 双系统：FreedomTX 1.3.0 + ELRS 3.5.6 S8）。
   - 打开程序会自动加载 firmware\\ 中的内置固件，也可在「内置固件」下拉框直接切换。
   - 点击「选择固件…」会直接打开 firmware\\ 文件夹，方便勾选或切换其他目录固件。
   - 日后更新固件：直接把新的 .bin 放入 firmware\\ 文件夹，重启程序或点击「刷新列表」即可选用。

3. 重要注意事项（务必阅读）
   - 使用 ST-Link 前，必须先将遥控器连接 USB 并选择「Agent HID」模式（保持稳定供电），再接三线 ST-Link（GND / SWDIO / SWCLK）。
   - ST-Link 刷写或整片恢复完成后默认保持芯片暂停（不自动热复位），请先拔掉 USB 与 ST-Link 彻底断电关机，再重新开机，避免板载 SD 卡未冷重启触发 Bad radio data 重置遥控器设置。
   - 刷写前务必先用 ST-Link 做「全片备份（1 MiB）」，并同时建议在 USB Storage 模式下备份遥控器 SD 盘的 RADIO\\、MODELS\\、CROSSFIRE\\EEPROM.bin。
   - 仅 TBS Mambo（STM32F407 / FreedomTX 1.3.0 / ELRS 3.5.6）经过实机验证，其他设备或版本风险自负。
"""


def _assemble_portable(app_dir: Path) -> None:
    # 1. 装配专用固件目录 firmware\（仅包含 mambo_flasher\firmware\ 中的固件）
    fw_src = ROOT / "firmware"
    fw_dst = app_dir / "firmware"
    fw_dst.mkdir(parents=True, exist_ok=True)
    for old in fw_dst.glob("*.bin"):
        old.unlink()
    copied_fw = []
    if fw_src.is_dir():
        for src in sorted(fw_src.glob("*.bin")):
            shutil.copy2(src, fw_dst / src.name)
            copied_fw.append(src.name)
    print("Bundled firmware:", copied_fw, flush=True)

    # 2. 装配便携 ST-LINK_CLI + 依赖 DLL + FlashLoader + 驱动包
    st_dst = app_dir / "tools" / "stlink"
    st_dst.mkdir(parents=True, exist_ok=True)
    for fname in ("ST-LINK_CLI.exe", "STLinkUSBDriver.dll"):
        src = STLINK_UTILITY_DIR / fname
        if src.is_file():
            shutil.copy2(src, st_dst / fname)
    for dll in ("mfc140.dll", "msvcp140.dll", "vcruntime140.dll"):
        src = SYSWOW64_DIR / dll
        if src.is_file():
            shutil.copy2(src, st_dst / dll)
    fl_src = STLINK_UTILITY_DIR / "FlashLoader"
    fl_dst = st_dst / "FlashLoader"
    if fl_src.is_dir():
        if fl_dst.exists():
            shutil.rmtree(fl_dst)
        shutil.copytree(fl_src, fl_dst)
    drv_dst = st_dst / "driver"
    if STLINK_DRIVER_DIR.is_dir():
        if drv_dst.exists():
            shutil.rmtree(drv_dst)
        shutil.copytree(STLINK_DRIVER_DIR, drv_dst)

    # 3. 写入便携版使用说明
    (app_dir / "使用说明.txt").write_text(PORTABLE_README, encoding="utf-8")


def _make_portable_zip(app_dir: Path, zip_path: Path) -> None:
    skip_dirs = {"logs", "backups", "__pycache__"}
    skip_files = {"debug.log"}
    zip_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_zip = zip_path.with_suffix(".zip.part")
    count = 0
    with zipfile.ZipFile(tmp_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
        for item in sorted(app_dir.rglob("*")):
            rel = item.relative_to(app_dir)
            if any(part in skip_dirs for part in rel.parts):
                continue
            if item.is_file():
                if item.name in skip_files or item.suffix.lower() == ".log":
                    continue
                arcname = Path("MamboFlasher") / rel
                zf.write(item, arcname.as_posix())
                count += 1
    os.replace(tmp_zip, zip_path)
    print("Portable ZIP:", zip_path, "files:", count, "size:", zip_path.stat().st_size, flush=True)


def main() -> int:
    BUILD_TEMP.mkdir(parents=True, exist_ok=True)
    from PyInstaller.__main__ import run as pyi_run  # type: ignore

    onefile = "--onefile" in sys.argv
    zip_out: Path | None = None
    if "--zip" in sys.argv:
        idx = sys.argv.index("--zip")
        if idx + 1 >= len(sys.argv):
            raise SystemExit("--zip requires an output path")
        zip_out = Path(sys.argv[idx + 1])

    dist = ROOT / "dist"
    work = BUILD_TEMP / ("work_onefile" if onefile else "work")
    spec = BUILD_TEMP / "spec"
    for p in (dist, work, spec):
        p.mkdir(parents=True, exist_ok=True)

    args = [
        str(ROOT / "launcher.py"),
        "--name=MamboFlasher",
        "--onefile" if onefile else "--onedir",
        "--windowed",
        "--uac-admin",
        "--clean",
        "--noconfirm",
        "--paths=%s" % ROOT.parent,
        "--hidden-import=hid",
        "--collect-all=customtkinter",
        "--collect-all=darkdetect",
        "--distpath=%s" % dist,
        "--workpath=%s" % work,
        "--specpath=%s" % spec,
    ]
    print("PyInstaller args:", args, flush=True)
    pyi_run(args)
    app_dir = dist / "MamboFlasher"
    exe = (dist / "MamboFlasher.exe") if onefile else (app_dir / "MamboFlasher.exe")
    if not exe.is_file():
        return 1
    if not onefile:
        _assemble_portable(app_dir)
        if zip_out is not None:
            _make_portable_zip(app_dir, zip_out)
    print("EXE:", exe, "exists:", exe.is_file(), "size:", exe.stat().st_size)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
