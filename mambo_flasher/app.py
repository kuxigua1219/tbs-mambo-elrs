# -*- coding: utf-8 -*-
"""Mambo Flasher —— CustomTkinter 主界面（黑白圆角、可自由缩放、整页滚轮滚动）。

刷写 / 扫描 / 线程 / 护栏逻辑与审查通过的版本完全一致，本文件只更换控件层。
"""
from __future__ import annotations

import datetime
import os
import queue
import socket
import sys
import threading
import time
import traceback
from pathlib import Path

import tkinter as tk
from tkinter import filedialog

import customtkinter as ctk

from . import crsf, firmware, stlink, usb_flash, wifi_ota
from .i18n import LANGS, set_lang, tr

ctk.set_appearance_mode("Light")


def _app_dir() -> Path:
    """程序所在目录：打包后为 exe 同级目录（onedir/onefile），源码运行为包目录。"""
    if getattr(sys, "frozen", False):
        return Path(sys.executable).resolve().parent
    return Path(__file__).resolve().parent


def _ensure_writable_dir(preferred: Path, name: str) -> Path:
    """按可写优先取目录：exe/包同级 → %LOCALAPPDATA%\\MamboFlasher → 系统临时目录。

    exe 装在 Program Files、只读盘或受 ACL 限制的位置时，同级目录不可写，必须回退。
    全部失败抛 RuntimeError，由调用方明确报错。
    """
    import tempfile
    candidates: list[Path] = [preferred]
    local = os.environ.get("LOCALAPPDATA")
    if local:
        candidates.append(Path(local) / "MamboFlasher" / name)
    candidates.append(Path(tempfile.gettempdir()) / "MamboFlasher" / name)
    last: Exception | None = None
    for cand in candidates:
        try:
            cand.mkdir(parents=True, exist_ok=True)
            probe = cand / ".write_test"
            probe.write_text("ok", encoding="utf-8")
            probe.unlink()
            return cand
        except OSError as exc:  # noqa: PERF203
            last = exc
    raise RuntimeError("no_writable_dir: %s" % last)


_ENV_LOG = os.environ.get("MAMBO_LOG_DIR", "").strip()
if _ENV_LOG and not getattr(sys, "frozen", False):
    LOG_DIR = Path(_ENV_LOG)
else:
    LOG_DIR = _app_dir() / "logs"

DEFAULT_BACKUP_DIR = _app_dir() / "backups"
DEFAULT_FIRMWARE_DIR = _app_dir() / "firmware"

# ---------------------------------------------------------------- 配色（纯黑白灰）
BG = "#F4F4F4"
CARD = "#FFFFFF"
BORDER = "#E3E3E3"
TEXT = "#111111"
MUTED = "#6F6F6F"
BLACK = "#000000"
HOVER = "#2E2E2E"
INPUT_BG = "#FAFAFA"
SEG_BG = "#ECECEC"
LINE = "#BDBDBD"
BADGE_ON_BG = "#000000"
BADGE_ON_FG = "#FFFFFF"
BADGE_OFF_BG = "#EDEDED"
BADGE_OFF_FG = "#7A7A7A"


class RollbackFailed(RuntimeError):
    """自动回退本身失败：设备可能仍处于擦除/半写入状态。"""


