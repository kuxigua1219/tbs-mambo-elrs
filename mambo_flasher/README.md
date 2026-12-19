# Mambo 刷写工具（Mambo Flasher）

TBS Mambo 主控 / 内置 ELRS 固件刷写工具，三种通道合一：

| 通道 | 用途 | 说明 |
| --- | --- | --- |
| ST-Link | 全片备份、整片恢复、主控分区/单扇区刷写、回读校验、WRP 写保护检查与解锁、MCU 复位 | 调用系统 `ST-LINK_CLI.exe`（`-NoPrompt -c SWD FREQ=480 HOTPLUG`，`-Dump` 高速回读） |
| USB HID | 走原厂 bootloader 刷主控分区 S3–S9 | 移植自真机验证过的 `flash_oneclick.py`；可选整片备份比对与失败自动回退 |
| WiFi | ELRS 参数读写与无线刷写 | 原厂 Mambo WiFi `ws://192.168.4.1/ws` ↔ STM32 UART4，复刻原离线网页全部功能 |

## 适用范围（重要）

- **标准刷写**：仅 TBS Mambo（STM32F407 / FreedomTX 1.3.0 / ELRS 3.5.6）经过实际验证。
- **其他设备、其他固件版本：一律实验性，未做过实验**，由此产生的后果由使用者自行承担。
- **ST-Link 前置条件与防丢设置（重要）**：使用 ST-Link 前必须**先插 USB 并选择「Agent HID」模式**（保持稳定供电），再连接三线 SWD（`GND / SWDIO / SWCLK`）；写完并校验通过后默认保持暂停（`-Halt`）不执行带电热复位（`-Rst`），请拔掉 USB 与 ST-Link 彻底断电后再冷重启，避免板载 SD 卡未冷重启触发 `Bad radio data` 重置设置。
- **备份与数据丢失提醒**：ST-Link 刷写或整片恢复会擦写目标扇区，可能导致设置/ELRS 配置等数据丢失；刷写前务必先用 ST-Link 做 **全片备份（1 MiB）**，并建议同时备份遥控器虚拟 U 盘中的 `RADIO/` 与 `MODELS/`。
- **权限说明**：打包版 `MamboFlasher.exe` 内置 UAC 管理员清单（`--uac-admin`），双击启动自动请求所需权限，无需再手动右键「以管理员身份运行」。

## 免责声明

本工具为第三方爱好者作品，与 TBS / ExpressLRS / FreedomTX 官方无关。刷写固件存在固有风险，可能导致设备变砖、功能异常、配置或模型数据丢失、保修失效。**使用本工具即表示你理解并自愿承担全部风险与后果；作者与提供者不对任何直接或间接损失承担任何责任。**

程序每次启动会显示免责声明，刷写前还会弹出确认窗口，需要勾选同意后才能继续。

## 运行

源码运行（需要 Python 3.12、`hidapi` 与 `customtkinter`，安装依赖见仓库根目录 `requirements.txt`）：

```powershell
pip install -r requirements.txt
python -B -m mambo_flasher
```

打包：

```powershell
python -B mambo_flasher/build_exe.py                                       # 默认 onedir 便携目录：dist\MamboFlasher\
python -B mambo_flasher/build_exe.py --zip dist\MamboFlasher-portable.zip  # 同时输出便携版 ZIP
python -B mambo_flasher/build_exe.py --onefile                             # 可选单文件：dist\MamboFlasher.exe（依赖系统 TEMP）
iscc mambo_flasher/installer.iss                                           # 使用 Inno Setup 6 输出单文件 Windows 安装版 EXE
```

