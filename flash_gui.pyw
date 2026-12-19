#!/usr/bin/env python3
"""Mouse-only flasher for the Keychron K1 Pro battery firmware.

The window stays open and waits for the keyboard to appear in DFU mode.  You
can click "Flash" while the keyboard is still working, then perform the
physical Off -> USB -> Esc -> Cable sequence.  The tool detects 0483:df11 and
flashes automatically, so no keyboard input is needed on the host.
"""

from __future__ import annotations

import ctypes
import hashlib
import os
import queue
import re
import subprocess
import sys
import threading
import time
import tkinter as tk
from tkinter import messagebox, ttk

ROOT = os.path.dirname(os.path.abspath(__file__))
DFU = os.path.join(ROOT, "tools", "dfu-util.exe")
CUSTOM = os.path.join(ROOT, "firmware", "keychron_k1_pro_ansi_rgb_via_battery.bin")
STOCK = os.path.join(ROOT, "firmware", "keychron_k1_pro_ansi_rgb_via_stock.bin")
LOG_PATH = os.path.join(ROOT, "flash_gui.log")
ZADIG = os.path.join(ROOT, "tools", "zadig.exe")

EXPECTED_SHA256 = {
    CUSTOM: "08B6C560DFDEB0A4C6338B270606217CB4DCA9F4CAB41EC279379D19F6693F80",
    STOCK: "ADE2E7D40CE5F7D4189798B8C8E6D7612E5135098CAAEA123D42B2C4A7B820DD",
}

CREATE_NO_WINDOW = 0x08000000 if os.name == "nt" else 0
DFU_ID = "0483:df11"
WAIT_SECONDS = 600

INSTRUCTIONS = (
    "1. Click \"Flash custom firmware\" (or \"Restore stock firmware\").\n"
    "2. Put the keyboard into DFU:\n"
    "      side switch -> Off\n"
    "      connect the USB cable\n"
    "      hold Esc (or press the reset button under the space bar)\n"
    "      while holding Esc, slide the switch to Cable\n"
    "3. This window waits for 0483:df11 and flashes automatically.\n"
    "   Do not disconnect the cable until it says Done.\n"
    "4. If Windows cannot open the DFU device (LIBUSB_ERROR_NOT_SUPPORTED),\n"
    "   click \"Install DFU driver (Zadig)\" once and try again."
)

DRIVER_HELP = (
    "Windows found the STM32 DFU device (0483:df11), but it is using a driver "
    "that libusb/dfu-util cannot open (LIBUSB_ERROR_NOT_SUPPORTED).\n\n"
    "Install the WinUSB driver once:\n"
    "1. Put the keyboard into DFU mode (Off -> USB -> hold Esc -> Cable).\n"
    "2. Zadig will open after you click Yes.\n"
    "3. In Zadig: Options -> List All Devices.\n"
    "4. Select STM32 BOOTLOADER (0483:df11).\n"
    "5. Choose WinUSB (v6.1...) in the driver field.\n"
    "6. Click Replace Driver / Install Driver.\n"
    "7. Wait for success, close Zadig, then click Flash custom firmware again.\n\n"
    "The keyboard must be in DFU mode while installing the driver.\n\n"
    "Open Zadig now?"
)


def sha256(path: str) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest().upper()


def dfu_list() -> str:
    try:
        proc = subprocess.run(
            [DFU, "-l"],
            cwd=ROOT,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
            creationflags=CREATE_NO_WINDOW,
        )
        return proc.stdout or ""
    except Exception as exc:
        return f"dfu-util error: {exc}"