class App(ctk.CTk):
    def __init__(self) -> None:
        super().__init__()
        self.fonts = {
            "title": ctk.CTkFont("Segoe UI", 20, "bold"),
            "h": ctk.CTkFont("Segoe UI", 15, "bold"),
            "b": ctk.CTkFont("Segoe UI", 13, "bold"),
            "n": ctk.CTkFont("Segoe UI", 13),
            "s": ctk.CTkFont("Segoe UI", 12),
            "warn": ctk.CTkFont("Segoe UI", 13, "bold"),
            "mono": ctk.CTkFont("Consolas", 12),
        }
        self.lang = "zh"
        set_lang(self.lang)
        self.fw: firmware.Firmware | None = None
        self.st: stlink.STLink | None = None
        self.backup_done = False
        self.backup_path: Path | None = None
        self.busy = False
        self.uiq: queue.Queue = queue.Queue()
        self.wifi: wifi_ota.WifiOta | None = None
        self.wifi_cfg: dict = {}
        self.verbose = tk.BooleanVar(value=False)
        self._verbose_flag = False
        self.verbose.trace_add("write", lambda *a: setattr(self, "_verbose_flag", bool(self.verbose.get())))
        self.verify_after = tk.BooleanVar(value=True)
        self.preserve_s9 = tk.BooleanVar(value=True)
        self.reset_after = tk.BooleanVar(value=False)
        self.usb_verify = tk.BooleanVar(value=True)
        self.auto_rollback = tk.BooleanVar(value=False)
        self.st_lock = threading.RLock()
        self.fw_path = tk.StringVar(value="")
        self._builtin_fw_map: dict[str, Path] = {}
        self.usb_start = tk.StringVar(value="0xC000")
        self.usb_length = tk.StringVar(value="0xA3FE0")
        self.st_backup = tk.StringVar(value="")
        self.st_backup.trace_add("write", lambda *a: self._refresh_usb_backup_status())
        self.st_addr = tk.StringVar(value="0x08000000")
        self.ws_url = tk.StringVar(value="ws://192.168.4.1/ws")
        self.status_text = tk.StringVar(value=tr("ready"))
        self.dev_text = tk.StringVar(value=tr("not_detected"))
        self.cfg_phrase = tk.StringVar(value="")
        self.cfg_boxes: dict[str, tuple[ctk.CTkComboBox, list[tuple[int, str]]]] = {}
        self.sw_box: ctk.CTkComboBox | None = None
        self._log_fp = None
        self.log_dir: Path | None = None
        self._scan_after_id = None
        self._scan_running = False
        self._last_st_probe_sns: tuple[str, ...] = ()
        self._cached_st_mcu: dict[str, str] = {}
        self._cached_st_error: str = ""
        self._st_swd_probed_once = False
        self.usb_total_len = 0
        try:
            self.log_dir = _ensure_writable_dir(LOG_DIR, "logs")
            self._log_fp = (self.log_dir / "app.log").open("a", encoding="utf-8")
        except (OSError, RuntimeError):
            self.log_dir = None
            self._log_fp = None
        self.configure(fg_color=BG)
        self._build()
        self._refresh_builtin_firmwares(auto_select=True)
        self.protocol("WM_DELETE_WINDOW", self._on_close)
        self.after(150, self._pump)
        self.after(400, lambda: self._scan_devices(force_swd=True))
        self.after(120, self._fit_to_screen)
        self.log("app started: %s" % tr("app_title"))
        self.after(200, self._show_disclaimer)

    def report_callback_exception(self, exc, val, tb) -> None:
        """Tk 回调异常统一写入日志（windowed 模式下 sys.stderr 为 None，tkinter 默认处理会弹 Tcl bgerror）。"""
        try:
            self.log("Tk callback error:\n" + "".join(traceback.format_exception(exc, val, tb)))
        except Exception:  # noqa: BLE001
            pass

    # ------------------------------------------------------------------ 窗口
    def _fit_to_screen(self) -> None:
        """窗口默认 1120x800（逻辑像素，CustomTkinter 按系统缩放放大）。

        超出屏幕 92% 时等比缩小并居中；最小尺寸也按屏幕裁剪，保证四边都能自由拖拽缩放，
        窗口变小后靠整页滚轮滚动查看内容。
        """
        sw = max(800, self.winfo_screenwidth())    # CustomTkinter 已做 DPI 感知：返回逻辑像素
        sh = max(600, self.winfo_screenheight())
        avail_w = max(480, int(sw * 0.92))          # 逻辑可用尺寸
        avail_h = max(400, int(sh * 0.92))
        # 注意：CTkTk.wm_minsize() 返回的是已乘缩放的物理值，不能再当逻辑值使用
        min_w, min_h = min(760, avail_w), min(560, avail_h)
        self.minsize(min_w, min_h)
        w = max(min_w, min(1120, avail_w))
        h = max(min_h, min(800, avail_h))
        x = max(0, (sw - w) // 2)
        y = max(0, (sh - h) // 2)
        self.geometry("%dx%d+%d+%d" % (w, h, x, y))

    # ------------------------------------------------------------------ 组件工厂
    def _fix_tab_text(self, _name=None) -> None:
        """选中页签是黑底，必须把它的文字改成白色（CTk 分段按钮选中/未选中共用同一 text_color）。"""
        try:
            current = self.tabs.get()
            for name, btn in self.tabs._segmented_button._buttons_dict.items():
                btn.configure(text_color="#FFFFFF" if name == current else TEXT)
        except Exception:  # noqa: BLE001
            # 私有属性不可用时退回公开方案：选中态用白底黑字
            try:
                self.tabs.configure(segmented_button_selected_color="#FFFFFF",
                                    segmented_button_unselected_color="#E4E4E4")
            except Exception:  # noqa: BLE001
                pass

    def _card(self, parent, title_key: str | None = None) -> ctk.CTkFrame:
        frame = ctk.CTkFrame(parent, fg_color=CARD, corner_radius=18,
                             border_width=1, border_color=BORDER)
        if title_key:
            ctk.CTkLabel(frame, text=tr(title_key), font=self.fonts["h"],
                         text_color=TEXT, anchor="w").pack(anchor="w", padx=18, pady=(16, 8))
        return frame

    def _primary(self, parent, text: str, command) -> ctk.CTkButton:
        return ctk.CTkButton(parent, text=text, command=command, corner_radius=14,
                             fg_color=BLACK, text_color="#FFFFFF", hover_color=HOVER,
                             font=self.fonts["b"], height=36)

    def _secondary(self, parent, text: str, command, strong: bool = False) -> ctk.CTkButton:
        return ctk.CTkButton(parent, text=text, command=command, corner_radius=14,
                             fg_color="#FFFFFF", text_color=TEXT, hover_color=SEG_BG,
                             border_width=2 if strong else 1,
                             border_color=BLACK if strong else LINE,
                             font=self.fonts["b"], height=36)

    def _fix_selection_colors(self, widget) -> None:
        """把输入框/文本框的选中高亮从系统蓝改成灰阶（CTk 不接受这两个公开参数，改内部控件）。"""
        for attr in ("_entry", "_textbox"):
            inner = getattr(widget, attr, None)
            if inner is not None:
                try:
                    inner.configure(selectbackground="#CFCFCF", selectforeground=TEXT)
                except Exception:  # noqa: BLE001
                    pass
        return widget

    def _entry(self, parent, var, width: int = 0, readonly: bool = False) -> ctk.CTkEntry:
        e = ctk.CTkEntry(parent, textvariable=var, corner_radius=12, height=36,
                         fg_color=INPUT_BG, border_color=BORDER, border_width=1,
                         text_color=TEXT, font=self.fonts["n"])
        if width:
            e.configure(width=width)
        if readonly:
            e.configure(state="readonly")
        return self._fix_selection_colors(e)

    def _combo(self, parent, values: list[str], command=None, width: int = 0) -> ctk.CTkComboBox:
        box = ctk.CTkComboBox(parent, values=values, command=command, corner_radius=12, height=36,
                              state="readonly",   # 禁止键入，避免显示值与实际取值不一致
                              fg_color=INPUT_BG, border_color=BORDER, border_width=1,
                              text_color=TEXT, button_color="#E4E4E4", button_hover_color="#D2D2D2",
                              dropdown_fg_color="#FFFFFF", dropdown_text_color=TEXT,
                              dropdown_hover_color=SEG_BG, font=self.fonts["n"],
                              dropdown_font=self.fonts["n"])
        if width:
            box.configure(width=width)
        if values:
            box.set(values[0])
        return self._fix_selection_colors(box)

    def _check(self, parent, text: str, var, command=None) -> ctk.CTkCheckBox:
        return ctk.CTkCheckBox(parent, text=text, variable=var, onvalue=True, offvalue=False,
                               corner_radius=6, checkbox_width=20, checkbox_height=20,
                               fg_color=BLACK, hover_color=HOVER, border_color=MUTED,
                               checkmark_color="#FFFFFF", text_color=TEXT, font=self.fonts["n"],
                               command=command)

    def _auto_wrap(self, parent, label: ctk.CTkLabel) -> ctk.CTkLabel:
        """让说明文字随卡片宽度换行，窗口变窄时不会被裁切。"""
        def _on_resize(event, _l=label):
            try:
                # event.width 是物理像素，wraplength 会被 CTk 再乘一次控件缩放 → 必须先除回去
                try:
                    scale = max(0.5, float(_l._get_widget_scaling()))
                except Exception:  # noqa: BLE001
                    scale = 1.0
                _l.configure(wraplength=max(240, int(event.width / scale) - 40))
            except Exception:  # noqa: BLE001
                pass
        parent.bind("<Configure>", _on_resize, add="+")
        return label

    def _muted(self, parent, text: str = "", textvariable=None, wrap: int = 980) -> ctk.CTkLabel:
        kw = {"textvariable": textvariable} if textvariable is not None else {"text": text}
        label = ctk.CTkLabel(parent, font=self.fonts["s"], text_color=MUTED, justify="left",
                             wraplength=wrap, anchor="w", **kw)
        return self._auto_wrap(parent, label)

    # ------------------------------------------------------------------ 主界面
    def _build(self) -> None:
        if hasattr(self, "root"):
            self.root.destroy()
        self.title(tr("app_title"))
        # 整页可滚：窗口缩小时用鼠标滚轮上下滑动
        self.root = ctk.CTkScrollableFrame(self, fg_color=BG, corner_radius=0,
                                           scrollbar_button_color="#C8C8C8",
                                           scrollbar_button_hover_color="#9A9A9A")
        self.root.pack(fill="both", expand=True, padx=6, pady=6)

        top = ctk.CTkFrame(self.root, fg_color="transparent")
        top.pack(fill="x", padx=10, pady=(10, 6))
        tb = ctk.CTkFrame(top, fg_color="transparent")
        tb.pack(side="left")
        ctk.CTkLabel(tb, text=tr("app_title"), font=self.fonts["title"],
                     text_color=TEXT, anchor="w").pack(anchor="w")
        ctk.CTkLabel(tb, text=tr("subtitle"), font=self.fonts["s"],
                     text_color=MUTED, anchor="w").pack(anchor="w")
        tright = ctk.CTkFrame(top, fg_color="transparent")
        tright.pack(side="right", anchor="n")
        ctk.CTkLabel(tright, text=tr("language"), font=self.fonts["s"],
                     text_color=MUTED).pack(side="left", padx=(0, 8))
        self.lang_box = self._combo(tright, [LANGS[k] for k in ("zh", "en")],
                                    command=self._on_lang, width=120)
        self.lang_box.set(LANGS[self.lang])
        self.lang_box.pack(side="left", padx=(0, 10))
        self._secondary(tright, tr("about"), self._show_about).pack(side="left")

        dev = self._card(self.root, "devices")
        dev.pack(fill="x", padx=10, pady=6)
        row = ctk.CTkFrame(dev, fg_color="transparent")
        row.pack(fill="x", padx=18, pady=(0, 6))
        self.badges = {}
        for key, label_key in (("usb", "usb_hid"), ("st", "stlink"), ("wifi", "wifi")):
            cell = ctk.CTkFrame(row, fg_color="transparent")
            cell.pack(side="left", padx=(0, 22))
            ctk.CTkLabel(cell, text=tr(label_key), font=self.fonts["s"],
                         text_color=MUTED, anchor="w").pack(anchor="w")
            badge = ctk.CTkLabel(cell, text=tr("not_detected"), corner_radius=12, width=120, height=30,
                                 fg_color=BADGE_OFF_BG, text_color=BADGE_OFF_FG,
                                 font=self.fonts["b"])
            badge.pack(anchor="w", pady=(4, 0))
            self.badges[key] = badge
        self._secondary(row, tr("rescan"), lambda: self._scan_devices(force_swd=True)).pack(side="right")
        self.dev_detail = self._muted(dev, textvariable=self.dev_text)
        self.dev_detail.pack(anchor="w", padx=18, pady=(0, 16))

        warn = self._card(self.root)
        warn.pack(fill="x", padx=10, pady=6)
        self._auto_wrap(warn, ctk.CTkLabel(
            warn, text="⚠ " + tr("backup_banner"), font=self.fonts["warn"],
            text_color=TEXT, justify="left", wraplength=980, anchor="w")).pack(
                anchor="w", padx=18, pady=(16, 4))
        self._muted(warn, tr("standard_banner")).pack(anchor="w", padx=18, pady=(0, 16))

        fwcard = self._card(self.root, "firmware")
        fwcard.pack(fill="x", padx=10, pady=6)
        brow = ctk.CTkFrame(fwcard, fg_color="transparent")
        brow.pack(fill="x", padx=18, pady=(0, 8))
        ctk.CTkLabel(brow, text=tr("builtin_firmware"), font=self.fonts["s"],
                     text_color=MUTED).pack(side="left", padx=(0, 10))
        self.fw_combo = self._combo(brow, [tr("no_builtin_firmware")],
                                    command=self._on_select_builtin_fw)
        self.fw_combo.pack(side="left", fill="x", expand=True, padx=(0, 10))
        self._secondary(brow, tr("refresh_fw_list"),
                        lambda: self._refresh_builtin_firmwares(auto_select=False)).pack(side="left")
        frow = ctk.CTkFrame(fwcard, fg_color="transparent")
        frow.pack(fill="x", padx=18)
        self.fw_entry = self._entry(frow, self.fw_path)
        self.fw_entry.pack(side="left", fill="x", expand=True, padx=(0, 10))
        self._secondary(frow, tr("browse"), self._pick_firmware).pack(side="left")
        self._muted(fwcard, tr("fw_folder_hint")).pack(anchor="w", padx=18, pady=(6, 0))
        self.fw_info = self._muted(fwcard, tr("no_firmware"))
        self.fw_info.pack(anchor="w", padx=18, pady=(8, 16))

        self.tabs = ctk.CTkTabview(self.root, corner_radius=16, fg_color=CARD, border_width=1,
                                   border_color=BORDER, segmented_button_fg_color=SEG_BG,
                                   segmented_button_selected_color=BLACK,
                                   segmented_button_selected_hover_color=HOVER,
                                   segmented_button_unselected_color=SEG_BG,
                                   segmented_button_unselected_hover_color="#DEDEDE",
                                   segmented_button_font=self.fonts["b"],
                                   text_color=TEXT, text_color_disabled=MUTED,
                                   command=self._fix_tab_text)
        self.tabs.pack(fill="x", padx=10, pady=6)
        self._build_st(self.tabs.add(tr("tab_st")))
        self._build_usb(self.tabs.add(tr("tab_usb")))
        self._build_wifi(self.tabs.add(tr("tab_wifi")))
        self._fix_tab_text()

        prog = self._card(self.root)
        prog.pack(fill="x", padx=10, pady=6)
        prow = ctk.CTkFrame(prog, fg_color="transparent")
        prow.pack(fill="x", padx=18, pady=(16, 4))
        ctk.CTkLabel(prow, text=tr("progress"), font=self.fonts["s"], text_color=MUTED).pack(
            side="left", padx=(0, 12))
        self.pbar = ctk.CTkProgressBar(prow, corner_radius=8, height=14, fg_color="#E6E6E6",
                                       progress_color=BLACK)
        self.pbar.set(0)
        self.pbar.pack(side="left", fill="x", expand=True)
        self.pct = ctk.CTkLabel(prow, text="0%", font=self.fonts["b"], text_color=TEXT, width=52)
        self.pct.pack(side="left", padx=(12, 0))
        ctk.CTkLabel(prog, textvariable=self.status_text, font=self.fonts["s"], text_color=MUTED,
                     anchor="w", wraplength=980, justify="left").pack(anchor="w", padx=18, pady=(0, 16))

        logcard = self._card(self.root, "log")
        logcard.pack(fill="x", padx=10, pady=(6, 12))
        lrow = ctk.CTkFrame(logcard, fg_color="transparent")
        lrow.pack(fill="x", padx=18)
        self._secondary(lrow, tr("clear_log"), lambda: self.logbox.delete("1.0", "end")).pack(side="left")
        self._check(lrow, tr("verbose_frames"), self.verbose).pack(side="left", padx=14)
        self.logbox = ctk.CTkTextbox(logcard, height=220, corner_radius=12, fg_color=INPUT_BG,
                                     text_color=TEXT, border_width=1, border_color=BORDER,
                                     font=self.fonts["mono"], wrap="word",
                                     scrollbar_button_color="#C8C8C8",
                                     scrollbar_button_hover_color="#9A9A9A")
        self._fix_selection_colors(self.logbox)
        self.logbox.pack(fill="x", padx=18, pady=(10, 16))

    # ------------------------------------------------------------------ 三个选项卡
    def _build_st(self, tab) -> None:
        self._muted(tab, tr("st_note")).pack(anchor="w", padx=18, pady=(16, 8))
        row = ctk.CTkFrame(tab, fg_color="transparent")
        row.pack(fill="x", padx=18)
        ctk.CTkLabel(row, text=tr("address"), font=self.fonts["n"], text_color=TEXT).pack(side="left")
        self._entry(row, self.st_addr, width=140, readonly=True).pack(side="left", padx=(10, 18))
        self._check(row, tr("verify_after"), self.verify_after).pack(side="left", padx=(0, 18))
        self._check(row, tr("preserve_s9"), self.preserve_s9).pack(side="left")
        opt_row = ctk.CTkFrame(tab, fg_color="transparent")
        opt_row.pack(fill="x", padx=18, pady=(8, 0))
        self._check(opt_row, tr("reset_after"), self.reset_after).pack(side="left")
        self._muted(tab, tr("st_backup_file")).pack(anchor="w", padx=18, pady=(12, 4))
        brow = ctk.CTkFrame(tab, fg_color="transparent")
        brow.pack(fill="x", padx=18)
        self._entry(brow, self.st_backup).pack(side="left", fill="x", expand=True, padx=(0, 10))
        self._secondary(brow, tr("browse_backup"), self._pick_st_backup).pack(side="left")
        row2 = ctk.CTkFrame(tab, fg_color="transparent")
        row2.pack(fill="x", padx=18, pady=(14, 18))
        self._secondary(row2, tr("backup_full"), self._do_backup).pack(side="left", padx=(0, 10))
        self._secondary(row2, tr("restore_full"), self._do_st_restore).pack(side="left", padx=(0, 10))
        self._primary(row2, tr("flash"), self._do_st_flash).pack(side="left", padx=(0, 10))
        self._secondary(row2, tr("reset_mcu"), self._do_reset).pack(side="left")

    def _build_usb(self, tab) -> None:
        self._muted(tab, tr("usb_note")).pack(anchor="w", padx=18, pady=(16, 8))
        row = ctk.CTkFrame(tab, fg_color="transparent")
        row.pack(fill="x", padx=18)
        ctk.CTkLabel(row, text=tr("start"), font=self.fonts["n"], text_color=TEXT).pack(side="left")
        self._entry(row, self.usb_start, width=130).pack(side="left", padx=(8, 18))
        ctk.CTkLabel(row, text=tr("length"), font=self.fonts["n"], text_color=TEXT).pack(side="left")
        self._entry(row, self.usb_length, width=130).pack(side="left", padx=(8, 0))
        self._muted(tab, tr("usb_len_note")).pack(anchor="w", padx=18, pady=(8, 0))
        self.usb_backup_label = self._muted(tab, "")
        self.usb_backup_label.pack(anchor="w", padx=18, pady=(10, 0))
        self._refresh_usb_backup_status()
        opts = ctk.CTkFrame(tab, fg_color="transparent")
        opts.pack(fill="x", padx=18, pady=(10, 0))
        self._check(opts, tr("auto_rollback"), self.auto_rollback).pack(side="left", padx=(0, 22))
        self._check(opts, tr("usb_verify"), self.usb_verify).pack(side="left")
        self._primary(tab, tr("flash"), self._do_usb_flash).pack(anchor="w", padx=18, pady=(14, 18))

    def _build_wifi(self, tab) -> None:
        conn = ctk.CTkFrame(tab, fg_color="transparent")
        conn.pack(fill="x", padx=18, pady=(16, 0))
        ctk.CTkLabel(conn, text=tr("ws_url"), font=self.fonts["s"], text_color=MUTED,
                     anchor="w").pack(anchor="w")
        row2 = ctk.CTkFrame(conn, fg_color="transparent")
        row2.pack(fill="x", pady=(6, 0))
        self._entry(row2, self.ws_url).pack(side="left", fill="x", expand=True, padx=(0, 10))
        self.mode_box = self._combo(row2, [tr("ch_auto"), tr("ch_msp"), tr("ch_cmd")], width=230)
        self.mode_box.pack(side="left")
        # 按钮单独一行：窗口变窄时不会被裁切（整页没有横向滚动条）
        row3 = ctk.CTkFrame(conn, fg_color="transparent")
        row3.pack(fill="x", pady=(8, 0))
        self._primary(row3, tr("connect"), self._do_wifi_connect).pack(side="left", padx=(0, 8))
        self._secondary(row3, tr("disconnect"), self._do_wifi_disconnect).pack(side="left", padx=(0, 8))
        self._secondary(row3, tr("reread"), self._do_wifi_reread).pack(side="left")
        self.wifi_info = self._muted(conn, tr("wifi_not_connected"))
        self.wifi_info.pack(anchor="w", pady=(10, 0))

        ctk.CTkLabel(tab, text=tr("cfg_group"), font=self.fonts["h"], text_color=TEXT,
                     anchor="w").pack(anchor="w", padx=18, pady=(16, 8))
        grid = ctk.CTkFrame(tab, fg_color="transparent")
        grid.pack(fill="x", padx=18)
        for c in range(3):
            grid.columnconfigure(c, weight=1)
        specs = [
            ("rate", "cfg_rate", [(i, n) for i, n in enumerate(wifi_ota.RATE_NAMES)][::-1]),
            ("tlm", "cfg_tlm", [(i, n) for i, n in enumerate(wifi_ota.TLM_NAMES)]),
            ("sw", "cfg_sw", [(0, "Wide"), (1, "Hybrid")]),
            ("pwr", "cfg_pwr", [(i, n) for i, n in enumerate(wifi_ota.POWER_NAMES)]),
            ("dyn", "cfg_dyn", [(0, tr("dyn_off")), (1, tr("dyn_on"))]),
            ("ant", "cfg_ant", [(0, tr("internal")), (1, tr("external"))]),
            ("mm", "cfg_mm", [(0, tr("off")), (1, tr("on"))]),
        ]
        self.cfg_boxes = {}
        for i, (key, label_key, values) in enumerate(specs):
            cell = ctk.CTkFrame(grid, fg_color="transparent")
            cell.grid(row=i // 3, column=i % 3, sticky="ew", padx=(0, 14), pady=6)
            ctk.CTkLabel(cell, text=tr(label_key), font=self.fonts["s"], text_color=MUTED,
                         anchor="w").pack(anchor="w")
            box = self._combo(cell, [v[1] for v in values])
            box.pack(fill="x", pady=(4, 0))
            self.cfg_boxes[key] = (box, values)
            if key == "sw":
                self.sw_box = box
            if key == "rate":
                box.configure(command=lambda _v: self._sync_sw())
        cell = ctk.CTkFrame(grid, fg_color="transparent")
        cell.grid(row=2, column=1, sticky="ew", padx=(0, 14), pady=6)
        ctk.CTkLabel(cell, text=tr("cfg_phrase"), font=self.fonts["s"], text_color=MUTED,
                     anchor="w").pack(anchor="w")
        self._entry(cell, self.cfg_phrase).pack(fill="x", pady=(4, 0))
        self._cfg_set("rate", 6)   # 250Hz
        self._cfg_set("pwr", 1)    # 25 mW
        self._sync_sw()
        brow = ctk.CTkFrame(tab, fg_color="transparent")
        brow.pack(fill="x", padx=18, pady=(12, 0))
        self._primary(brow, tr("save_cfg"), lambda: self._do_wifi_save(False)).pack(side="left", padx=(0, 8))
        self._secondary(brow, tr("clear_phrase"), lambda: self._do_wifi_save(True)).pack(side="left", padx=(0, 8))
        self._secondary(brow, tr("reboot_elrs"), self._do_reboot_elrs).pack(side="left", padx=(0, 8))
        self._secondary(brow, tr("reboot_tbs"), self._do_reboot_tbs, strong=True).pack(side="left")

        self._muted(tab, tr("wifi_flash_note")).pack(anchor="w", padx=18, pady=(16, 0))
        self._primary(tab, tr("flash_wifi"), self._do_wifi_flash).pack(anchor="w", padx=18, pady=(10, 18))

    def _sync_sw(self) -> None:
        if not self.sw_box:
            return
        previous = self._cfg_get("sw", 0)   # 保留当前/设备值，不按索引 0 重置
        full = self._cfg_get("rate", 6) in wifi_ota.FULLRES_RATES
        values = ([(0, "8ch (FullRes)"), (1, "16ch/2 (FullRes)"), (2, "12ch (FullRes)")] if full
                  else [(0, "Wide"), (1, "Hybrid")])
        box = self.sw_box
        box.configure(values=[v[1] for v in values])
        self.cfg_boxes["sw"] = (box, values)
        self._cfg_set("sw", min(previous, len(values) - 1))

    def _cfg_get(self, key: str, default: int = 0) -> int:
        box, values = self.cfg_boxes[key]
        label = box.get()
        for value, name in values:
            if name == label:
                return int(value)
        return default

    def _cfg_set(self, key: str, value: int) -> None:
        box, values = self.cfg_boxes[key]
        for v, name in values:
            if int(v) == int(value):
                box.set(name)
                return

    # ------------------------------------------------------------------ 语言
    def _on_lang(self, _value=None) -> None:
        self.lang = "en" if self.lang_box.get() == LANGS["en"] else "zh"
        set_lang(self.lang)
        self._build()
        self._refresh_builtin_firmwares(auto_select=False)
        self._refresh_fw_info()
        self._apply_dev_state(getattr(self, "_dev_state", {}))
        if self.wifi_cfg:
            self._fill_wifi_cfg(self.wifi_cfg)

    # ------------------------------------------------------------------ 日志 / 线程
    def log(self, msg: str) -> None:
        line = "[%s] %s" % (time.strftime("%H:%M:%S"), msg)
        self.uiq.put(("log", line))
        if self._log_fp:
            try:
                self._log_fp.write(line + "\n")
                self._log_fp.flush()
            except OSError:
                pass

    def _pump(self) -> None:
        try:
            while True:
                item = self.uiq.get_nowait()
                kind = item[0]
                if kind == "log":
                    self.logbox.insert("end", item[1] + "\n")
                    self.logbox.see("end")
                elif kind == "progress":
                    done, total = item[1], item[2]
                    frac = 1.0 if not total else min(1.0, done / total)
                    self.pbar.set(frac)
                    self.pct.configure(text="%d%%" % int(frac * 100))
                elif kind == "status":
                    self.status_text.set(item[1])
                elif kind == "dev":
                    self._apply_dev_state(item[1])
                elif kind == "wifi_cfg":
                    self._fill_wifi_cfg(item[1])
                elif kind == "wifi_drop":
                    self.wifi_cfg = {}
                    self.wifi_info.configure(text=tr("wifi_not_connected"))
                elif kind == "scan_done":
                    self._scan_running = False
                    if self._scan_after_id is None:
                        self._scan_after_id = self.after(5000, self._scan_devices)
                elif kind == "busy":
                    self.busy = item[1]
                elif kind == "callback":
                    fn, args, err = item[1], item[2], item[3]
                    if fn:
                        fn(args, err)
        except queue.Empty:
            pass
        self.after(120, self._pump)

    def _run(self, fn, on_done=None) -> None:
        if self.busy:
            self.log(tr("working"))
            return
        self.busy = True
        self.pbar.set(0)
        self.pct.configure(text="0%")

        def worker():
            result, err = None, None
            try:
                result = fn()
            except Exception as exc:  # noqa: BLE001
                err = exc
                self.log("%s: %s" % (tr("error"), exc))
                self.log(traceback.format_exc(limit=3))
            self.uiq.put(("busy", False))
            self.uiq.put(("callback", on_done, result, err))

        threading.Thread(target=worker, daemon=True).start()

    def _run_locked(self, fn):
        with self.st_lock:
            return fn()

    def _progress(self, done: int, total: int) -> None:
        self.uiq.put(("progress", done, total))

    def _status(self, text: str) -> None:
        self.uiq.put(("status", text))

    # ------------------------------------------------------------------ 设备识别
    def _scan_devices(self, force_swd: bool = False) -> None:
        # 任意时刻只有一条定时链、一个扫描线程；定时轮询仅用 -List（零 SWD 总线通信），
        # 仅在启动、探针新接入或手动点击「重新扫描」时才执行一次 SWD 目标探测。
        if self._scan_after_id is not None:
            try:
                self.after_cancel(self._scan_after_id)
            except tk.TclError:
                pass
            self._scan_after_id = None
        if self.busy or self._scan_running:
            self._scan_after_id = self.after(4000, self._scan_devices)
            return
        self._scan_running = True
        url = self.ws_url.get().strip()  # 主线程取快照，工作线程不再触碰 tk 变量

        def work():
            state = {"usb": [], "st": {}, "st_probes": [], "wifi": False, "st_error": ""}
            try:
                state["usb"] = usb_flash.hid_devices()
            except Exception as exc:  # noqa: BLE001
                state["usb_error"] = str(exc)
            try:
                with self.st_lock:
                    st = self._require_st()
                    probes = st.list_probes()
                    state["st_probes"] = probes
                    sns = tuple(p.get("sn", "") for p in probes)
                    if not probes:
                        self._last_st_probe_sns = ()
                        self._cached_st_mcu = {}
                        self._cached_st_error = ""
                    else:
                        need_probe = (
                            force_swd
                            or sns != self._last_st_probe_sns
                            or not self._st_swd_probed_once
                        )
                        if need_probe:
                            try:
                                self._cached_st_mcu = st.probe()
                                self._cached_st_error = ""
                            except Exception as exc:  # noqa: BLE001
                                self._cached_st_mcu = {}
                                self._cached_st_error = str(exc)[:220]
                            self._last_st_probe_sns = sns
                            self._st_swd_probed_once = True
                    state["st"] = dict(self._cached_st_mcu)
                    state["st_error"] = self._cached_st_error
            except Exception as exc:  # noqa: BLE001
                state["st_error"] = str(exc)[:220]
            try:
                hostport = url[5:].split("/", 1)[0]
                host, _, port = hostport.partition(":")
                with socket.create_connection((host, int(port or 80)), timeout=0.6):
                    state["wifi"] = True
            except Exception:  # noqa: BLE001
                state["wifi"] = False
            self.uiq.put(("dev", state))
            self.uiq.put(("scan_done", None))

        threading.Thread(target=work, daemon=True).start()

    def _apply_dev_state(self, state: dict) -> None:
        self._dev_state = state
        for key, ok in (("usb", bool(state.get("usb"))), ("wifi", bool(state.get("wifi")))):
            badge = self.badges[key]
            if ok:
                badge.configure(text=tr("detected") if key != "wifi" else tr("reachable"),
                                fg_color=BADGE_ON_BG, text_color=BADGE_ON_FG)
            else:
                badge.configure(text=tr("not_detected"), fg_color=BADGE_OFF_BG, text_color=BADGE_OFF_FG)
        sti = state.get("st") or {}
        st_probes = state.get("st_probes") or []
        st_badge = self.badges["st"]
        if sti:
            st_badge.configure(text=tr("detected"), fg_color=BADGE_ON_BG, text_color=BADGE_ON_FG)
        elif st_probes:
            st_badge.configure(text=tr("st_probe_only"), fg_color=SEG_BG, text_color=TEXT)
        else:
            st_badge.configure(text=tr("not_detected"), fg_color=BADGE_OFF_BG, text_color=BADGE_OFF_FG)
        parts = []
        for d in state.get("usb", []):
            parts.append("HID: %s (%s)" % (d.get("product"), d.get("serial")))
        if sti:
            wrp_s = ""
            wrp_raw = sti.get("wrp")
            if wrp_raw:
                try:
                    wrp_v = int(wrp_raw, 16) & 0xFFF
                    if sti.get("device_id", "").lower() == stlink.F407_DEV_ID and wrp_v != stlink.F407_WRP_UNLOCKED:
                        wrp_s = ", " + tr("st_wrp_locked", wrp=wrp_raw)
                    else:
                        wrp_s = ", WRP %s" % wrp_raw
                except ValueError:
                    wrp_s = ", WRP %s" % wrp_raw
            parts.append("ST-Link: %s %s, %s, %s%s" % (
                sti.get("family", "?"), sti.get("device_id", "?"),
                sti.get("flash", "?"), sti.get("voltage", "?"), wrp_s))
        elif st_probes:
            p0 = st_probes[0]
            parts.append("ST-Link: SN %s (FW %s) — %s" % (
                p0.get("sn", "?"), p0.get("fw", "?"), tr("st_probe_hint")))
        elif state.get("st_error"):
            parts.append("ST-Link: " + tr("unavailable"))
        if self.backup_path:
            parts.append("%s: %s" % (tr("backup_full"), self.backup_path))
        self.dev_text.set(" | ".join(parts) if parts else tr("not_detected"))

    # ------------------------------------------------------------------ 固件
    def _firmware_dir(self) -> Path:
        if DEFAULT_FIRMWARE_DIR.is_dir():
            return DEFAULT_FIRMWARE_DIR
        try:
            DEFAULT_FIRMWARE_DIR.mkdir(parents=True, exist_ok=True)
            return DEFAULT_FIRMWARE_DIR
        except OSError:
            return _app_dir()

    def _refresh_builtin_firmwares(self, auto_select: bool = False) -> None:
        fw_dir = DEFAULT_FIRMWARE_DIR
        files = sorted(
            (p for p in fw_dir.glob("*.bin") if p.is_file()),
            key=lambda p: p.name.lower(),
        ) if fw_dir.is_dir() else []
        self._builtin_fw_map = {p.name: p for p in files}
        values = list(self._builtin_fw_map.keys()) if files else [tr("no_builtin_firmware")]
        combo = getattr(self, "fw_combo", None)
        if combo is not None:
            combo.configure(values=values)
        cur = self.fw_path.get().strip()
        if files:
            matched = None
            if cur:
                try:
                    cur_res = Path(cur).resolve()
                    for name, p in self._builtin_fw_map.items():
                        if p.resolve() == cur_res:
                            matched = name
                            break
                except OSError:
                    pass
            if matched:
                if combo is not None:
                    combo.set(matched)
            elif auto_select or not cur:
                first_name = values[0]
                if combo is not None:
                    combo.set(first_name)
                self.fw_path.set(str(self._builtin_fw_map[first_name]))
                self._load_firmware()
            else:
                if combo is not None:
                    combo.set(tr("custom_firmware_selected"))
        else:
            if combo is not None:
                combo.set(values[0])

    def _on_select_builtin_fw(self, name: str) -> None:
        p = self._builtin_fw_map.get(name)
        if p is None:
            return
        self.fw_path.set(str(p))
        self._load_firmware()

    def _pick_firmware(self) -> None:
        init_dir = str(self._firmware_dir())
        path = filedialog.askopenfilename(
            initialdir=init_dir,
            filetypes=[("Firmware", "*.bin"), ("All files", "*.*")],
        )
        if not path:
            return
        self.fw_path.set(path)
        self._load_firmware()
        self._refresh_builtin_firmwares(auto_select=False)

    def _load_firmware(self) -> bool:
        try:
            self.fw = firmware.load(self.fw_path.get().strip())
        except Exception as exc:  # noqa: BLE001
            self.fw = None
            self.fw_info.configure(text="%s: %s" % (tr("error"), exc))
            return False
        if self.fw.kind == firmware.KIND_ELRS:
            self.st_addr.set("0x%08X" % crsf.ELRS_SECTOR_ADDR[self.fw.sector])
        elif self.fw.kind == firmware.KIND_FULL:
            self.st_addr.set("0x08000000")
        elif self.fw.kind == firmware.KIND_MAIN:
            self.st_addr.set("0x0800C000")
            # USB 默认长度 = min(主控内容长度, 0xA3FE0)：
            # 真机验证过 0xA3FE0；写满整个主控分区（0xB4000）曾被原厂 bootloader 拒绝。
            total = len(firmware.main_region_data(self.fw))
            self.usb_length.set("0x%X" % min(total, 0xA3FE0))
            self.usb_total_len = total
        self._refresh_fw_info()
        return True

    def _refresh_fw_info(self) -> None:
        if not self.fw:
            self.fw_info.configure(text=tr("no_firmware"))
            return
        fw = self.fw
        kind_key = "fw_kind_" + fw.kind
        kind = tr(kind_key) if kind_key in (
            "fw_kind_elrs", "fw_kind_full", "fw_kind_main", "fw_kind_unknown") else fw.kind
        extra = ""
        if fw.kind == firmware.KIND_ELRS:
            extra = " | S%d | Entry 0x%08X | SP 0x%08X" % (fw.sector, fw.entry, fw.sp)
        elif fw.kind == firmware.KIND_MAIN:
            extra = " | " + tr("layout_" + (fw.layout or "payload"))
        self.fw_info.configure(text="%s | %d B | %s%s\nSHA256 %s" % (
            fw.path.name, fw.size, kind, extra, fw.sha256))

    def _ensure_fw(self) -> bool:
        if self.fw is None or str(self.fw.path) != self.fw_path.get().strip():
            return self._load_firmware()
        return True

    def _refresh_usb_backup_status(self) -> None:
        lbl = getattr(self, "usb_backup_label", None)
        if lbl is None:
            return
        try:
            if not lbl.winfo_exists():
                return
            p = self.st_backup.get().strip()
            text = tr("usb_backup_linked", name=Path(p).name) if p else tr("usb_backup_unlinked")
            lbl.configure(text=text)
        except Exception:  # noqa: BLE001
            pass

    def _pick_st_backup(self) -> None:
        init_dir = str(DEFAULT_BACKUP_DIR) if DEFAULT_BACKUP_DIR.is_dir() else str(Path.home() / "Desktop")
        path = filedialog.askopenfilename(
            title=tr("pick_restore_title"),
            initialdir=init_dir,
            filetypes=[("Full backup (1 MiB)", "*.bin"), ("All files", "*.*")],
        )
        if not path:
            return
        try:
            sz = Path(path).stat().st_size
        except OSError as exc:
            self._dialog(tr("error"), "%s\n%s" % (tr("usb_backup_unreadable"), exc))
            return
        if sz != crsf.FLASH_SIZE:
            self._dialog(tr("error"), "%s\n%s: %d B" % (tr("usb_backup_bad"), tr("length"), sz))
            return
        self.st_backup.set(path)
        self.backup_path = Path(path)
        self._apply_dev_state(getattr(self, "_dev_state", {}))

    # ------------------------------------------------------------------ 对话框（统一黑白圆角风格）
    def _screen_metrics(self) -> tuple[int, int, float]:
        """(物理屏宽, 物理屏高, window scaling)。"""
        try:
            from customtkinter.windows.widgets.scaling import ScalingTracker
            scale = max(0.5, float(ScalingTracker.get_window_scaling(self)))
        except Exception:  # noqa: BLE001
            scale = 1.0
        return int(self.winfo_screenwidth() * scale), int(self.winfo_screenheight() * scale), scale

    def _popup_box_size(self, want_w: int, want_h: int) -> tuple[int, int]:
        """弹窗文本框尺寸按逻辑屏幕夹取，避免小屏幕/高缩放下按钮行落到屏幕外。"""
        sw, sh, scale = self._screen_metrics()
        logic_w, logic_h = int(sw / scale), int(sh / scale)
        return max(360, min(want_w, logic_w - 120)), max(120, min(want_h, logic_h - 260))

    def _place_popup(self, top) -> None:
        """居中于主窗口并夹取到屏幕内。

        winfo_reqwidth/reqheight、winfo_width/height 在 CTk 下已是物理像素，_screen_metrics()
        也返回物理屏幕，因此这里一律不再乘缩放。
        """
        top.update_idletasks()
        sw, sh, _scale = self._screen_metrics()
        tw, th = top.winfo_reqwidth(), top.winfo_reqheight()
        x = self.winfo_rootx() + max(0, (self.winfo_width() - tw) // 2)
        y = self.winfo_rooty() + max(0, (self.winfo_height() - th) // 2)
        top.geometry("+%d+%d" % (max(0, min(x, sw - tw)), max(0, min(y, sh - th))))

    def _dialog(self, title: str, message: str, yesno: bool = False) -> bool:
        top = ctk.CTkToplevel(self)
        top.title(title)
        top.configure(fg_color=BG)
        top.transient(self)
        top.grab_set()
        top.resizable(False, False)
        frame = ctk.CTkFrame(top, fg_color=CARD, corner_radius=18, border_width=1, border_color=BORDER)
        frame.pack(fill="both", expand=True, padx=14, pady=14)
        ctk.CTkLabel(frame, text=title, font=self.fonts["h"], text_color=TEXT,
                     anchor="w").pack(anchor="w", padx=18, pady=(16, 8))
        lines = message.count("\n") + max(1, len(message) // 70)
        bw, bh = self._popup_box_size(600, min(380, max(90, 26 * lines)))
        body = ctk.CTkTextbox(frame, width=bw, height=bh, corner_radius=12,
                              fg_color=INPUT_BG, text_color=TEXT, border_width=1, border_color=BORDER,
                              font=self.fonts["n"], wrap="word",
                              scrollbar_button_color="#C8C8C8", scrollbar_button_hover_color="#9A9A9A")
        body.pack(fill="both", expand=True, padx=18)
        body.insert("1.0", message)
        body.configure(state="disabled")
        result = {"ok": False}
        row = ctk.CTkFrame(frame, fg_color="transparent")
        row.pack(fill="x", padx=18, pady=16)

        def yes():
            result["ok"] = True
            top.destroy()

        if yesno:
            ok_btn = self._primary(row, tr("confirm"), yes)
            ok_btn.pack(side="left")
            self._secondary(row, tr("cancel"), top.destroy).pack(side="left", padx=(10, 0))
            top.bind("<Return>", lambda _e: yes())
            top.bind("<Escape>", lambda _e: top.destroy())
            ok_btn.focus_set()
        else:
            ok_btn = self._primary(row, tr("ok"), top.destroy)
            ok_btn.pack(side="left")
            top.bind("<Return>", lambda _e: top.destroy())
            top.bind("<Escape>", lambda _e: top.destroy())
            ok_btn.focus_set()
        self._place_popup(top)
        self.wait_window(top)
        return result["ok"]

    def _confirm_flash(self, summary: str) -> bool:
        top = ctk.CTkToplevel(self)
        top.title(tr("confirm_title"))
        top.configure(fg_color=BG)
        top.transient(self)
        top.grab_set()
        top.resizable(False, False)
        frame = ctk.CTkFrame(top, fg_color=CARD, corner_radius=18, border_width=1, border_color=BORDER)
        frame.pack(fill="both", expand=True, padx=14, pady=14)
        ctk.CTkLabel(frame, text=tr("confirm_title"), font=self.fonts["h"], text_color=TEXT,
                     anchor="w").pack(anchor="w", padx=18, pady=(16, 8))
        body = [summary, "", tr("confirm_risk")]
        if not self.backup_done:
            body.append(tr("no_backup_warn"))
        body += ["", tr("disclaimer_text")]
        bw, bh = self._popup_box_size(640, 340)
        box = ctk.CTkTextbox(frame, width=bw, height=bh, corner_radius=12, fg_color=INPUT_BG,
                             text_color=TEXT, border_width=1, border_color=BORDER,
                             font=self.fonts["n"], wrap="word",
                             scrollbar_button_color="#C8C8C8", scrollbar_button_hover_color="#9A9A9A")
        box.pack(fill="both", expand=True, padx=18)
        box.insert("1.0", "\n".join(body))
        box.configure(state="disabled")
        agree = tk.BooleanVar(value=False)
        result = {"ok": False}
        # 确认按钮始终可点：未勾选时显示「请先勾选同意」，勾选后变成「确认刷写」，
        # 避免出现"只有取消、找不到确认"的误解
        hint = ctk.CTkLabel(frame, text=tr("confirm_steps"), font=self.fonts["s"],
                            text_color=MUTED, anchor="w")

        def on_agree():
            btn.configure(text=tr("confirm") if agree.get() else tr("confirm_need_agree"))
            if agree.get():
                hint.configure(text=tr("confirm_steps"), font=self.fonts["s"], text_color=MUTED)

        def yes():
            if not agree.get():
                hint.configure(text=tr("confirm_need_agree_hint"), font=self.fonts["b"], text_color=TEXT)
                return
            result["ok"] = True
            top.destroy()

        hint.pack(anchor="w", padx=18, pady=(10, 0))
        ctk.CTkCheckBox(frame, text=tr("confirm_agree"), variable=agree, onvalue=True, offvalue=False,
                        corner_radius=6, checkbox_width=22, checkbox_height=22,
                        fg_color=BLACK, hover_color=HOVER, border_color=BLACK,
                        checkmark_color="#FFFFFF", text_color=TEXT, font=self.fonts["b"],
                        command=on_agree).pack(anchor="w", padx=18, pady=(6, 0))
        # 两个按钮都直接建在 row 里（CTk 按钮用 in_= 重新指定父容器不生效，会导致确认按钮不显示）
        row = ctk.CTkFrame(frame, fg_color="transparent")
        row.pack(fill="x", padx=18, pady=16)
        btn = self._primary(row, tr("confirm_need_agree"), yes)
        btn.pack(side="left")
        self._secondary(row, tr("cancel"), top.destroy).pack(side="left", padx=(10, 0))
        top.bind("<Escape>", lambda _e: top.destroy())
        top.bind("<Return>", lambda _e: yes() if agree.get() else None)
        self._place_popup(top)
        self.wait_window(top)
        return result["ok"]

    def _show_disclaimer(self) -> None:
        text = tr("disclaimer_text") + "\n" + tr("standard_banner") + "\n\n" + tr("backup_banner")
        top = ctk.CTkToplevel(self)
        top.title(tr("disclaimer_title"))
        top.configure(fg_color=BG)
        top.transient(self)
        top.grab_set()
        frame = ctk.CTkFrame(top, fg_color=CARD, corner_radius=18, border_width=1, border_color=BORDER)
        frame.pack(fill="both", expand=True, padx=14, pady=14)
        ctk.CTkLabel(frame, text=tr("disclaimer_title"), font=self.fonts["h"], text_color=TEXT,
                     anchor="w").pack(anchor="w", padx=18, pady=(16, 8))
        bw, bh = self._popup_box_size(640, 380)
        box = ctk.CTkTextbox(frame, width=bw, height=bh, corner_radius=12, fg_color=INPUT_BG,
                             text_color=TEXT, border_width=1, border_color=BORDER,
                             font=self.fonts["n"], wrap="word",
                             scrollbar_button_color="#C8C8C8", scrollbar_button_hover_color="#9A9A9A")
        box.pack(fill="both", expand=True, padx=18)
        box.insert("1.0", text)
        box.configure(state="disabled")
        row = ctk.CTkFrame(frame, fg_color="transparent")
        row.pack(fill="x", padx=18, pady=16)
        self._primary(row, tr("agree_continue"), top.destroy).pack(side="left")
        self._secondary(row, tr("quit"), self._on_close).pack(side="left", padx=(10, 0))
        top.bind("<Return>", lambda _e: top.destroy())        # 回车 = 同意并继续
        top.bind("<Escape>", lambda _e: self._on_close())      # Esc = 退出
        top.protocol("WM_DELETE_WINDOW", self._on_close)
        self._place_popup(top)
        self.wait_window(top)

    def _show_about(self) -> None:
        self._dialog(tr("about"), tr("about_text"))

    # ------------------------------------------------------------------ ST-Link 操作
    def _require_st(self) -> stlink.STLink:
        if self.st is None:
            self.st = stlink.STLink(log=self.log, temp_dir=self.log_dir)
        return self.st

    def _do_backup(self) -> None:
        try:
            self._require_st()
        except Exception as exc:  # noqa: BLE001
            self._dialog(tr("error"), tr("need_stlink") + "\n" + str(exc))
            return
        try:
            backup_dir = _ensure_writable_dir(DEFAULT_BACKUP_DIR, "backups")
        except RuntimeError as exc:
            self._dialog(tr("error"), tr("no_writable_dir") + "\n" + str(exc))
            return
        name = "mambo_full_%s.bin" % datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
        path = filedialog.asksaveasfilename(title=tr("save_backup_title"),
                                               initialdir=str(backup_dir), initialfile=name,
                                               defaultextension=".bin",
                                               filetypes=[("Backup", "*.bin")])
        if not path:
            return

        def work():
            self._status(tr("working"))
            with self.st_lock:
                sha = self._require_st().backup_full(path, passes=2, progress=self._progress)
            return path, sha

        def done(result, err):
            if err:
                self._status(tr("backup_failed"))
                self._dialog(tr("backup_failed"), str(err))
                return
            self.backup_path, sha = Path(result[0]), result[1]
            self.backup_done = True
            self.st_backup.set(str(self.backup_path))
            self.log("%s: %s\nSHA256 %s" % (tr("backup_done"), result[0], sha))
            self._status(tr("backup_done"))
            self._apply_dev_state(getattr(self, "_dev_state", {}))

        self._run(work, done)

    def _do_reset(self) -> None:
        def work():
            with self.st_lock:
                self._require_st().reset()
            return True
        self._run(work, lambda r, e: self._status(tr("done") if not e else tr("failed")))

    def _do_st_restore(self) -> None:
        """使用 ST-Link 页选中的 1 MiB 整片备份文件执行整片恢复（0x08000000）。"""
        try:
            self._require_st()
        except Exception as exc:  # noqa: BLE001
            self._dialog(tr("error"), tr("need_stlink") + "\n" + str(exc))
            return
        bpath = self.st_backup.get().strip()
        if not bpath:
            if self.fw is not None and self.fw.kind == firmware.KIND_FULL:
                bpath = str(self.fw.path)
                self.st_backup.set(bpath)
            else:
                self._pick_st_backup()
                bpath = self.st_backup.get().strip()
                if not bpath:
                    return
        try:
            data = Path(bpath).read_bytes()
        except OSError as exc:
            self._dialog(tr("error"), "%s\n%s" % (tr("usb_backup_unreadable"), exc))
            return
        if len(data) != crsf.FLASH_SIZE:
            self._dialog(tr("error"), "%s\n%s: %d B" % (tr("need_full_image"), tr("length"), len(data)))
            return
        self.st_addr.set("0x08000000")
        summary = ("%s — %s\n%s: %s\n%s: %d B\n%s: 0x08000000\nSHA256: %s\n\n%s" % (
            tr("tab_st"), tr("restore_full"), tr("st_backup_file").split("（", 1)[0], Path(bpath).name,
            tr("length"), len(data), tr("address"), hashlib_sha(data), tr("st_restore_warn")))
        if not self._confirm_flash(summary):
            self._status(tr("cancelled"))
            return
        self._execute_st_write(data, crsf.FLASH_BASE, preserve_s9=False)

    def _do_st_flash(self) -> None:
        if not self._ensure_fw():
            self._dialog(tr("error"), tr("need_firmware"))
            return
        fw = self.fw
        try:
            self._require_st()
        except Exception as exc:  # noqa: BLE001
            self._dialog(tr("error"), tr("need_stlink") + "\n" + str(exc))
            return
        preserve_s9 = False
        if fw.kind == firmware.KIND_FULL:
            if fw.size != crsf.FLASH_SIZE:
                self._dialog(tr("error"), tr("need_full_image"))
                return
            data, addr = fw.data, crsf.FLASH_BASE
            self.st_addr.set("0x%08X" % addr)
        elif fw.kind == firmware.KIND_ELRS:
            addr = crsf.ELRS_SECTOR_ADDR[fw.sector]
            data = fw.data
            if not 64 <= len(data) <= crsf.ELRS_SECTOR_SIZE or addr + len(data) > addr + crsf.ELRS_SECTOR_SIZE:
                self._dialog(tr("error"), "elrs_size_out_of_sector")
                return
            self.st_addr.set("0x%08X" % addr)
        elif fw.kind == firmware.KIND_MAIN:
            # 主控包地址强制为主控区起点，终点不得越过 S9（S10/S11 只有整片恢复可写）
            addr = crsf.MAIN_BASE
            try:
                data = firmware.main_region_data(fw)
            except ValueError as exc:
                self._dialog(tr("error"), str(exc))
                return
            if addr + len(data) > crsf.FLASH_BASE + crsf.MAIN_REGION_END:
                self._dialog(tr("error"), "payload_out_of_main_region")
                return
            self.st_addr.set("0x%08X" % addr)
            preserve_s9 = bool(self.preserve_s9.get())
        else:
            self._dialog(tr("error"), tr("fw_kind_unknown"))
            return
        extra_note = tr("st_restore_warn") if fw.kind == firmware.KIND_FULL else tr("st_data_loss_warn")
        s9_line = ("\n%s: %s" % (tr("preserve_s9"), tr("on") if preserve_s9 else tr("off"))) if fw.kind == firmware.KIND_MAIN else ""
        summary = ("%s\n%s: %s\n%s: %d B\n%s: 0x%08X%s\nSHA256: %s\n\n%s" % (
            tr("tab_st"), tr("firmware"), fw.path.name, tr("length"), len(data),
            tr("address"), addr, s9_line, hashlib_sha(data), extra_note))
        if not self._confirm_flash(summary):
            self._status(tr("cancelled"))
            return
        self._execute_st_write(data, addr, preserve_s9=preserve_s9)

    def _execute_st_write(self, data: bytes, addr: int, preserve_s9: bool = False) -> None:
        try:
            work_dir = self.log_dir or _ensure_writable_dir(LOG_DIR, "logs")
            tmp = work_dir / ("st_payload_%d.bin" % int(time.time()))
            tmp.write_bytes(data)
        except (OSError, RuntimeError) as exc:
            self._dialog(tr("error"), tr("no_writable_dir") + "\n" + str(exc))
            return
        verify = self.verify_after.get()
        do_reset = bool(self.reset_after.get())

        def work():
            self._status(tr("st_stage_check"))
            self._progress(5, 100)
            write_data = data
            with self.st_lock:
                st = self._require_st()
                ob = st.read_ob()
                self.log("ST-Link target: %s %s, %s, %s, RDP=%s, WRP=%s, OPTCR=%s" % (
                    ob.get("family", "?"), ob.get("device_id", "?"), ob.get("flash", "?"),
                    ob.get("voltage", "?"), ob.get("rdp", "?"),
                    ob.get("wrp", "?"), ob.get("optcr", "?")))
                if ob.get("flash_unknown"):
                    raise stlink.STLinkError(
                        "target_flash_size_unknown: please confirm radio is in Agent HID mode & SWD wiring is solid")
                if ob.get("wrp_locked"):
                    self.log(tr("st_wrp_unlocking", wrp=ob["wrp_val"]))
                    ob = st.unlock_wrp()
                self._cached_st_mcu = {k: v for k, v in ob.items() if isinstance(v, str)}
                self._cached_st_error = ""
                s3_to_s8_len = crsf.S9_BASE - crsf.S3_BASE  # 0x94000 = 606208 B
                if preserve_s9 and addr == crsf.MAIN_BASE and len(write_data) > s3_to_s8_len:
                    s9_head = st.read(crsf.FLASH_BASE + crsf.S9_BASE, 16)
                    if s9_head[:4] == b"MCFG":
                        write_data = write_data[:s3_to_s8_len]
                        tmp.write_bytes(write_data)
                        self.log(tr("s9_preserved_log", size=len(write_data)))
                    else:
                        self.log(tr("s9_empty_write_log", size=len(write_data)))
                self._status(tr("st_stage_prog"))
                self._progress(15, 100)
                st.program(tmp, addr)
                self.log("ST-Link program OK @0x%08X (%d B)" % (addr, len(write_data)))
                if verify:
                    self._status(tr("st_stage_verify"))
                    self._progress(50, 100)

                    def vprog(done: int, total: int) -> None:
                        frac = (done / total) if total else 1.0
                        self._progress(50 + int(45 * frac), 100)

                    ok, diff = st.verify_region(addr, write_data, progress=vprog)
                    self.log(tr("verify_ok") if ok else "%s (%d B)" % (tr("verify_diff"), diff))
                    if not ok:
                        raise stlink.STLinkError("verify_mismatch (%d B)" % diff)
                else:
                    self._progress(95, 100)
                    self.log(tr("skip_verify"))
                if do_reset:
                    self._status(tr("st_stage_reset"))
                    try:
                        st.reset()
                    except Exception as exc:  # noqa: BLE001
                        self.log("reset: %s" % exc)
                else:
                    self._status(tr("st_stage_halt"))
                    try:
                        st.halt()
                    except Exception as exc:  # noqa: BLE001
                        self.log("halt: %s" % exc)
                self._progress(100, 100)
            return True

        def done(_r, err):
            try:
                tmp.unlink()
            except OSError:
                pass
            if err:
                self._status(tr("flash_failed"))
                self._dialog(tr("flash_failed"), str(err))
            elif do_reset:
                self._status(tr("st_flash_done"))
            else:
                self._status(tr("st_flash_done_cold"))
                self._dialog(tr("done"), tr("st_flash_done_cold"))

        self._run(work, done)

    # ------------------------------------------------------------------ USB 操作
    def _st_reset_locked(self) -> None:
        with self.st_lock:
            self._require_st().reset()

    def _rollback(self, backup_path: str, backup_bytes: bytes) -> None:
        """整片回退（调用方必须已持有 st_lock）。任何失败都明确警示「回退失败、设备已擦除」。"""
        self.log("flashing failed after erase: rolling back")
        try:
            st = self._require_st()
            try:
                st.program(backup_path, crsf.FLASH_BASE)
                ok, _diff = st.verify_region(crsf.FLASH_BASE, backup_bytes)
            finally:
                try:
                    st.reset()
                except Exception as exc:  # noqa: BLE001
                    self.log("reset after rollback: %s" % exc)
            if not ok:
                raise stlink.STLinkError("rollback_verify_failed")
            self.log(tr("rollback_done"))
        except Exception as exc:  # noqa: BLE001
            self.log(tr("rollback_failed"))
            self.log(tr("erased_warn"))
            raise RollbackFailed("rollback_failed: %s" % exc) from exc

    def _do_usb_flash(self) -> None:
        if not self._ensure_fw():
            self._dialog(tr("error"), tr("need_firmware"))
            return
        fw = self.fw
        if fw.kind != firmware.KIND_MAIN:
            # USB 通道只接受布局明确的主控包，ELRS / 整片 / 未知格式一律拒绝
            self._dialog(tr("error"), tr("usb_need_main"))
            return
        try:
            start = int(self.usb_start.get().strip(), 0)
            length = int(self.usb_length.get().strip(), 0)
            payload = firmware.main_payload(fw, start, length)
        except Exception as exc:  # noqa: BLE001
            self._dialog(tr("error"), str(exc))
            return
        backup_bytes, backup_path = None, None
        bpath = self.st_backup.get().strip()
        if bpath:
            try:
                data = Path(bpath).read_bytes()
            except OSError as exc:
                msg = "%s\n%s" % (tr("usb_backup_unreadable"), exc)
                self.log("%s: %s" % (tr("error"), msg))
                self._dialog(tr("error"), msg)
                return
            if len(data) != crsf.FLASH_SIZE:
                msg = "%s\n%s: %d B" % (tr("usb_backup_bad"), tr("length"), len(data))
                self.log("%s: %s" % (tr("error"), msg))
                self._dialog(tr("error"), msg)
                return
            backup_bytes, backup_path = data, bpath
        rollback = self.auto_rollback.get() and backup_path is not None
        summary = ("%s\n%s: %s\n%s: 0x%X + 0x%X (%d B)\n%s: 0x%X (%d B)\n%s: %s\nSHA256(payload): %s" % (
            tr("tab_usb"), tr("firmware"), fw.path.name, tr("start"), start, length, len(payload),
            tr("total_len"), self.usb_total_len, self.usb_total_len,
            tr("auto_rollback"), tr("on") if rollback else tr("off"),
            hashlib_sha(payload)))
        if not self._confirm_flash(summary):
            self._status(tr("cancelled"))
            return
        opts = usb_flash.UsbOptions(start=start, length=length, backup=backup_bytes,
                                    backup_path=backup_path, auto_rollback=rollback,
                                    reset_cb=self._st_reset_locked)
        verify = self.usb_verify.get()

        def work():
            flasher = usb_flash.UsbFlasher(payload, opts, self.log, self._progress)
            self._status(tr("working"))
            verified = False
            try:
                # 持锁覆盖整段刷写与回读：阻止设备扫描的 ST-Link 探测并发干扰
                with self.st_lock:
                    flasher.run()
                    if verify:
                        time.sleep(6.0)
                        st = self._require_st()
                        data = st.read(crsf.FLASH_BASE, crsf.FLASH_SIZE, progress=self._progress)
                        ok = usb_flash.UsbFlasher.verify_readback(data, payload, start, backup_bytes, self.log)
                        if not ok:
                            raise stlink.STLinkError("readback_mismatch")
                        try:
                            st.reset()
                        except Exception as exc:  # noqa: BLE001
                            self.log("reset: %s" % exc)
                        verified = True
                    else:
                        self.log(tr("skip_verify"))
            except Exception:  # noqa: BLE001
                # 头帧被接受（已擦除）后的任何失败——含回读异常/不一致——统一走失败处理
                if flasher.erased:
                    if rollback and backup_path:
                        with self.st_lock:
                            self._rollback(backup_path, backup_bytes)
                    else:
                        self.log(tr("erased_warn"))
                raise
            return verified

        def done(verified, err):
            if isinstance(err, RollbackFailed):
                self._status(tr("rollback_failed_status"))
            elif err:
                self._status(tr("flash_failed"))
            elif verified:
                self._status(tr("flash_done"))
            else:
                self._status(tr("flash_unverified"))

        self._run(work, done)

    # ------------------------------------------------------------------ WiFi 操作
    def _wifi_client(self) -> wifi_ota.WifiOta:
        if self.wifi is None:
            self.wifi = wifi_ota.WifiOta(
                self.log, lambda s: self.log(s) if self._verbose_flag else None,
                on_drop=lambda: self.uiq.put(("wifi_drop", None)))
        return self.wifi

    def _require_wifi(self) -> bool:
        if self.wifi is None or not self.wifi.connected:
            self._dialog(tr("error"), tr("need_wifi"))
            return False
        return True

    def _do_wifi_connect(self) -> None:
        url = self.ws_url.get().strip()
        mode = ("auto", "msp", "cmd")[max(0, [tr("ch_auto"), tr("ch_msp"), tr("ch_cmd")].index(
            self.mode_box.get()) if self.mode_box.get() in (tr("ch_auto"), tr("ch_msp"), tr("ch_cmd")) else 0)]

        def work():
            ok = self._wifi_client().connect(url, mode)
            if not ok:
                raise wifi_ota.WifiError("handshake_failed")
            return self._wifi_client().config

        def done(cfg, err):
            if err:
                self.wifi_info.configure(text=tr("wifi_not_connected"))
                self._status(tr("failed"))
                return
            self._fill_wifi_cfg(cfg)
            self._status(tr("done"))

        self._run(work, done)

    def _do_wifi_disconnect(self) -> None:
        if self.busy:
            # 刷写/配置进行中禁止断开（首片会触发扇区擦除）
            return
        if self.wifi:
            self.wifi.close()
        self.wifi_cfg = {}
        self.wifi_info.configure(text=tr("wifi_not_connected"))
        self._status(tr("ready"))

    def _do_wifi_reread(self) -> None:
        if not self._require_wifi():
            return

        def work():
            return self._wifi_client().read_config()
        self._run(work, lambda cfg, err: self._fill_wifi_cfg(cfg) if not err else None)

    def _fill_wifi_cfg(self, cfg: dict) -> None:
        self.wifi_cfg = cfg or {}
        if not cfg:
            return
        if cfg.get("recovery"):
            self.wifi_info.configure(text="v%s | %s" % (cfg.get("version", "?"), tr("recovery_note")))
            return
        for key in ("rate", "tlm", "pwr", "dyn", "ant", "mm"):
            if key in cfg:
                self._cfg_set(key, cfg[key])
        if "rate" in cfg:
            self._sync_sw()
            self._cfg_set("sw", cfg.get("sw", 0))
        self.cfg_phrase.set(cfg.get("phrase", "") if cfg.get("has_phrase") else "")
        self.wifi_info.configure(text="Mambo ELRS v%s | UID %s | %s: %s | %s: %s | %s: %s%s" % (
            cfg.get("version", "?"), cfg.get("uid", "?"),
            tr("cfg_ant"), tr("external") if cfg.get("ant") else tr("internal"),
            tr("cfg_dyn"), tr("on") if cfg.get("dyn") else tr("off"),
            tr("cfg_mm"), tr("on") if cfg.get("mm") else tr("off"),
            (" | " + cfg.get("phrase", "")) if cfg.get("has_phrase") else ""))

    def _do_wifi_save(self, clear_phrase: bool) -> None:
        if not self._require_wifi():
            return
        if clear_phrase and not self._dialog(tr("confirm_title"), tr("confirm_clear_phrase"), yesno=True):
            return
        cfg = {k: self._cfg_get(k, 0) for k in ("rate", "tlm", "sw", "pwr", "dyn", "ant", "mm")}
        cfg["phrase"] = self.cfg_phrase.get()

        def work():
            with self.st_lock:
                self._wifi_client().save_config(cfg, clear_phrase)
                self.log(tr("save_ok"))
                return self._wifi_client().read_config()

        self._run(work, lambda c, err: self._fill_wifi_cfg(c) if not err else None)

    def _do_reboot_elrs(self) -> None:
        if not self._require_wifi():
            return
        if not self._dialog(tr("confirm_title"), tr("confirm_reboot_elrs"), yesno=True):
            return
        self._run(lambda: self._run_locked(lambda: self._wifi_client().reboot("elrs")),
                  lambda _r, err: self._status(tr("done") if not err else tr("failed")))

    def _do_reboot_tbs(self) -> None:
        if not self._require_wifi():
            return
        if not self._dialog(tr("confirm_title"), tr("confirm_reboot_tbs"), yesno=True):
            return
        self._run(lambda: self._run_locked(lambda: self._wifi_client().reboot("tbs")),
                  lambda _r, err: self._status(tr("done") if not err else tr("failed")))

    def _do_wifi_flash(self) -> None:
        if not self._require_wifi():
            return
        if not self._ensure_fw():
            self._dialog(tr("error"), tr("need_firmware"))
            return
        fw = self.fw
        if fw.kind != firmware.KIND_ELRS or not (64 <= fw.size <= crsf.ELRS_SECTOR_SIZE):
            self._dialog(tr("error"), tr("bad_elrs_fw"))
            return
        summary = ("%s\n%s: %s\n%s: %d B | S%d | Entry 0x%08X\nSHA256: %s" % (
            tr("tab_wifi"), tr("firmware"), fw.path.name, tr("length"), fw.size,
            fw.sector, fw.entry, fw.sha256))
        if not self._confirm_flash(summary):
            self._status(tr("cancelled"))
            return

        def work():
            self._status(tr("working"))
            with self.st_lock:   # 阻止设备扫描的 ST-Link 探测与 OTA 并发
                self._wifi_client().flash(fw.data, self._progress)
            return True

        self._run(work, lambda _r, err: self._status(tr("flash_failed") if err else tr("flash_done")))

    # ------------------------------------------------------------------ 关闭
    def _on_close(self) -> None:
        try:
            if self.wifi:
                self.wifi.close()
        except Exception:  # noqa: BLE001
            pass
        try:
            if self._log_fp:
                self._log_fp.close()
        except OSError:
            pass
        self.destroy()


def hashlib_sha(data: bytes) -> str:
    import hashlib
    return hashlib.sha256(data).hexdigest().upper()


def main() -> int:
    app = App()
    app.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
