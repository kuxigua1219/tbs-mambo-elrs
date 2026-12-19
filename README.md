# TBS Mambo ELRS & Mambo Flasher

适用于 **TBS Mambo（STM32F407 / FreedomTX 1.3.0）** 的内置 **ExpressLRS 3.5.6** 双系统固件源码与三通道图形刷写工具（ST-Link / USB HID / WiFi OTA）。

> **重要免责声明**：本项目为第三方爱好者开源项目，与 TBS、ExpressLRS、FreedomTX 官方无任何关联。刷写固件存在变砖、配置或模型丢失、保修失效等固有风险，仅 **TBS Mambo（STM32F407 / FreedomTX 1.3.0 / ELRS 3.5.6）** 经过实机验证。使用本项目及 Release 发行包产生的任何后果均由使用者自行承担。

---

## 直接下载使用（Windows 发行版）

前往本仓库右侧 **[Releases](../../releases)** 下载最新发行版（含开箱即用程序与说明文档）：

| 发行版 | 文件名示例 | 适用场景 |
| --- | --- | --- |
| **EXE 安装版** | `MamboFlasher-Setup-*.exe` | 标准 Windows 安装向导，自动创建桌面/开始菜单快捷方式（含一键打开 `firmware\` 固件目录）及系统卸载 |
| **ZIP 便携版** | `MamboFlasher-Portable-*.zip` | 解压到任意文件夹或 U 盘双击 `MamboFlasher.exe` 即可运行 |

> 两个版本功能完全一致，均自带内置固件列表（`firmware\` 目录，日后放入新 `.bin` 点「刷新列表」即可更新），并保留手动「选择固件…」功能（默认直接打开 `firmware\` 文件夹）。

### 最快上手

1. 下载安装版或便携版，启动 **MamboFlasher.exe**，阅读并接受免责声明。
2. 先在 **ST-Link 页**做全片备份，并在遥控器 **USB Storage** 模式备份 SD 卡设置。
3. 在顶部「内置固件」选择 `Mambo_FTX1.3.0_ELRS3.5.6_S8.bin`。
4. 有 ST-Link 时按下方 ST-Link 教程刷写；没有 ST-Link 时按 USB HID 教程刷写。
5. 刷完按提示冷重启，进入 ELRS；需要 TBS 时使用下方的 **ELRS ↔ TBS 切换教程**。

---

## 完整使用教程

### 一、安装与启动

**安装版**：双击安装版 EXE → 阅读说明 → 选择安装位置 → 可选创建桌面快捷方式 → 安装完成后启动。开始菜单中还可以打开「内置固件目录 (firmware)」。

**便携版**：把 ZIP **完整解压**到一个文件夹，不能只解压 EXE；双击文件夹内的 `MamboFlasher.exe`。首次启动若弹出 Windows 管理员授权，请确认允许。

**更新内置固件**：把新的 `.bin` 放到程序同级的 `firmware\` 文件夹 → 重启程序或点「刷新列表」→ 在内置固件下拉框选择。手动选择外部固件时，点击「选择固件…」会默认打开这个文件夹。

### 二、刷写前的两套备份

| 备份对象 | 保存位置 | 操作 |
| --- | --- | --- |
| STM32 全部固件 | ST-Link 备份的 1 MiB `.bin` | ST-Link 页 →「全片备份」，保存到安全位置，保留旁边的 SHA256 文件 |
| 遥控器设置、模型、高频头设置 | 内部 SD 卡 | USB 选 **USB Storage**，复制 `RADIO\`、`MODELS\`、`CROSSFIRE\EEPROM.bin` |

> **1 MiB 全片备份不包含 SD 卡设置。** 恢复全片固件不会自动恢复 `RADIO/radio.bin`、模型或 `CROSSFIRE/EEPROM.bin`。

### 三、用 ST-Link 刷写（推荐）

1. 遥控器插 USB 并选择 **Agent HID**，保持正常开机。
2. 连接三线 ST-Link：`GND`、`SWDIO`、`SWCLK`；不要另接 3.3 V 电源线。
3. 打开工具，顶部 ST-Link 应显示已连接；如未连接，点「重新扫描」并检查接线和 Agent HID 模式。
4. 在内置固件列表选择主控整包。工具会自动设置地址 `0x0800C000`，不要手改地址。
5. 保留「写后回读校验」开启。刷主控包时默认「保留现有 ELRS 配置（不覆盖 S9）」开启：已有 ELRS 配置时只更新 S3–S8。
6. 点「开始刷写」→ 阅读确认窗口 → 勾选同意 →「确认刷写」。等待写入、校验和暂停提示全部完成。
7. **不要直接点热复位**：默认流程保持 `-Halt`。拔 USB、断开 ST-Link 或彻底断电，再冷启动遥控器。

> ST-Link 整片恢复是另一项操作：只接受 1 MiB 镜像，写入 `0x08000000` 并覆盖全部扇区，不能用来恢复 SD 卡设置。

### 四、用 USB HID 刷写（无 ST-Link）

1. 顶部选择主控整包，不要用 ELRS 单扇区固件或 1 MiB 全片备份。
2. 进入 **USB HID 刷写**页，保持默认起始偏移 `0xC000` 与工具自动计算的长度，不要随意扩大。
3. 如已在 ST-Link 页做过全片备份，可保持写后回读校验开启；USB 本身不能整片刷写。
4. 点「开始刷写」并确认，等待 ENTER、数据传输、FINAL ASK 和校验完成。
5. 按提示重新插拔 USB 或冷重启。

### 五、WiFi 配置与无线刷写

1. 在 ELRS 菜单进入 **WiFi Update**，让遥控器开启 Mambo WiFi。
2. 电脑连接该 WiFi，打开工具 **WiFi 配置与刷写**页，默认地址 `ws://192.168.4.1/ws`。
3. 点「连接并握手」，读取当前配置；修改包率、遥测、开关模式、功率、动态功率、天线、Model Match 或对频短语。
4. 点「保存配置到遥控器」。清空对频短语会恢复硬件 UID。
5. 无线刷写只针对 ELRS 所在扇区（S8/S11），不要选择主控整包或整片备份。
6. 页面底部可使用「重启回 ELRS」或「重启切回原厂 TBS」。

