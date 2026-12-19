# TBS Mambo ELRS & Mambo Flasher

适用于 **TBS Mambo（STM32F407 / FreedomTX 1.3.0）** 的内置 **ExpressLRS 3.5.6** 双系统固件源码与三通道图形刷写工具（ST-Link / USB HID / WiFi OTA）。

> **重要免责声明**：本项目为第三方爱好者开源项目，与 TBS、ExpressLRS、FreedomTX 官方无任何关联。刷写固件存在变砖、配置或模型丢失、保修失效等固有风险，仅 **TBS Mambo（STM32F407 / FreedomTX 1.3.0 / ELRS 3.5.6）** 经过实机验证。使用本项目及 Release 发行包产生的任何后果均由使用者自行承担。

---

## 直接下载使用（Windows 发行版）

前往本仓库右侧 **[Releases](../../releases)** 下载最新发行版（含开箱即用程序与说明文档）：

| 发行版 | 文件名示例 | 适用场景 |
| --- | --- | --- |
| **EXE 安装版** | `MamboFlasher-安装版-*.exe` | 标准 Windows 安装向导，自动创建桌面/开始菜单快捷方式（含一键打开 `firmware\` 固件目录）及系统卸载 |
| **ZIP 便携版** | `MamboFlasher-便携版-*.zip` | 解压到任意文件夹或 U 盘双击 `MamboFlasher.exe` 即可运行 |

> 两个版本功能完全一致，均自带内置固件列表（`firmware\` 目录，日后放入新 `.bin` 点「刷新列表」即可更新），并保留手动「选择固件…」功能（默认直接打开 `firmware\` 文件夹）。

---

## 核心特性

### 1. Mambo Flasher 图形刷写工具（`mambo_flasher/`）
- **ST-Link 刷写通道**：SWD 480K HotPlug + `-Dump` 高速回读校验、自动检测并解锁 STM32F407 `WRP` 写保护、全片 1 MiB 备份（双读校验 SHA256）与整片恢复闭环、刷主控包时默认「保留现有 ELRS 配置（不覆盖 S9）」、写后默认保持 `-Halt` 提示断电冷重启以防止热复位触发 `Bad radio data` 重置遥控器设置。
- **USB HID 刷写通道**：走原厂 Bootloader 写入主控分区 S3–S9，支持前置健康检查、自动等待 `TBS BOOTLOADER` 重枚举、可选 ST-Link 回读校验与失败自动回退。
- **WiFi 配置与 OTA 通道**：直连原厂 Mambo WiFi（`ws://192.168.4.1/ws`），读写 ELRS 参数（包率、遥测、开关模式、功率、动态功率、天线、Model Match、对频短语），支持无线刷写 ELRS 单扇区与重启切换 ELRS / 原厂 TBS Tracer。
- **中英文双语界面**：CustomTkinter 黑白圆角风格，整页滚动与自由缩放，自动 UAC 提权保证备份写入权限。

### 2. Mambo 内置 ELRS 3.5.6 固件源码（`firmware/mambo_elrs/`）
- 原生运行于 TBS Mambo STM32F407（Sector 8 `0x08080000` 或 Sector 11 `0x080E0000`），直驱板载 SX1281 射频芯片与摇杆校准读取。
- 完整实现 ExpressLRS 3.5.6 协议（`elrs_proto.c`）、Sector 9 掉电磨损均衡配置存储与 WiFi CRSF OTA（`flash_ota.c` + `mambo_elrs_wifi_ota.html`）。
- 附离线编译与安全审计脚本 `build_elrs.py`（通过 Zig 交叉编译 ARM Cortex-M4 并支持 Capstone `.ramfunc` 安全边界扫描）。

---

## 使用前必读注意事项

1. **务必先备份**：刷写前请先用 ST-Link 做 **1 MiB 全片备份**并妥善保存；同时强烈建议在遥控器 **USB Storage** 模式下备份内部 SD 盘中的 `RADIO/`、`MODELS/` 与 `CROSSFIRE/EEPROM.bin`。
2. **ST-Link 连接前置条件**：使用 ST-Link 前，必须**先将遥控器连接 USB 并选择「Agent HID」模式**（保持稳定供电），再连接三线 ST-Link（`GND / SWDIO / SWCLK`，勿接 3.3 V 电源线以免倒灌冲突）。
3. **ST-Link 刷完请冷重启**：写完并校验一致后工具默认保持芯片暂停（`-Halt`），请**拔掉 USB 线并彻底断电关机后再重新开机**，确保板载 SD 卡随主控一起冷启动，避免出现 `Bad radio data`。

---

## 仓库目录结构

```text
.
├── mambo_flasher/              # Python + CustomTkinter 三通道图形刷写工具源码
│   ├── app.py                  # 主界面与三通道调度
│   ├── stlink.py               # ST-LINK_CLI 封装（480K / -Dump / WRP 检查）
│   ├── usb_flash.py            # USB HID 原厂 Bootloader 刷写
│   ├── wifi_ota.py             # WiFi WebSocket 参数配置与 OTA
│   ├── crsf.py                 # CRSF 协议编解码与 CRC 校验
│   ├── firmware.py             # 固件结构化识别与分区护栏
│   ├── i18n.py                 # 中英文文案
│   ├── build_exe.py            # PyInstaller 便携版打包脚本
│   ├── installer.iss           # Inno Setup 6 Windows 安装版脚本
│   └── README.md               # 刷写工具详细文档
├── firmware/
│   └── mambo_elrs/             # TBS Mambo 内置 ELRS 3.5.6 固件 C 源码与离线网页
├── requirements.txt            # Python 依赖
├── LICENSE                     # MIT 开源许可证
└── README.md
```

---

## 从源码运行与构建

### 运行刷写工具
```powershell
pip install -r requirements.txt
python -B -m mambo_flasher
```

### 打包 Windows 便携版 / 安装版
```powershell
# 1. 打包便携目录与 ZIP（需安装 pyinstaller）
python -B mambo_flasher/build_exe.py --zip dist/MamboFlasher-portable.zip

# 2. 编译单文件 Windows 安装版 EXE（需安装 Inno Setup 6）
iscc mambo_flasher/installer.iss
```

### 编译 Mambo ELRS 固件
```powershell
# 需安装 zig（加入 PATH 或通过环境变量 ZIG 指定）及 capstone（用于 .ramfunc 扫描）
python -B firmware/mambo_elrs/build_elrs.py --sector 8
```

---

## 开源协议

本项目源代码基于 [MIT License](LICENSE) 开源。