class FlasherApp:
    def __init__(self, root: tk.Tk) -> None:
        self.root = root
        self.root.title("Keychron K1 Pro firmware flasher")
        self.root.minsize(720, 540)
        self.root.geometry("780x580")

        self.events: "queue.Queue[tuple[str, object]]" = queue.Queue()
        self.worker: threading.Thread | None = None
        self.cancel = threading.Event()
        self.waiting = False
        self.flashing = False

        self.status_var = tk.StringVar(value="Ready.")
        self.progress = ttk.Progressbar(root, mode="determinate", maximum=100)
        self.force_var = tk.BooleanVar(value=False)

        self._build_ui()
        self.root.protocol("WM_DELETE_WINDOW", self.on_close)
        self.root.after(100, self._poll_events)
        self._log("Firmware flasher ready.")
        self._log(f"dfu-util: {DFU}")
        self._log(f"Zadig:    {ZADIG} ({'found' if os.path.exists(ZADIG) else 'missing'})")
        self._log("Click a button below; the keyboard can still be in normal mode.")

    # ---------------------------------------------------------------- UI
    def _build_ui(self) -> None:
        style = ttk.Style()
        try:
            style.theme_use("vista")
        except Exception:
            pass

        outer = ttk.Frame(self.root, padding=14)
        outer.pack(fill="both", expand=True)

        title = ttk.Label(outer, text="Keychron K1 Pro battery firmware", font=("Segoe UI", 14, "bold"))
        title.pack(anchor="w")

        intro = ttk.Label(
            outer,
            text="Mouse-only flasher. It waits for DFU mode in the background, so you do not need keyboard input on the PC.",
            wraplength=730,
        )
        intro.pack(anchor="w", pady=(4, 10))

        instructions = ttk.Label(outer, text=INSTRUCTIONS, justify="left", wraplength=730)
        instructions.pack(anchor="w", pady=(0, 10))

        buttons = ttk.Frame(outer)
        buttons.pack(fill="x", pady=(0, 6))

        self.custom_btn = ttk.Button(buttons, text="Flash custom firmware", command=self.flash_custom)
        self.custom_btn.pack(side="left")

        self.stock_btn = ttk.Button(buttons, text="Restore stock firmware", command=self.flash_stock)
        self.stock_btn.pack(side="left", padx=(8, 0))

        self.cancel_btn = ttk.Button(buttons, text="Cancel waiting", command=self.cancel_wait, state="disabled")
        self.cancel_btn.pack(side="left", padx=(8, 0))

        quit_btn = ttk.Button(buttons, text="Quit", command=self.on_close)
        quit_btn.pack(side="right")

        buttons2 = ttk.Frame(outer)
        buttons2.pack(fill="x", pady=(0, 10))

        self.force_chk = ttk.Checkbutton(buttons2, text="Force (skip SHA256 check)", variable=self.force_var)
        self.force_chk.pack(side="left")

        self.driver_btn = ttk.Button(buttons2, text="Install DFU driver (Zadig)", command=self.install_driver)
        self.driver_btn.pack(side="left", padx=(8, 0))

        self.status = ttk.Label(outer, textvariable=self.status_var, font=("Segoe UI", 10, "bold"))
        self.status.pack(anchor="w", pady=(2, 4))

        self.progress.pack(fill="x", pady=(0, 10))

        log_frame = ttk.Frame(outer)
        log_frame.pack(fill="both", expand=True)

        self.log_text = tk.Text(log_frame, height=16, wrap="none", state="disabled", font=("Consolas", 9))
        scroll_y = ttk.Scrollbar(log_frame, orient="vertical", command=self.log_text.yview)
        scroll_x = ttk.Scrollbar(log_frame, orient="horizontal", command=self.log_text.xview)
        self.log_text.configure(yscrollcommand=scroll_y.set, xscrollcommand=scroll_x.set)

        self.log_text.grid(row=0, column=0, sticky="nsew")
        scroll_y.grid(row=0, column=1, sticky="ns")
        scroll_x.grid(row=1, column=0, sticky="ew")
        log_frame.rowconfigure(0, weight=1)
        log_frame.columnconfigure(0, weight=1)

        hint = ttk.Label(
            outer,
            text="Tip: click Flash first, then put the keyboard into DFU. The tool will detect it and start by itself.",
        )
        hint.pack(anchor="w", pady=(8, 0))

    # ------------------------------------------------------------ helpers
    def _log(self, message: str) -> None:
        try:
            with open(LOG_PATH, "a", encoding="utf-8") as fh:
                fh.write(f"{time.strftime('%Y-%m-%d %H:%M:%S')} {message}\n")
        except Exception:
            pass
        self.events.put(("log", message))

    def _status(self, message: str) -> None:
        self.events.put(("status", message))

    def _progress(self, value: int) -> None:
        self.events.put(("progress", value))

    def _buttons_enabled(self, enabled: bool) -> None:
        state = "normal" if enabled else "disabled"
        self.custom_btn.configure(state=state)
        self.stock_btn.configure(state=state)
        self.force_chk.configure(state=state)
        self.driver_btn.configure(state=state)

    def _poll_events(self) -> None:
        try:
            while True:
                kind, payload = self.events.get_nowait()
                if kind == "log":
                    self._append_log(str(payload))
                elif kind == "status":
                    self.status_var.set(str(payload))
                elif kind == "progress":
                    self.progress["value"] = int(payload)
                elif kind == "flashing_started":
                    self.waiting = False
                    self.flashing = True
                    self.cancel_btn.configure(state="disabled")
                    self.progress.stop()
                    self.progress.configure(mode="determinate", value=0)
                elif kind == "done":
                    self._finish(str(payload[0]), str(payload[1]))
        except queue.Empty:
            pass
        self.root.after(100, self._poll_events)

    def _append_log(self, message: str) -> None:
        self.log_text.configure(state="normal")
        self.log_text.insert("end", message + "\n")
        self.log_text.see("end")
        self.log_text.configure(state="disabled")

    # ------------------------------------------------------------- action
    def flash_custom(self) -> None:
        self._start(CUSTOM, "custom firmware")

    def flash_stock(self) -> None:
        self._start(STOCK, "stock firmware (rollback)")

    def _start(self, binary: str, label: str) -> None:
        if self.worker and self.worker.is_alive():
            return
        if not os.path.exists(DFU):
            messagebox.showerror("Missing dfu-util", f"Not found:\n{DFU}")
            return
        if not os.path.exists(binary):
            messagebox.showerror("Missing firmware", f"Not found:\n{binary}")
            return

        self._log("")
        self._log(f"--- {label} ---")
        actual = sha256(binary)
        expected = EXPECTED_SHA256.get(binary)
        self._log(f"File:   {binary}")
        self._log(f"SHA256: {actual}")
        if expected and actual != expected and not self.force_var.get():
            messagebox.showerror(
                "SHA256 mismatch",
                "The firmware file does not match the expected hash.\n\n"
                f"expected: {expected}\nactual:   {actual}\n\n"
                "Tick \"Force\" only if you know what you are doing.",
            )
            return

        self.cancel.clear()
        self.waiting = True
        self.flashing = False
        self._buttons_enabled(False)
        self.cancel_btn.configure(state="normal")
        self.progress.stop()
        self.progress.configure(mode="indeterminate", value=0)
        self.progress.start(15)
        self._status("Waiting for the DFU device (0483:df11)...")
        self._log("")
        self._log("Put the keyboard into DFU now:")
        self._log("  1. side switch -> Off")
        self._log("  2. connect the USB cable")
        self._log("  3. hold Esc (or press the reset button under the space bar)")
        self._log("  4. while holding Esc, slide the switch to Cable")
        self._log("Waiting up to 10 minutes. You can click Cancel waiting.")

        self.worker = threading.Thread(target=self._worker, args=(binary, label), daemon=True)
        self.worker.start()

    def cancel_wait(self) -> None:
        if self.waiting:
            self.cancel.set()
            self._status("Cancelling...")
            self._log("Cancel requested.")

    def install_driver(self) -> None:
        if not os.path.exists(ZADIG):
            messagebox.showerror(
                "Zadig not found",
                f"Not found:\n{ZADIG}\n\nDownload Zadig from https://zadig.akeo.ie/ and place it in tools/.",
            )
            return
        if messagebox.askyesno("Install DFU driver (WinUSB)", DRIVER_HELP):
            try:
                subprocess.Popen([ZADIG], cwd=ROOT)
                self._log("Opened Zadig. Select STM32 BOOTLOADER (0483:df11), choose WinUSB, click Replace Driver.")
                self._status("Zadig opened. Install WinUSB for 0483:df11, then click Flash again.")
            except Exception as exc:
                messagebox.showerror("Cannot start Zadig", str(exc))

    def _worker(self, binary: str, label: str) -> None:
        try:
            deadline = time.time() + WAIT_SECONDS
            while time.time() < deadline and not self.cancel.is_set():
                listing = dfu_list()
                if DFU_ID in listing.lower():
                    self._log("")
                    self._log("DFU device found:")
                    for line in listing.strip().splitlines():
                        if line.strip():
                            self._log("  " + line.strip())
                    low = listing.lower()
                    if "libusb_error_not_supported" in low or "cannot open dfu device" in low:
                        self._log("Driver problem: Windows cannot open the DFU device with libusb.")
                        self._log("Use the 'Install DFU driver (Zadig)' button, then try again.")
                        self.events.put(("done", ("driver", listing.strip())))
                        return
                    break
                time.sleep(0.75)

            if self.cancel.is_set():
                self.events.put(("done", ("cancelled", label)))
                return
            if time.time() >= deadline:
                self.events.put(("done", ("timeout", "DFU device not found within 10 minutes")))
                return

            self.events.put(("flashing_started", None))
            self._status("Flashing... do not disconnect the cable.")
            self._log("")
            self._log("Flashing... do not disconnect the cable.")
            cmd = [DFU, "-a", "0", "-s", "0x08000000:leave", "-D", binary]
            self._log("$ " + " ".join(f'"{part}"' if " " in part else part for part in cmd))

            proc = subprocess.Popen(
                cmd,
                cwd=ROOT,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                bufsize=0,
                creationflags=CREATE_NO_WINDOW,
            )
            assert proc.stdout is not None
            pending = b""
            while True:
                chunk = proc.stdout.read(4096)
                if not chunk:
                    break
                pending += chunk
                parts = re.split(rb"[\r\n]", pending)
                pending = parts.pop()
                for part in parts:
                    line = part.decode("utf-8", "replace").strip()
                    if not line:
                        continue
                    self._log(line)
                    match = re.search(r"(\d+)%", line)
                    if match:
                        self._progress(min(100, int(match.group(1))))
            if pending:
                line = pending.decode("utf-8", "replace").strip()
                if line:
                    self._log(line)
                    match = re.search(r"(\d+)%", line)
                    if match:
                        self._progress(min(100, int(match.group(1))))

            rc = proc.wait()
            if rc == 0:
                self._progress(100)
                self.events.put(("done", ("success", label)))
            else:
                self.events.put(("done", ("failed", f"dfu-util exited with code {rc}")))
        except Exception as exc:
            self.events.put(("done", ("failed", str(exc))))

    def _finish(self, kind: str, message: str) -> None:
        self.waiting = False
        self.flashing = False
        self.progress.stop()
        self._buttons_enabled(True)
        self.cancel_btn.configure(state="disabled")

        if kind == "success":
            self.progress.configure(mode="determinate", value=100)
            self._status("Done. Switch the keyboard back to Bluetooth.")
            self._log("")
            self._log("SUCCESS: firmware flashed.")
            self._log("Switch the keyboard back to Bluetooth and reconnect it.")
            messagebox.showinfo(
                "Done",
                "Firmware flashed successfully.\n\n"
                "Switch the keyboard back to Bluetooth, then reconnect it to Windows.",
            )
        elif kind == "cancelled":
            self.progress.configure(mode="determinate", value=0)
            self._status("Cancelled.")
            self._log("Cancelled.")
        elif kind == "timeout":
            self.progress.configure(mode="determinate", value=0)
            self._status("DFU device not found.")
            self._log("ERROR: " + message)
            messagebox.showerror("DFU not found", message)
        elif kind == "driver":
            self.progress.configure(mode="determinate", value=0)
            self._status("DFU driver problem (WinUSB required).")
            self._log("ERROR: the DFU device is present but cannot be opened by libusb.")
            self._log("Click 'Install DFU driver (Zadig)' and follow the steps, then click Flash again.")
            messagebox.showerror(
                "DFU driver problem",
                "Windows found the STM32 DFU device (0483:df11), but its current driver "
                "is not WinUSB/libusb-compatible (LIBUSB_ERROR_NOT_SUPPORTED).\n\n"
                "Install the WinUSB driver once:\n"
                "1. Keep the keyboard in DFU mode.\n"
                "2. Click 'Install DFU driver (Zadig)'.\n"
                "3. In Zadig: Options -> List All Devices.\n"
                "4. Select STM32 BOOTLOADER (0483:df11).\n"
                "5. Choose WinUSB (v6.1...) and click Replace Driver.\n"
                "6. Close Zadig and click Flash custom firmware again.\n\n"
                "This affects only the DFU bootloader device, not the keyboard itself.",
            )
        else:
            self.progress.configure(mode="determinate", value=0)
            self._status("Flashing failed.")
            self._log("ERROR: " + message)
            messagebox.showerror("Flashing failed", message)

    def on_close(self) -> None:
        if self.flashing:
            messagebox.showwarning(
                "Flashing in progress",
                "Do not close the window while flashing.\nWait until it says Done.",
            )
            return
        if self.waiting:
            if not messagebox.askyesno("Quit", "Stop waiting for DFU and quit?"):
                return
            self.cancel.set()
        self.root.destroy()


def main() -> int:
    if os.name == "nt":
        try:
            ctypes.windll.shcore.SetProcessDpiAwareness(1)
        except Exception:
            pass

    root = tk.Tk()
    FlasherApp(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