---

## ELRS ↔ TBS 切换教程（重点）

### 先理解：不是重新刷机

本项目是 **FreedomTX + ELRS + 原厂 TBS Tracer 共存**：

- **ELRS**：运行在 S8 或 S11 的内置 ELRS 固件。
- **TBS**：原厂 FreedomTX 界面与 S10 的 Mambo Tracer。
- 切换只改变启动目标，**不需要每次重新刷写**。

### A. ELRS → TBS：用 ELRS 菜单（最方便）

1. 在遥控器打开 ELRS 菜单，找到 **`Reboot->TBS`**。
2. 确认 **AUX1 / CH5 没有解锁**。当前固件将 CH5 > 1500 µs 视为已解锁，菜单会显示 **`Disarm first`**；先把解锁开关打到未解锁位置。
3. 选择 `Reboot->TBS` 并执行，等待遥控器重启。
4. 重启后应回到原厂 **FreedomTX / TBS Tracer** 界面。

> 如果没有反应，先检查是否仍处于 `Disarm first`；不要在飞行器已解锁或可能驱动电机时操作。

### B. ELRS → TBS：用 WiFi 或 Mambo Flasher

- **WiFi 页面**：进入 ELRS 的 WiFi Update → 连接 Mambo WiFi → 点 **「重启切回原厂 TBS Tracer」**。
- **Mambo Flasher**：WiFi 页连接成功后点 **「重启切回原厂 TBS」**，在确认框确认。

这两个入口都会发送切回 TBS 的重启命令，随后遥控器重启到原厂 TBS Tracer。

### C. TBS → ELRS：开机选择

1. 正常关机后重新开机。
2. 按项目使用的双系统开机选择方式进入 **ELRS**（S8/S11），不要进入普通 TBS 启动项。
3. 进入后检查 ELRS 菜单是否出现、内置模块是否在线。

> 如果开机仍进入 TBS，通常是未执行 ELRS 启动选择、S8/S11 固件未刷入，或之前整片恢复成了不含 ELRS 的原厂镜像。此时不要反复切换；先确认当前固件包确实是双系统主控包，再按 ST-Link/USB 教程刷写。

### D. 切换后检查

| 检查项 | 正常现象 |
| --- | --- |
| ELRS 菜单 | 能看到包率、功率、Bind、WiFi Update、Reboot->TBS |
| TBS 界面 | 原厂 FreedomTX 正常启动，内置 Mambo Tracer 在线 |
| 模型与设置 | 切换本身不应清空 SD 卡设置；若出现 Bad radio data，先停止使用并恢复 SD 备份 |
| 对频 | 不要混用他人的 UID/对频短语；必要时重新绑定自己的接收机 |

---

## 恢复与故障排查

### 只恢复固件

ST-Link 页 →「选择备份…」选择 1 MiB 全片备份 →「整片恢复」→ 校验 → 按提示彻底断电冷重启。

### 恢复遥控器设置和模型

遥控器 USB 选 **USB Storage**，把备份的 `RADIO\`、`MODELS\`、`CROSSFIRE\EEPROM.bin` 写回对应目录，安全弹出后冷重启。

### 常见问题

- **No target connected**：确认遥控器已插 USB 且选择 Agent HID；检查三线 SWD；重新扫描。
- **ST-Link 刷写后黑屏/无反应**：按提示彻底断电冷重启；若仍失败，用已验证的 1 MiB 备份整片恢复。
- **Bad radio data / 校准丢失**：这是 SD 卡设置问题，不是 1 MiB 固件备份能单独修复的；恢复 `RADIO/radio.bin`、`models.txt` 和模型文件。
- **高频头不显示**：先拔 USB 并冷重启；检查模型是否开启 Internal RF；ELRS 与 TBS Tracer 的显示名称不同。
- **ELRS 没有 WiFi**：先在 ELRS 菜单启动 WiFi Update，电脑再连接 Mambo WiFi。
- **刷写后想回原厂**：用 ST-Link 整片恢复 1 MiB 备份；必要时另行恢复 SD 卡设置。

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
