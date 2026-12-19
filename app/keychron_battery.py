#!/usr/bin/env python3
"""Keychron K1 Pro battery tray monitor.

Reads battery state from two channels provided by the custom QMK firmware:
  * raw HID over USB (exact percentage/voltage, works while the mode switch
    is on Bluetooth and a USB cable is connected)
  * a Consumer-page beacon over Bluetooth (percentage only, sent while typing)

Requires: hidapi, pystray, pillow.
"""

from __future__ import annotations

import argparse
import ctypes
import json
import logging
import os
import sys
import tempfile
import threading
import time
import winreg
from logging.handlers import RotatingFileHandler
from typing import Optional

try:
    import hid
except Exception as exc:  # pragma: no cover
    print(f"Cannot import hidapi: {exc}\nInstall it with: pip install hidapi")
    raise SystemExit(1)

import pystray
from PIL import Image, ImageDraw, ImageFont

APP_NAME = "Keychron K1 Pro Battery"
APP_ID = "KeychronK1ProBattery"
VID = 0x3434
PID = 0x0210

RAW_USAGE_PAGE = 0xFF60
RAW_USAGE = 0x61
CONSUMER_USAGE_PAGE = 0x0C
CONSUMER_USAGE = 0x01

CMD = 0xAC
SUB_GET = 0x01
SUB_STATE = 0x81

FLAG_USB_POWER = 1 << 0
FLAG_HAS_SAMPLE = 1 << 1
FLAG_EMPTY = 1 << 2
FLAG_CRITICAL = 1 << 3

BEACON_DISCHARGING = 0x0300
BEACON_CHARGING = 0x0380

CONFIG_DIR = os.path.join(os.environ.get("APPDATA", os.path.expanduser("~")), APP_ID)
CONFIG_PATH = os.path.join(CONFIG_DIR, "config.json")
LOG_DIR = os.path.join(os.environ.get("LOCALAPPDATA", CONFIG_DIR), APP_ID)
LOG_PATH = os.path.join(LOG_DIR, "app.log")

DEFAULT_CONFIG = {
    "low_threshold": 20,
    "critical_threshold": 10,
    "notify": True,
    "poll_interval": 60,
    "autostart": False,
}

log = logging.getLogger(APP_ID)


def _patch_pystray_win32() -> None:
    """Allow the tray icon to run in restricted/UIPI-limited sessions.

    pystray calls ChangeWindowMessageFilterEx while creating its window and does
    not tolerate a permission error. The call is only needed for Explorer-restart
    messages, so a failure can be ignored.
    """
    try:
        import pystray._win32 as _win32

        original = _win32.win32.ChangeWindowMessageFilterEx
        if getattr(original, "_keychron_safe", False):
            return

        def safe(*args, **kwargs):
            try:
                return original(*args, **kwargs)
            except Exception:
                return True

        safe._keychron_safe = True
        _win32.win32.ChangeWindowMessageFilterEx = safe
    except Exception:
        pass


class BatteryState:
    def __init__(self) -> None:
        self.percent: Optional[int] = None
        self.voltage_mv: Optional[int] = None
        self.charging = False
        self.has_sample = False
        self.rate = 0  # 0 unknown, 1 usb, 2 bluetooth
        self.bt_state = 0
        self.flags = 0
        self.age: Optional[int] = None
        self.source = ""
        self.updated = 0.0

    @property
    def known(self) -> bool:
        return self.percent is not None

    @property
    def age_seconds(self) -> Optional[int]:
        return int(time.time() - self.updated) if self.updated else None


def load_config() -> dict:
    cfg = dict(DEFAULT_CONFIG)
    try:
        os.makedirs(CONFIG_DIR, exist_ok=True)
        with open(CONFIG_PATH, "r", encoding="utf-8") as fh:
            cfg.update(json.load(fh))
    except FileNotFoundError:
        save_config(cfg)
    except Exception:
        log.exception("Could not read config, using defaults")
    return cfg


def save_config(cfg: dict) -> None:
    try:
        os.makedirs(CONFIG_DIR, exist_ok=True)
        with open(CONFIG_PATH, "w", encoding="utf-8") as fh:
            json.dump(cfg, fh, indent=2)
    except Exception:
        log.exception("Could not write config")


ACTIVE_LOG_DIR = LOG_DIR