- **onedir 便携版（默认交付）**：内置 `firmware\` 专用固件目录、`tools\stlink\` 便携 `ST-LINK_CLI.exe` 及驱动安装包，解压到任意 Windows 电脑双击即用；不依赖系统临时目录解包。
- **EXE 安装版（`installer.iss`）**：与便携版逐文件完全一致，增加标准 Windows 安装向导、桌面与开始菜单快捷方式（含一键「打开内置固件目录」）、可选 ST-Link 驱动安装与系统卸载，并自动开放 `firmware\` / `backups\` / `logs\` 写入权限。
- **onefile（可选）**：只有一个 exe，但每次启动要解压到系统 TEMP；若临时目录被清理工具、杀毒软件或权限限制卡住，会报 `Could not create temporary directory!` 无法启动。
- 打包后日志在 exe 同级 `logs\`，全片备份默认在 exe 同级 `backups\`。

## 使用教程

### 1. 启动与固件选择

- 安装版：安装后从开始菜单或桌面启动；便携版：完整解压 ZIP 后双击 `MamboFlasher.exe`。
- 顶部「内置固件」下拉框选择 `Mambo_FTX1.3.0_ELRS3.5.6_S8.bin`；也可点「选择固件…」手动选择。
- 「选择固件…」默认打开程序同级 `firmware\` 文件夹。新增固件后放入该目录，点「刷新列表」。

### 2. 刷写前备份

- ST-Link 页点「全片备份」，保存 1 MiB `.bin` 与 SHA256 文件。
- 遥控器 USB 选 USB Storage，另行备份 SD 卡 `RADIO\`、`MODELS\`、`CROSSFIRE\EEPROM.bin`。全片备份不包含这些 SD 设置。

### 3. ST-Link 刷写

1. 遥控器插 USB 选 **Agent HID**，保持开机。
2. 接三线 SWD：`GND/SWDIO/SWCLK`，不要另接 3.3 V。
3. 选择主控整包，地址自动为 `0x0800C000`。
4. 保持回读校验；默认「保留现有 ELRS 配置（不覆盖 S9）」可在已有配置时跳过 S9。
5. 点「开始刷写」，勾选风险确认，等待写入与校验。
6. 完成后默认保持 `-Halt`，不要热复位；拔 USB、断电后冷重启。

### 4. USB HID 刷写

- 仅选择主控整包或合法主控 payload，不支持 ELRS 单扇区和 1 MiB 整片刷写。
- 保持起始偏移 `0xC000` 和默认长度；点「开始刷写」，等待数据传输和校验。
- USB 页的备份状态与 ST-Link 页关联，只用于可选回读比对/失败回退。

### 5. WiFi 配置、无线刷写与切换

1. ELRS 菜单进入 **WiFi Update**，电脑连接 Mambo WiFi。
2. 工具 WiFi 页使用 `ws://192.168.4.1/ws`，点「连接并握手」。
3. 修改参数后点「保存配置到遥控器」。
4. 无线刷写只接受 S8/S11 ELRS 固件，不触碰原厂 Bootloader、FreedomTX 和 Tracer。
5. 可点「重启回 ELRS」或「重启切回原厂 TBS」。

## ELRS 与 TBS 如何切换

### ELRS → TBS

**方法一：ELRS 菜单（推荐）**

1. 打开 ELRS 菜单，找到 `Reboot->TBS`。
2. 确认 AUX1/CH5 未解锁；若显示 `Disarm first`，先将 CH5 解锁开关打到未解锁位置。
3. 执行 `Reboot->TBS`，等待重启进入原厂 FreedomTX / TBS Tracer。

**方法二：WiFi 或工具**

- WiFi 页面点「重启切回原厂 TBS Tracer」。
- Mambo Flasher WiFi 页点「重启切回原厂 TBS」并确认。

### TBS → ELRS

正常关机后重新开机，按双系统开机选择方式进入 ELRS（S8/S11）。如果仍进入 TBS，检查是否执行了 ELRS 启动选择，以及当前是否已经刷入包含 ELRS 的双系统主控包；整片恢复原厂镜像后不会自动出现 ELRS。

### 切换不是刷写

ELRS 与 TBS 是共存启动目标，切换不需要重新刷写；切换也不应清空 SD 卡模型和设置。若出现 `Bad radio data`，应恢复 SD 卡设置备份，而不是只恢复 1 MiB 固件。

## 恢复

