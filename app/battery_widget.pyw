#!/usr/bin/env python3
"""Small always-on-top battery widget for the Keychron K1 Pro.

This is a fallback for systems where the notification-area icon is hidden or
not registered: it shows the battery as a normal floating window that can be
dragged with the mouse. It reuses the readers from keychron_battery.py.
"""

from __future__ import annotations

import ctypes
import queue
import threading
import tkinter as tk

import keychron_battery as kb

BG = "#f8f9fa"
FG = "#202124"
MUTED = "#5f6368"
GREEN = "#34a853"
AMBER = "#f29900"
RED = "#ea4335"
BLUE = "#8ab4f8"


class WidgetMonitor(kb.BatteryMonitor):
    def __init__(self, config, updates: "queue.Queue[kb.BatteryState]") -> None:
        super().__init__(config)
        self.updates = updates

    def update_state(self, new_state: kb.BatteryState) -> None:
        super().update_state(new_state)
        self.updates.put(new_state)


class BatteryWidget:
    def __init__(self, root: tk.Tk) -> None:
        self.root = root
        self.updates: "queue.Queue[kb.BatteryState]" = queue.Queue()
        self.monitor = WidgetMonitor(kb.load_config(), self.updates)
        self._drag = None
        self._state = kb.BatteryState()

        self._build()
        self._start_readers()
        self._position()
        self.root.after(200, self._poll)

    def _build(self) -> None:
        self.root.overrideredirect(True)
        self.root.attributes("-topmost", True)
        self.root.configure(bg=BG)

        frame = tk.Frame(self.root, bg=BG, padx=10, pady=6, highlightthickness=1, highlightbackground="#dadce0")
        frame.pack(fill="both", expand=True)

        self.canvas = tk.Canvas(frame, width=54, height=34, bg=BG, highlightthickness=0)
        self.canvas.grid(row=0, column=0, rowspan=2, padx=(0, 8))

        self.pct = tk.Label(frame, text="--%", font=("Segoe UI", 18, "bold"), fg=FG, bg=BG)
        self.pct.grid(row=0, column=1, sticky="w")

        self.status = tk.Label(frame, text="waiting", font=("Segoe UI", 8), fg=MUTED, bg=BG)
        self.status.grid(row=1, column=1, sticky="w")

        self.menu = tk.Menu(self.root, tearoff=0)
        self.menu.add_command(label="Refresh now", command=self.refresh)
        self.menu.add_command(label="Open data folder", command=self.open_folder)
        self.menu.add_separator()
        self.menu.add_command(label="Quit", command=self.quit)

        for widget in (self.root, frame, self.canvas, self.pct, self.status):
            widget.bind("<Button-1>", self._start_drag)
            widget.bind("<B1-Motion>", self._drag_move)
            widget.bind("<ButtonRelease-1>", self._end_drag)
            widget.bind("<Button-3>", self._show_menu)
        self.root.bind("<Double-Button-1>", lambda _event: self.refresh())

        self.draw_battery(None)

    def _position(self) -> None:
        self.root.update_idletasks()
        width = self.root.winfo_width()
        height = self.root.winfo_height()
        screen_w = self.root.winfo_screenwidth()
        screen_h = self.root.winfo_screenheight()
        x = max(0, screen_w - width - 24)
        y = max(0, screen_h - height - 180)
        self.root.geometry(f"+{x}+{y}")
        self.root.lift()
        self._force_topmost()
        self.root.after(2000, self._keep_on_top)

    def _force_topmost(self) -> None:
        try:
            hwnd = ctypes.windll.user32.GetAncestor(self.root.winfo_id(), 2)  # GA_ROOT
            ctypes.windll.user32.SetWindowPos(
                hwnd, -1, 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0010 | 0x0040
            )
        except Exception:
            pass

    def _keep_on_top(self) -> None:
        try:
            self.root.attributes("-topmost", True)
            self.root.lift()
            self._force_topmost()
        except Exception:
            pass
        self.root.after(2000, self._keep_on_top)

    def _start_readers(self) -> None:
        for target in (self.monitor._raw_loop, self.monitor._consumer_loop):
            threading.Thread(target=target, name=target.__name__, daemon=True).start()

    def _poll(self) -> None:
        latest = None
        try:
            while True:
                latest = self.updates.get_nowait()
        except queue.Empty:
            pass

        if latest is not None:
            self._state = latest
            self._render(latest)

        self.root.after(200, self._poll)

    def _render(self, state: kb.BatteryState) -> None:
        if state.percent is None:
            self.pct.configure(text="--%", fg=MUTED)
            self.status.configure(text="no sample" if state.source == "USB" else "waiting")
            self.draw_battery(None)
            return

        percent = max(0, min(100, state.percent))
        if percent <= 15:
            color = RED
        elif percent <= 35:
            color = AMBER
        else:
            color = GREEN

        self.pct.configure(text=f"{percent}%", fg=color)
        parts = []
        if state.charging:
            parts.append("charging")
        parts.append("USB" if state.source == "USB" else "BT")
        age = state.age_seconds
        if age is not None and age > 90 and not state.charging:
            parts.append(f"{age // 60}m old")
        self.status.configure(text=" В· ".join(parts))
        self.draw_battery(percent, state.charging, color)

    def draw_battery(self, percent, charging=False, color=GREEN) -> None:
        canvas = self.canvas
        canvas.delete("all")
        x0, y0, x1, y1 = 4, 5, 46, 29
        canvas.create_rectangle(x0, y0, x1, y1, outline="#5f6368", width=2)
        canvas.create_rectangle(x1, 11, x1 + 4, 23, fill="#5f6368", outline="")

        if percent is not None:
            fill_width = int((x1 - x0 - 4) * max(0, min(100, percent)) / 100)
            if fill_width > 0:
                canvas.create_rectangle(x0 + 2, y0 + 2, x0 + 2 + fill_width, y1 - 2, fill=color, outline="")

        if charging:
            canvas.create_polygon(
                28, 1, 18, 18, 26, 18, 22, 33, 38, 13, 30, 13, 34, 1,
                fill=BLUE, outline="",
            )

    def _start_drag(self, event) -> None:
        self._drag = (event.x_root - self.root.winfo_x(), event.y_root - self.root.winfo_y())

    def _drag_move(self, event) -> None:
        if self._drag is not None:
            self.root.geometry(f"+{event.x_root - self._drag[0]}+{event.y_root - self._drag[1]}")

    def _end_drag(self, _event) -> None:
        self._drag = None

    def _show_menu(self, event) -> None:
        try:
            self.menu.tk_popup(event.x_root, event.y_root)
        finally:
            self.menu.grab_release()

    def refresh(self) -> None:
        self.monitor.refresh_event.set()

    def open_folder(self) -> None:
        try:
            kb.os.startfile(kb.ACTIVE_LOG_DIR)
        except Exception:
            pass

    def quit(self) -> None:
        self.monitor.stop_event.set()
        self.root.destroy()


def main() -> int:
    kb.setup_logging(False)
    kb._patch_pystray_win32()
    root = tk.Tk()
    BatteryWidget(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())