def setup_logging(debug: bool) -> None:
    global ACTIVE_LOG_DIR
    root = logging.getLogger()
    root.setLevel(logging.DEBUG if debug else logging.INFO)

    handler = None
    candidates = [LOG_DIR]
    try:
        candidates.append(os.path.join(tempfile.gettempdir(), APP_ID))
    except Exception:
        pass
    candidates.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "logs"))

    for directory in candidates:
        try:
            os.makedirs(directory, exist_ok=True)
            handler = RotatingFileHandler(
                os.path.join(directory, "app.log"),
                maxBytes=1_000_000,
                backupCount=2,
                encoding="utf-8",
            )
            ACTIVE_LOG_DIR = directory
            break
        except Exception:
            continue

    if handler is not None:
        handler.setFormatter(logging.Formatter("%(asctime)s %(levelname)s %(message)s"))
        root.addHandler(handler)
    if debug:
        stream = logging.StreamHandler()
        stream.setFormatter(logging.Formatter("%(asctime)s %(levelname)s %(message)s"))
        root.addHandler(stream)
    if handler is None:
        logging.getLogger(APP_ID).warning("Could not open a log file; continuing without file logging")


def single_instance():
    kernel32 = ctypes.windll.kernel32
    handle = kernel32.CreateMutexW(None, False, f"Global\\{APP_ID}")
    if not handle:
        return None
    if kernel32.GetLastError() == 183:  # ERROR_ALREADY_EXISTS
        kernel32.CloseHandle(handle)
        return None
    return handle


def _find_device(usage_page: int, usage: int, prefer_bluetooth: bool = False):
    candidates = []
    for dev in hid.enumerate(VID, PID):
        if dev.get("usage_page") == usage_page and dev.get("usage") == usage:
            candidates.append(dev)
    if not candidates:
        return None
    if prefer_bluetooth:
        for dev in candidates:
            path = dev.get("path") or b""
            if b"00001124-0000-1000-8000-00805f9b34fb" in path.lower():
                return dev
    return candidates[0]


