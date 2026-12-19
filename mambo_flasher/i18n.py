# -*- coding: utf-8 -*-
"""中英文文案。默认中文。"""
from __future__ import annotations

LANGS = {"zh": "中文", "en": "English"}
_current = "zh"

S: dict[str, dict[str, str]] = {
    "app_title": {"zh": "Mambo 刷写工具", "en": "Mambo Flasher"},
    "subtitle": {"zh": "TBS Mambo 主控 / ELRS 固件刷写 · ST-Link · USB HID · WiFi",
                 "en": "TBS Mambo main / ELRS flashing · ST-Link · USB HID · WiFi"},
    "language": {"zh": "语言", "en": "Language"},
    "about": {"zh": "关于 / 免责", "en": "About / Disclaimer"},
    "devices": {"zh": "设备识别", "en": "Devices"},
    "rescan": {"zh": "重新扫描", "en": "Rescan"},
    "scanning": {"zh": "扫描中…", "en": "Scanning…"},
    "usb_hid": {"zh": "USB HID", "en": "USB HID"},
    "stlink": {"zh": "ST-Link", "en": "ST-Link"},
    "wifi": {"zh": "WiFi", "en": "WiFi"},
    "not_detected": {"zh": "未检测到", "en": "not detected"},
    "detected": {"zh": "已连接", "en": "detected"},
    "st_probe_only": {"zh": "探针已连", "en": "probe ready"},
    "st_probe_hint": {
        "zh": "未连到目标芯片（使用 ST-Link 前必须先插 USB 并选择 Agent HID 模式，再接三线 SWD；若刚复位自动关机，请重新开机选 Agent HID 后点「重新扫描」）",
        "en": "target MCU not responding (connect USB & select Agent HID mode FIRST before ST-Link, check 3-wire SWD, then click Rescan; if reset shut off radio, power on again)"},
    "st_wrp_locked": {"zh": "⚠ 写保护 WRP={wrp}", "en": "⚠ WRP locked {wrp}"},
    "st_wrp_unlocking": {
        "zh": "检测到 STM32F407 Flash 写保护（WRP=0x{wrp:03X}），正在自动解锁为原厂默认 0x00000FFF…",
        "en": "STM32F407 flash write protection detected (WRP=0x{wrp:03X}); unlocking to factory 0x00000FFF…"},
    "st_stage_check": {"zh": "ST-Link：检查目标芯片与写保护状态…", "en": "ST-Link: checking target & WRP…"},
    "st_stage_prog": {"zh": "ST-Link：正在擦除并写入 Flash…", "en": "ST-Link: erasing & programming flash…"},
    "st_stage_verify": {"zh": "ST-Link：正在回读校验 Flash…", "en": "ST-Link: verifying flash readback…"},
    "st_stage_reset": {"zh": "ST-Link：正在复位 MCU…", "en": "ST-Link: resetting MCU…"},
    "st_stage_halt": {"zh": "ST-Link：校验完成，保持芯片暂停（等待拔线断电冷重启）…",
                      "en": "ST-Link: verified, holding MCU halted for cold power-cycle…"},
    "preserve_s9": {"zh": "保留现有 ELRS 配置（不覆盖 S9）", "en": "Preserve existing ELRS config (skip S9)"},
    "reset_after": {
        "zh": "写后自动软复位 MCU（不建议：带电热复位可能触发 Bad radio data 丢设置）",
        "en": "Auto soft-reset MCU after write (not recommended: hot reset may trigger Bad radio data)"},
    "st_backup_file": {
        "zh": "1 MiB 整片备份文件（用于下方「整片恢复」；执行「全片备份」后会自动填入）",
        "en": "1 MiB full-chip backup file (for Restore full chip below; auto-filled after Full backup)"},
    "browse_backup": {"zh": "选择备份…", "en": "Select backup…"},
    "pick_restore_title": {"zh": "选择 1 MiB 整片备份文件", "en": "Select 1 MiB full-chip backup file"},
    "st_restore_warn": {
        "zh": "⚠ 整片恢复将用该 1 MiB 备份完整覆盖片内全部 12 个扇区（S0–S11），当前片内设置与 ELRS 配置将被备份内容覆盖。",
        "en": "⚠ Full-chip restore overwrites all 12 flash sectors (S0–S11) with this 1 MiB backup, replacing current on-chip settings and ELRS config."},
    "st_data_loss_warn": {
        "zh": "⚠ 注意：ST-Link 刷写会擦写目标扇区，可能导致设置/配置等数据丢失；刷写前务必先做全片备份，并建议同时备份遥控器虚拟 U 盘中的 RADIO/ 与 MODELS/。",
        "en": "⚠ Warning: ST-Link flashing erases target sectors and may cause settings/config loss. Make a full backup first and also back up RADIO/ and MODELS/ from the radio USB drive."},
    "usb_backup_linked": {
        "zh": "已关联 ST-Link 页整片备份：{name}（用于下方可选的回读比对与失败自动回退）",
        "en": "Linked ST-Link full backup: {name} (used by optional readback check & auto-rollback below)"},
    "usb_backup_unlinked": {
        "zh": "未关联 1 MiB 整片备份（USB 通道不能整片刷写；如需失败自动回退或整片比对，请先在「ST-Link 刷写」页做全片备份或选择备份文件）",
        "en": "No 1 MiB full backup linked (USB cannot flash full chip; create or select a 1 MiB backup on the ST-Link tab for auto-rollback / full comparison)"},
    "s9_preserved_log": {
        "zh": "检测到片内 S9 已有 ELRS 配置（MCFG），已保留 S9 仅刷写 S3–S8（0x0800C000，{size} B）",
        "en": "Existing ELRS config (MCFG) detected in S9; preserving S9 and writing S3–S8 only (0x0800C000, {size} B)"},
    "s9_empty_write_log": {
        "zh": "片内 S9 无现有 ELRS 配置，将完整写入 S3–S9（0x0800C000，{size} B）",
        "en": "No existing ELRS config in S9; writing full S3–S9 (0x0800C000, {size} B)"},
    "st_flash_done": {
        "zh": "ST-Link 刷写完成并已复位。若遥控器因软开关复位自动关机，请重新插 USB 选 Agent HID 或按开机键启动。",
        "en": "ST-Link flashing finished and MCU reset. If soft-power shut off the radio, reconnect USB in Agent HID or press power to boot."},
    "st_flash_done_cold": {
        "zh": "ST-Link 刷写与校验已完成（芯片保持暂停，未执行热复位）。\n请先拔掉 USB 线并断开/关机彻底断电，再重新开机，可避免板载 SD 卡未冷重启触发 Bad radio data 丢失设置！",
        "en": "ST-Link flashing & verification finished (MCU held halted without hot reset).\nUnplug USB and fully power-cycle the radio before booting so the on-board SD card cold-boots cleanly and avoids Bad radio data!"},
    "reachable": {"zh": "热点可达", "en": "reachable"},
    "unavailable": {"zh": "不可用", "en": "unavailable"},
    "backup_banner": {
        "zh": "刷写前请先用 ST-Link 做全片备份（1 MiB）并妥善保存（同时建议备份遥控器虚拟盘 RADIO/ 与 MODELS/）；使用 ST-Link 前请先插 USB 并选择 Agent HID 模式再连接三线 SWD。",
        "en": "Make a full-chip backup (1 MiB) with ST-Link before flashing (also back up RADIO/ & MODELS/ on the USB drive). Before using ST-Link, connect USB and select Agent HID mode first, then connect 3-wire SWD."},
    "standard_banner": {
        "zh": "标准刷写：仅 TBS Mambo（STM32F407 / FreedomTX 1.3.0 / ELRS 3.5.6）。其他设备或固件版本均为实验性，未做过实验，风险自负。",
        "en": "Standard path: TBS Mambo only (STM32F407 / FreedomTX 1.3.0 / ELRS 3.5.6). Any other device or firmware version is experimental and untested — at your own risk."},
    "tab_st": {"zh": "ST-Link 刷写", "en": "ST-Link"},
    "tab_usb": {"zh": "USB HID 刷写", "en": "USB HID"},
    "tab_wifi": {"zh": "WiFi 配置与刷写", "en": "WiFi config & flash"},
    "firmware": {"zh": "本地固件", "en": "Local firmware"},
    "builtin_firmware": {"zh": "内置固件（firmware\\）", "en": "Bundled firmware (firmware\\)"},
    "refresh_fw_list": {"zh": "刷新列表", "en": "Refresh"},
    "no_builtin_firmware": {
        "zh": "（firmware 文件夹暂无 .bin，可手动选择或放入新固件后刷新）",
        "en": "(No .bin in firmware\\ — browse manually or add .bin files and refresh)"},
    "custom_firmware_selected": {"zh": "（当前为手动选择的外部固件）", "en": "(External firmware selected)"},
    "fw_folder_hint": {
        "zh": "提示：将新固件 .bin 放入同级 firmware\\ 文件夹并点「刷新列表」即可更新；点「选择固件…」默认直接打开该文件夹。",
        "en": "Tip: Drop new .bin files into firmware\\ next to the app and click Refresh; Browse opens firmware\\ directly."},
    "browse": {"zh": "选择固件…", "en": "Browse…"},
    "no_firmware": {"zh": "未选择固件（支持 .bin）", "en": "No firmware selected (.bin)"},
    "fw_kind_elrs": {"zh": "ELRS 固件", "en": "ELRS image"},
    "fw_kind_full": {"zh": "整片镜像", "en": "Full-chip image"},
    "fw_kind_main": {"zh": "主控分区包", "en": "Main-region package"},
    "fw_kind_unknown": {"zh": "未知格式（慎用）", "en": "Unknown format (caution)"},
    "flash": {"zh": "开始刷写", "en": "Flash"},
    "flash_wifi": {"zh": "开始 WiFi 刷写", "en": "Flash over WiFi"},
    "backup_full": {"zh": "全片备份", "en": "Full backup"},
    "restore_full": {"zh": "整片恢复", "en": "Restore full chip"},
    "verify_after": {"zh": "写后回读校验", "en": "Verify after write"},
    "reset_mcu": {"zh": "复位 MCU", "en": "Reset MCU"},
    "address": {"zh": "目标地址", "en": "Target address"},
    "length": {"zh": "长度", "en": "Length"},
    "start": {"zh": "起始偏移", "en": "Start offset"},
    "optional_backup": {
        "zh": "整片备份文件（可选 · 只接受 1 MiB 整片镜像 · 不需要就留空）",
        "en": "Full-chip backup file (optional · 1 MiB image only · leave empty if not needed)"},
    "usb_backup_bad": {
        "zh": "这一栏是「整片备份文件」，只接受 1 MiB（1048576 字节）的整片备份镜像。\n"
              "你填的很可能是固件文件——固件请在窗口顶部「本地固件」里选择，这一栏留空即可。",
        "en": "This box is for a full-chip backup image (1 MiB = 1048576 bytes only).\n"
              "You probably entered a firmware file — pick firmware in the “Local firmware” box at the top and leave this box empty."},
    "usb_backup_unreadable": {
        "zh": "读不到这个备份文件，请确认路径和权限：",
        "en": "Cannot read this backup file — check the path and permissions:"},
    "auto_rollback": {"zh": "失败时自动回退到该备份", "en": "Auto rollback to this backup on failure"},
    "usb_verify": {"zh": "写后用 ST-Link 整片回读校验（强烈建议）",
                   "en": "Verify whole chip with ST-Link after write (strongly recommended)"},
    "flash_unverified": {
        "zh": "数据已发送，但未做回读校验：请用 ST-Link 复核后再认为刷写成功。",
        "en": "Data sent but NOT verified: confirm with ST-Link before treating the flash as successful."},
    "usb_need_main": {
        "zh": "USB 通道只接受主控分区包（含前导的 768 KiB 整包，或 48 字节对齐的纯主控 payload）。ELRS、整片镜像与未知格式请改用 ST-Link。",
        "en": "USB accepts only main-region packages (768 KiB prefixed package or 48-byte-aligned raw main payload). Use ST-Link for ELRS, full-chip or unknown images."},
    "layout_prefixed": {"zh": "含 S0–S2 前导整包", "en": "prefixed package (with S0–S2)"},
    "layout_payload": {"zh": "纯主控 payload", "en": "raw main payload"},
    "total_len": {"zh": "提取后的主控内容总长度", "en": "Total extracted main-region size"},
    "usb_len_note": {
        "zh": "默认写入长度 = min(主控内容总长度, 0xA3FE0)。0xA3FE0 已在真机验证；写满整个主控分区（0xB4000）曾被原厂 bootloader 拒绝。",
        "en": "Default length = min(total main-region size, 0xA3FE0). 0xA3FE0 is hardware-verified; the full partition length (0xB4000) was rejected by the stock bootloader."},
    "rollback_failed_status": {
        "zh": "自动回退失败：设备可能仍处于擦除状态，请立即用 ST-Link 手动整片恢复备份！",
        "en": "Auto rollback failed: the device may still be erased — restore the full backup with ST-Link immediately!"},
    "usb_note": {
        "zh": "USB HID 走原厂 bootloader，仅写主控分区 S3–S9（含 S9 ELRS 配置区，会被覆盖）。默认长度 0xA3FE0。",
        "en": "USB HID uses the stock bootloader and writes main region S3–S9 only (including the S9 ELRS config area, which gets overwritten). Default length 0xA3FE0."},
    "st_note": {
        "zh": "【重要注意事项】① 使用 ST-Link 前必须先将遥控器连接 USB 并选择「Agent HID」模式（保持稳定供电），再连接三线 ST-Link（GND/SWDIO/SWCLK）才有效；② ST-Link 写完后默认保持暂停不自动热复位，请务必拔掉 USB 并彻底断电再重新开机（防止板载 SD 卡未冷重启触发 Bad radio data 重置设置）；③ 刷写前务必全片备份，并备份虚拟 U 盘中的 RADIO/ 与 MODELS/。",
        "en": "[IMPORTANT] 1) Connect USB and select Agent HID mode FIRST before connecting 3-wire ST-Link (GND/SWDIO/SWCLK). 2) By default ST-Link holds MCU halted after verify without hot reset — unplug USB and fully power-cycle before booting so the SD card cold-boots cleanly and avoids Bad radio data. 3) Always back up full 1 MiB flash plus RADIO/ and MODELS/ on the USB drive first."},
    "progress": {"zh": "进度", "en": "Progress"},
    "log": {"zh": "日志", "en": "Log"},
    "clear_log": {"zh": "清空日志", "en": "Clear log"},
    "verbose_frames": {"zh": "显示原始帧", "en": "Show raw frames"},
    "ready": {"zh": "就绪", "en": "Ready"},
    "working": {"zh": "执行中…", "en": "Working…"},
    "done": {"zh": "完成", "en": "Done"},
    "failed": {"zh": "失败", "en": "Failed"},
    "cancelled": {"zh": "已取消", "en": "Cancelled"},
    "confirm_title": {"zh": "刷写确认", "en": "Confirm flashing"},
    "confirm_agree": {"zh": "我已阅读并同意上述风险说明与免责声明",
                      "en": "I have read and accept the risks and the disclaimer above"},
    "confirm_need_agree": {"zh": "请先勾选同意", "en": "Tick the box first"},
    "confirm_steps": {"zh": "① 先勾选下面的同意框 → ② 再点确认刷写",
                      "en": "1. Tick the box below → 2. Click Confirm flash"},
    "confirm_need_agree_hint": {
        "zh": "⚠ 请先勾选上面的同意框，再点确认刷写。",
        "en": "⚠ Tick the agreement box above first, then click Confirm flash."},
    "confirm": {"zh": "确认刷写", "en": "Confirm flash"},
    "ok": {"zh": "知道了", "en": "OK"},
    "cancel": {"zh": "取消", "en": "Cancel"},
    "confirm_risk": {
        "zh": "刷写可能因断电、断连、固件不匹配等原因失败，最坏情况会导致设备无法启动（变砖）、配置或模型数据丢失。请确认已做全片备份并知晓恢复方法。",
        "en": "Flashing may fail due to power loss, disconnection or an incompatible image; in the worst case the device may not boot (bricked) and settings/models may be lost. Make sure you have a full backup and know how to restore it."},
    "no_backup_warn": {
        "zh": "⚠ 本次会话还没有做过全片备份！强烈建议先取消并备份。",
        "en": "⚠ No full-chip backup has been made in this session! Cancelling and backing up first is strongly recommended."},
    "disclaimer_title": {"zh": "免责声明", "en": "Disclaimer"},
    "disclaimer_text": {
        "zh": (
            "本工具为第三方爱好者制作的刷写工具，与 TBS、ExpressLRS、FreedomTX 官方无关。\n\n"
            "1. 仅 TBS Mambo（STM32F407 / FreedomTX 1.3.0 / ELRS 3.5.6）经过实际验证，属于标准刷写路径；"
            "其他任何设备、其他固件版本均为实验性，未做过实验。\n"
            "2. 刷写固件存在固有风险，可能导致设备变砖、功能异常、配置或模型数据丢失、保修失效。\n"
            "3. 刷写前请务必使用 ST-Link 做全片备份（1 MiB），并确认自己知道如何恢复。\n"
            "4. 使用本工具即表示你理解并自愿承担全部风险与后果；作者与提供者不对任何直接或间接损失"
            "（包括但不限于设备损坏、数据丢失、人身或财产损失）承担任何责任。\n"
            "5. 请遵守当地无线电法规与厂商条款。\n"),
        "en": (
            "This is a third-party hobbyist flashing tool, not affiliated with TBS, ExpressLRS or FreedomTX.\n\n"
            "1. Only the TBS Mambo (STM32F407 / FreedomTX 1.3.0 / ELRS 3.5.6) has been actually verified "
            "(standard path). Every other device or firmware version is experimental and untested.\n"
            "2. Flashing firmware is inherently risky: it may brick the device, break functionality, "
            "erase settings or models, and void warranty.\n"
            "3. Always make a full-chip backup (1 MiB) with ST-Link first and make sure you know how to restore it.\n"
            "4. By using this tool you accept all risks and consequences. The authors and distributors accept "
            "no liability for any direct or indirect damage, including but not limited to device damage, "
            "data loss, injury or property damage.\n"
            "5. Comply with local radio regulations and vendor terms.\n")},
    "agree_continue": {"zh": "同意并继续", "en": "Agree and continue"},
    "quit": {"zh": "退出", "en": "Quit"},
    "about_text": {
        "zh": "Mambo 刷写工具\n\n三种刷写通道：ST-Link（整片/单扇区）、USB HID（原厂 bootloader 主控分区）、WiFi（ELRS 参数与无线刷写）。\n\n标准刷写仅适用于 TBS Mambo（STM32F407 / FreedomTX 1.3.0 / ELRS 3.5.6）；其他设备或固件版本均为实验性，未做过实验。\n\n刷写有风险：请先全片备份。使用本工具产生的一切后果由使用者自行承担，作者与提供者不承担任何责任。",
        "en": "Mambo Flasher\n\nThree channels: ST-Link (full chip / single sector), USB HID (stock bootloader main region), WiFi (ELRS configuration and wireless flashing).\n\nStandard path: TBS Mambo only (STM32F407 / FreedomTX 1.3.0 / ELRS 3.5.6). Anything else is experimental and untested.\n\nFlashing is risky: back up the whole chip first. All consequences of using this tool are yours; the authors and distributors accept no liability."},
    # WiFi 页
    "ws_url": {"zh": "WebSocket 地址", "en": "WebSocket URL"},
    "channel": {"zh": "CRSF 通道", "en": "CRSF channel"},
    "ch_auto": {"zh": "自动探测 (0x7C→0x32)", "en": "Auto (0x7C→0x32)"},
    "ch_msp": {"zh": "仅 MSP (0x7C/0x7B)", "en": "MSP only (0x7C/0x7B)"},
    "ch_cmd": {"zh": "仅 CMD (0x32/0x32)", "en": "CMD only (0x32/0x32)"},
    "connect": {"zh": "连接并握手", "en": "Connect & handshake"},
    "disconnect": {"zh": "断开", "en": "Disconnect"},
    "reread": {"zh": "重新读取状态", "en": "Re-read status"},
    "dev_info": {"zh": "设备信息", "en": "Device info"},
    "wifi_not_connected": {"zh": "未连接。请先在遥控器 ELRS 菜单点击「WiFi Update」，电脑连接 Mambo WiFi 热点后再连接。",
                           "en": "Not connected. Start “WiFi Update” in the radio's ELRS menu and join the Mambo WiFi AP first."},
    "cfg_group": {"zh": "ELRS 参数（写入 Sector 9）", "en": "ELRS parameters (written to Sector 9)"},
    "cfg_rate": {"zh": "回传包率 (Packet Rate)", "en": "Packet rate"},
    "cfg_tlm": {"zh": "遥测比例 (Telem Ratio)", "en": "Telem ratio"},
    "cfg_sw": {"zh": "开关模式 (Switch Mode)", "en": "Switch mode"},
    "cfg_pwr": {"zh": "最大功率 (TX Power)", "en": "TX power"},
    "cfg_dyn": {"zh": "动态功率 (Dynamic Power)", "en": "Dynamic power"},
    "cfg_ant": {"zh": "发射天线 (TX Antenna)", "en": "TX antenna"},
    "cfg_mm": {"zh": "模型匹配 (Model Match)", "en": "Model match"},
    "cfg_phrase": {"zh": "对频短语（留空保持原 UID）", "en": "Binding phrase (empty = keep UID)"},
    "save_cfg": {"zh": "保存配置到遥控器", "en": "Save config to radio"},
    "clear_phrase": {"zh": "清空短语恢复硬件 UID", "en": "Clear phrase (HW UID)"},
    "reboot_elrs": {"zh": "重启回 ELRS", "en": "Reboot to ELRS"},
    "reboot_tbs": {"zh": "重启切回原厂 TBS", "en": "Reboot to stock TBS"},
    "on": {"zh": "开", "en": "On"},
    "off": {"zh": "关", "en": "Off"},
    "internal": {"zh": "内置天线", "en": "Internal"},
    "external": {"zh": "外置天线", "en": "External"},
    "dyn_off": {"zh": "Off（固定功率）", "en": "Off (fixed power)"},
    "dyn_on": {"zh": "Dyn（自动升降）", "en": "Dyn (automatic)"},
    # 消息
    "need_firmware": {"zh": "请先选择本地固件文件。", "en": "Select a local firmware file first."},
    "need_stlink": {"zh": "未检测到 ST-Link，或 ST-LINK_CLI 不可用。", "en": "No ST-Link detected or ST-LINK_CLI unavailable."},
    "need_hid": {"zh": "未检测到 TBS HID 设备，请连接遥控器 USB。", "en": "No TBS HID device found — connect the radio over USB."},
    "need_wifi": {"zh": "请先连接并握手 WiFi 通道。", "en": "Connect and handshake the WiFi channel first."},
    "bad_elrs_fw": {"zh": "固件头校验失败：不是 Mambo ELRS（S8/S11）固件，已拒绝刷写。",
                    "en": "Firmware header check failed: not a Mambo ELRS (S8/S11) image — flashing refused."},
    "need_full_image": {"zh": "整片恢复需要 1 MiB（1048576 字节）的整片镜像。",
                        "en": "Full-chip restore requires a 1 MiB (1048576-byte) full-chip image."},
    "backup_done": {"zh": "全片备份完成", "en": "Full backup completed"},
    "backup_failed": {"zh": "备份失败", "en": "Backup failed"},
    "flash_done": {"zh": "刷写完成，请断电重启或重新插拔 USB 后验证设备。",
                   "en": "Flashing finished. Power-cycle or re-plug USB and verify the device."},
    "flash_failed": {"zh": "刷写失败", "en": "Flashing failed"},
    "rollback_done": {"zh": "已回退到备份镜像", "en": "Rolled back to the backup image"},
    "erased_warn": {
        "zh": "⚠ 设备已被擦除且未执行回退：请立即用 ST-Link 整片恢复备份，否则设备可能无法启动。",
        "en": "⚠ The device was erased and no rollback was performed. Restore a full backup with ST-Link immediately or it may not boot."},
    "rollback_failed": {"zh": "回退失败，请用 ST-Link 手动恢复备份", "en": "Rollback failed — restore the backup manually with ST-Link"},
    "verify_ok": {"zh": "回读校验一致", "en": "Readback verification passed"},
    "verify_diff": {"zh": "回读校验不一致", "en": "Readback verification mismatch"},
    "skip_verify": {"zh": "未执行回读校验", "en": "Readback verification skipped"},
    "save_ok": {"zh": "配置已保存", "en": "Configuration saved"},
    "confirm_reboot_tbs": {"zh": "确认切回原厂 TBS Tracer 模式？", "en": "Switch back to stock TBS Tracer mode?"},
    "confirm_clear_phrase": {"zh": "确认清空自定义对频短语，恢复为硬件 UID？",
                             "en": "Clear the custom binding phrase and restore the hardware UID?"},
    "confirm_reboot_elrs": {"zh": "确认重启回 ELRS 模式？", "en": "Reboot back into ELRS mode?"},
    "error": {"zh": "错误", "en": "Error"},
    "warning": {"zh": "警告", "en": "Warning"},
    "save_backup_title": {"zh": "选择全片备份保存位置", "en": "Choose where to save the full backup"},
    "no_writable_dir": {
        "zh": "找不到可写目录（程序所在目录、%LOCALAPPDATA%、系统临时目录均不可写），请检查磁盘权限后重试。",
        "en": "No writable directory found (program folder, %LOCALAPPDATA% and the system temp folder are all read-only). Check permissions and retry."},
    "wifi_flash_note": {
        "zh": "WiFi 刷写只擦写 ELRS 所在扇区（S8 或 S11，由固件入口地址决定），不触碰原厂 Bootloader / FreedomTX / Tracer。",
        "en": "WiFi flashing erases only the ELRS sector (S8 or S11, decided by the image entry address); stock bootloader, FreedomTX and Tracer are untouched."},
    "recovery_note": {"zh": "设备处于 OTA 恢复模式，可直接重新刷写 ELRS 固件。",
                      "en": "Device is in OTA recovery mode — you can flash the ELRS image directly."},
}


def set_lang(lang: str) -> None:
    global _current
    if lang in LANGS:
        _current = lang


def get_lang() -> str:
    return _current


def tr(key: str, **kw) -> str:
    item = S.get(key)
    if item is None:
        return key
    text = item.get(_current) or item.get("zh") or key
    return text.format(**kw) if kw else text
