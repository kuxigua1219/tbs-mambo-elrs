# -*- coding: utf-8 -*-
"""PyInstaller 入口（绝对导入，避免以脚本方式运行包内 __main__.py 的相对导入问题）。

windowed 模式下 sys.stdout/sys.stderr 为 None：这里把它们重定向到日志文件，
避免 tkinter/Tcl 在打印回调异常时触发 bgerror 弹窗；启动期与运行期异常也写入 crash 日志。
"""
import pathlib
import sys
import traceback


def _log_dir() -> pathlib.Path:
    """日志目录：exe 同级 logs\\ 优先；不可写时回退到 %LOCALAPPDATA% 或系统临时目录。"""
    import os
    import tempfile
    if getattr(sys, "frozen", False):
        candidates = [pathlib.Path(sys.executable).resolve().parent / "logs"]
    else:
        env_log = os.environ.get("MAMBO_LOG_DIR", "").strip()
        candidates = [pathlib.Path(env_log)] if env_log else [pathlib.Path(__file__).resolve().parent / "logs"]
    local = os.environ.get("LOCALAPPDATA")
    if local:
        candidates.append(pathlib.Path(local) / "MamboFlasher" / "logs")
    candidates.append(pathlib.Path(tempfile.gettempdir()) / "MamboFlasher" / "logs")
    for cand in candidates:
        try:
            cand.mkdir(parents=True, exist_ok=True)
            probe = cand / ".write_test"
            probe.write_text("ok", encoding="utf-8")
            probe.unlink()
            return cand
        except OSError:
            continue
    return candidates[0]


_LOG_DIR = _log_dir()
_CRASH_LOG = _LOG_DIR / "exe_crash.log"

try:
    _LOG_DIR.mkdir(parents=True, exist_ok=True)
    (_LOG_DIR / "exe_start.log").write_text("launcher start\n", encoding="utf-8")
    sys.stdout = open(_LOG_DIR / "exe_stdout.log", "a", encoding="utf-8")
    sys.stderr = open(_LOG_DIR / "exe_stderr.log", "a", encoding="utf-8")
except OSError:
    pass

try:
    from mambo_flasher.app import main
except BaseException:  # noqa: BLE001
    try:
        _CRASH_LOG.write_text("IMPORT FAILED\n" + traceback.format_exc(), encoding="utf-8")
    except OSError:
        pass
    raise

if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except SystemExit:
        raise
    except BaseException:  # noqa: BLE001
        try:
            _CRASH_LOG.write_text("RUNTIME FAILED\n" + traceback.format_exc(), encoding="utf-8")
        except OSError:
            pass
        raise