def _make_font(size: int):
    for name in ("arialbd.ttf", "segoeuib.ttf", "arial.ttf", "segoeui.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except Exception:
            continue
    return ImageFont.load_default()


def make_icon(percent: Optional[int], charging: bool = False) -> Image.Image:
    img = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    if percent is None:
        color = (140, 140, 140, 255)
        fill = 0.0
        text = "?"
    else:
        percent = max(0, min(100, percent))
        fill = percent / 100.0
        if percent <= 15:
            color = (235, 59, 48, 255)
        elif percent <= 35:
            color = (255, 170, 0, 255)
        else:
            color = (52, 168, 83, 255)
        text = f"{percent}"

    # Battery body
    body = (7, 16, 52, 48)
    d.rounded_rectangle(body, radius=6, outline=(230, 230, 230, 255), width=4)
    d.rectangle((52, 25, 59, 39), fill=(230, 230, 230, 255))

    # Fill
    if fill > 0:
        inner = (12, 21, 47, 43)
        width = int((inner[2] - inner[0]) * fill)
        if width > 0:
            d.rounded_rectangle((inner[0], inner[1], inner[0] + width, inner[3]), radius=3, fill=color)

    if charging:
        # Simple lightning bolt
        d.polygon([(30, 10), (20, 33), (29, 33), (25, 54), (42, 28), (33, 28), (37, 10)], fill=(120, 200, 255, 255))

    # Percentage text (readable at larger tray sizes, harmless at 16 px)
    if percent is not None and not charging:
        font = _make_font(20)
        bbox = d.textbbox((0, 0), text, font=font)
        tw = bbox[2] - bbox[0]
        th = bbox[3] - bbox[1]
        d.text(((64 - tw) / 2, 32 - th / 2 - bbox[1]), text, font=font, fill=(255, 255, 255, 255))

    return img


class BatteryMonitor:
    def __init__(self, config: dict) -> None:
        self.config = config
        self.state = BatteryState()
        self.lock = threading.Lock()
        self.stop_event = threading.Event()
        self.refresh_event = threading.Event()
        self.icon: Optional[pystray.Icon] = None
        self._threads: list[threading.Thread] = []
        self._raw_prefix: Optional[bytes] = None
        self._notified: set[int] = set()
        self._startup_notified = False
        self._last_ui = 0.0
        self._last_ui_percent: Optional[int] = None
        self._last_ui_charging: Optional[bool] = None

    # ------------------------------------------------------------------ UI
    def status_text(self) -> str:
        state = self.state
        if not state.known:
            if state.source == "USB":
                return f"{APP_NAME}: no battery sample (switch to Bluetooth mode)"
            return f"{APP_NAME}: waiting for data - type on the keyboard"
        charging = " charging" if state.charging else ""
        age = state.age_seconds
        age_txt = ""
        if age is not None and age > 90 and not state.charging:
            age_txt = f", {age // 60} min old"
        src = "USB" if state.source == "USB" else "Bluetooth"
        return f"{APP_NAME}: {state.percent}%{charging} ({src}){age_txt}"

    def build_menu(self) -> pystray.Menu:
        return pystray.Menu(
            pystray.MenuItem(lambda item: self.status_text(), None, enabled=False),
            pystray.MenuItem("Refresh now", self.refresh),
            pystray.MenuItem("Start with Windows", self.toggle_autostart, checked=lambda item: bool(self.config.get("autostart"))),
            pystray.MenuItem("Open data folder", self.open_data_folder),
            pystray.MenuItem("Quit", self.quit),
        )

    def refresh_ui(self, force: bool = False) -> None:
        if self.icon is None:
            return
        now = time.time()
        if not force and now - self._last_ui < 1.0:
            return
        self._last_ui = now
        self.icon.icon = make_icon(self.state.percent, self.state.charging)
        self.icon.title = self.status_text()

    def refresh(self, icon=None, item=None) -> None:
        self.refresh_event.set()
        if _find_device(RAW_USAGE_PAGE, RAW_USAGE) is None:
            if self.icon is not None:
                self.icon.notify("Type on the keyboard to send a fresh Bluetooth reading.", APP_NAME)

    def toggle_autostart(self, icon=None, item=None) -> None:
        self.config["autostart"] = not self.config.get("autostart", False)
        save_config(self.config)
        set_autostart(self.config["autostart"])
        self.refresh_ui(force=True)

    def open_data_folder(self, icon=None, item=None) -> None:
        os.makedirs(ACTIVE_LOG_DIR, exist_ok=True)
        os.startfile(ACTIVE_LOG_DIR)

    def quit(self, icon=None, item=None) -> None:
        self.stop_event.set()
        if self.icon is not None:
            self.icon.stop()

    # --------------------------------------------------------------- state
    def update_state(self, new_state: BatteryState) -> None:
        with self.lock:
            self.state = new_state
        self.refresh_ui()
        self.maybe_notify()
        self.maybe_startup_notice()

    def maybe_startup_notice(self) -> None:
        if self._startup_notified or self.icon is None or not self.state.known:
            return
        self._startup_notified = True
        charging = " charging" if self.state.charging else ""
        log.info("startup notice: %s%%%s", self.state.percent, charging)
        self.icon.notify(f"Keychron K1 Pro: {self.state.percent}%{charging}", APP_NAME)

    def maybe_notify(self) -> None:
        state = self.state
        if not self.config.get("notify", True) or self.icon is None:
            return
        if not state.known:
            return

        low = int(self.config.get("low_threshold", 20))
        critical = int(self.config.get("critical_threshold", 10))
        thresholds = sorted({low, critical}, reverse=True)

        if state.charging:
            self._notified.clear()
            return

        percent = int(state.percent)
        for threshold in thresholds:
            if percent <= threshold and threshold not in self._notified:
                self._notified.add(threshold)
                level = "critical" if threshold == critical else "low"
                self.icon.notify(
                    f"Keyboard battery {level}: {percent}% remaining. Please charge it.",
                    APP_NAME,
                )
                log.info("notified low battery: %s%% (threshold %s)", percent, threshold)

        for threshold in list(self._notified):
            if percent > threshold + 5:
                self._notified.discard(threshold)

    # ------------------------------------------------------------- readers
    def _open(self, dev_info):
        dev = hid.device()
        dev.open_path(dev_info["path"])
        return dev

    def raw_query(self) -> Optional[BatteryState]:
        dev_info = _find_device(RAW_USAGE_PAGE, RAW_USAGE)
        if not dev_info:
            return None
        dev = None
        try:
            dev = self._open(dev_info)
            payload = bytes([CMD, SUB_GET] + [0] * 30)
            prefixes = [b"\x00", b""]
            if self._raw_prefix is not None:
                prefixes = [self._raw_prefix] + [p for p in prefixes if p != self._raw_prefix]
            for prefix in prefixes:
                try:
                    dev.write(prefix + payload)
                except Exception:
                    log.debug("raw write failed with prefix %r", prefix, exc_info=True)
                    continue
                deadline = time.time() + 0.75
                while time.time() < deadline:
                    data = dev.read(64, 100)
                    if not data:
                        continue
                    data = bytes(data)
                    if len(data) >= 2 and data[0] == 0 and data[1] == CMD:
                        data = data[1:]
                    if len(data) >= 12 and data[0] == CMD and data[1] == SUB_STATE:
                        self._raw_prefix = prefix
                        return self._parse_state(data)
            return None
        except Exception:
            log.debug("raw query failed", exc_info=True)
            return None
        finally:
            if dev is not None:
                try:
                    dev.close()
                except Exception:
                    pass

    @staticmethod
    def _parse_state(data: bytes) -> Optional[BatteryState]:
        if len(data) < 12:
            return None
        state = BatteryState()
        state.flags = data[6]
        state.has_sample = bool(state.flags & FLAG_HAS_SAMPLE)
        percent = data[3]
        state.percent = percent if state.has_sample and percent <= 100 else None
        state.voltage_mv = (data[4] | (data[5] << 8)) if state.has_sample else None
        state.charging = bool(state.flags & FLAG_USB_POWER)
        state.rate = data[7]
        state.bt_state = data[8]
        age = data[10] | (data[11] << 8)
        state.age = None if age == 0xFFFF else age
        state.source = "USB"
        state.updated = time.time()
        return state

    def _handle_consumer(self, data: bytes) -> None:
        if not data:
            return
        # The consumer report has report ID 0x0A and three 16-bit usages.
        # With the report ID it is 7 bytes; without it, 6 bytes.
        if len(data) >= 7:
            offsets = (1,)
        elif len(data) >= 6:
            offsets = (0,)
        else:
            return

        for offset in offsets:
            usages = [data[offset + 2 * i] | (data[offset + 2 * i + 1] << 8) for i in range(3)]
            for usage in usages:
                if BEACON_DISCHARGING <= usage <= BEACON_DISCHARGING + 100:
                    self._accept_beacon(usage - BEACON_DISCHARGING, False)
                    return
                if BEACON_CHARGING <= usage <= BEACON_CHARGING + 100:
                    self._accept_beacon(usage - BEACON_CHARGING, True)
                    return

    def _accept_beacon(self, percent: int, charging: bool) -> None:
        state = BatteryState()
        state.percent = max(0, min(100, percent))
        state.charging = charging
        state.has_sample = True
        state.rate = 2
        state.source = "Bluetooth"
        state.updated = time.time()
        log.info("bluetooth beacon: %s%%%s", state.percent, " charging" if charging else "")
        self.update_state(state)

    def _raw_loop(self) -> None:
        while not self.stop_event.is_set():
            try:
                state = self.raw_query()
                if state is not None:
                    log.debug("raw state: %s%% %smV flags=0x%02x", state.percent, state.voltage_mv, state.flags)
                    self.update_state(state)
            except Exception:
                log.exception("raw loop error")
            timeout = float(self.config.get("poll_interval", 60))
            if _find_device(RAW_USAGE_PAGE, RAW_USAGE) is None:
                timeout = 5.0
            self.refresh_event.wait(timeout)
            self.refresh_event.clear()

    def _consumer_loop(self) -> None:
        while not self.stop_event.is_set():
            dev_info = _find_device(CONSUMER_USAGE_PAGE, CONSUMER_USAGE, prefer_bluetooth=True)
            if not dev_info:
                self.stop_event.wait(2.0)
                continue
            dev = None
            try:
                dev = self._open(dev_info)
                log.info("listening for Bluetooth battery beacons")
                while not self.stop_event.is_set():
                    data = dev.read(64, 250)
                    if data:
                        self._handle_consumer(bytes(data))
            except Exception:
                log.debug("consumer read failed", exc_info=True)
                self.stop_event.wait(2.0)
            finally:
                if dev is not None:
                    try:
                        dev.close()
                    except Exception:
                        pass

    def start(self, icon: pystray.Icon) -> None:
        self.icon = icon
        self.refresh_ui(force=True)
        for target in (self._raw_loop, self._consumer_loop):
            thread = threading.Thread(target=target, name=target.__name__, daemon=True)
            thread.start()
            self._threads.append(thread)


def set_autostart(enabled: bool) -> None:
    key_path = r"Software\Microsoft\Windows\CurrentVersion\Run"
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key_path, 0, winreg.KEY_SET_VALUE) as key:
            if enabled:
                if getattr(sys, "frozen", False):
                    cmd = f'"{sys.executable}"'
                else:
                    script = os.path.abspath(sys.argv[0])
                    python = sys.executable
                    pythonw = os.path.join(os.path.dirname(python), "pythonw.exe")
                    if os.path.exists(pythonw):
                        python = pythonw
                    cmd = f'"{python}" "{script}"'
                winreg.SetValueEx(key, APP_ID, 0, winreg.REG_SZ, cmd)
                log.info("autostart enabled: %s", cmd)
            else:
                try:
                    winreg.DeleteValue(key, APP_ID)
                    log.info("autostart disabled")
                except FileNotFoundError:
                    pass
    except Exception:
        log.exception("could not update autostart")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--debug", action="store_true")
    args = parser.parse_args()
    setup_logging(args.debug)
    _patch_pystray_win32()

    mutex = single_instance()
    if mutex is None:
        log.info("another instance is already running")
        return 0

    config = load_config()
    monitor = BatteryMonitor(config)
    icon = pystray.Icon(
        APP_ID,
        make_icon(None),
        f"{APP_NAME}: starting...",
        monitor.build_menu(),
    )
    set_autostart(bool(config.get("autostart")))
    log.info("starting %s", APP_NAME)
    try:
        icon.run(setup=monitor.start)
    finally:
        monitor.stop_event.set()
        log.info("stopped")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