- **固件**：ST-Link 页选择 1 MiB 全片备份 →「整片恢复」→ 校验 → 彻底断电冷重启。
- **设置/模型**：USB Storage 模式下恢复 `RADIO\`、`MODELS\`、`CROSSFIRE\EEPROM.bin`，安全弹出后冷重启。

## 故障排查

- `No target connected`：先插 USB 选 Agent HID，再查三线 SWD 并重新扫描。
- ST-Link 完成后不要直接热复位，按提示冷重启。
- 高频头不显示：拔 USB 冷重启，并检查模型 Internal RF 是否开启。
- ELRS 没有 WiFi：先在 ELRS 菜单进入 WiFi Update。

---

## 界面

- 默认中文，可切换 English（右上角）；黑白配色、圆角控件（CustomTkinter），整页支持鼠标滚轮上下滚动，窗口四边可自由拖拽缩放。
- 顶部设备识别：USB HID / ST-Link / WiFi 热点，每 5 秒自动扫描（ST-Link 周期扫描仅用 `-List` 不打扰 SWD 总线；启动、探针新插入或点击「重新扫描」时探测目标芯片与 `WRP` 状态）。
- 本地固件选择器：三种通道共用；支持「内置固件列表（`firmware\`）」下拉直选与「刷新列表」（日后放入新 `.bin` 即可更新），启动自动加载首个内置固件；同时完整保留手动路径栏与「选择固件…」弹窗（默认直接打开 `firmware\` 文件夹）。ELRS 固件会校验镜像头（SP=0x20020000、Magic="ELRS"、Entry=0x08080021 或 0x080E0021）并自动识别目标扇区。
- ST-Link 页：目标地址（按固件类型自动确定、只读）、写后回读校验、保留现有 ELRS 配置（不覆盖 S9）、1 MiB 整片备份文件选择（全片备份完成后自动填入）、全片备份、整片恢复、刷写、复位。
- USB HID 页：起始偏移（默认 0xC000）、长度（默认 0xA3FE0，纯 payload 固件自动填实际长度）、自动关联 ST-Link 页已选 1 MiB 备份文件（只读展示）、失败自动回退、写后 ST-Link 整片回读校验（默认开；关闭时结果显示「数据已发送，未校验」，不会当作刷写成功）。
- WiFi 页：连接握手（自动 0x7C→0x32）、设备信息、包率/遥测/开关模式/功率/动态功率/天线/Model Match/对频短语、保存配置、清空短语、重启 ELRS / 切回原厂 TBS、WiFi 刷写。
- 弹窗快捷键：免责声明与普通提示回车确认、Esc 关闭；刷写确认需先勾选同意，回车才生效。

## 固件识别规则

| 类型 | 判定 | 可用通道 |
| --- | --- | --- |
| ELRS 固件 | 镜像头 SP=0x20020000、Magic="ELRS"、Entry=0x08080021(S8) 或 0x080E0021(S11)，且 64 B ≤ 大小 ≤ 128 KiB（超界直接拒绝加载） | WiFi、ST-Link 单扇区 |
| 整片镜像 | 恰好 1 MiB | ST-Link 整片恢复（地址 0x08000000） |
| 主控整包（含 S0–S2 前导） | 恰好 768 KiB | USB、ST-Link（取 `0xC000` 之后的内容写 0x0800C000） |
| 纯主控 payload | 48 字节对齐且 ≤ 主控分区大小 | USB、ST-Link（从偏移 0 写 0x0800C000，不会截断官方 FreedomTX） |
| 其他尺寸 | 布局无法无歧义判定 | 拒绝刷写 |

USB 通道只接受主控包；ST-Link 主控包地址强制 0x0800C000 且终点不超过 0x080C0000，S10/S11 只有「整片恢复」可写。

## 数据与日志

- 全片备份默认保存到 `mambo_flasher/backups/`（可另选路径），同时写出 `.sha256.txt`。
- 运行日志：程序同级 `logs\app.log`（源码运行可通过环境变量 `MAMBO_LOG_DIR` 自定义）。
- 打包临时文件：默认 `mambo_flasher/build/`（可通过环境变量 `MAMBO_BUILD_TEMP` 自定义）。

## 安全护栏

- USB：只允许主控可写分区 S3–S9、48 字节对齐；仅接受布局经结构识别的主控包；失败自动回退必须显式提供整片备份并勾选；回退自身失败会显示专用警示。
- ST-Link：未知格式固件直接拒绝；整片恢复要求 1 MiB 镜像；主控包地址强制 0x0800C000 且终点不超过 0x080C0000；写后可回读校验。
- WiFi：只擦写 ELRS 所在扇区（S8/S11），非 ELRS 固件直接拒绝；分片 ACK 偏移校验、失败重试 5 次、首片丢失自动重发 OTA_BEGIN、全片 CRC32 校验。
- 并发：设备扫描与 USB/WiFi 刷写共用同一把互斥锁（`threading.RLock`），避免 SWD 探测与刷写并行。

## 打包前递归审查记录

独立审查 4 轮，每轮只报中高风险，修复后复审：

| 轮次 | 报出 | 处理 |
| --- | --- | --- |
| 1 | 10 高 5 中 | ST-Link 地址护栏、固件布局统一提取、USB 类型门控、ELRS 超扇区硬拒绝、USB 回读异常不再显示成功、统一失败回退、HID 前置健康检查、WebSocket 阻塞读、请求-应答独立队列、WiFi 门控、清短语、开关模式保留、扫描单链、PyInstaller 入口 |
| 2 | 2 高 3 中 | 布局结构化识别、默认长度与确认窗口显示总长度、回退异常边界与专用状态、互斥锁覆盖刷写、首片丢失恢复 |
| 3 | 1 高 | 向量识别收紧（SP 实际范围、Entry 必须在映射内容内、排除 ELRS 入口） |
| 4 | 无中高风险项 | 通过，允许打包 |

离线回归覆盖：协议自检、固件布局与护栏、WebSocket 模拟服务端（握手/快速应答/空闲存活/迟到 ACK/保存配置/完整 OTA/首片丢失恢复/关闭唤醒）、UI 冒烟（构建、语言切换、门控、默认长度规则）。
