#!/usr/bin/env python3
"""Quick diagnostic for the K1 Pro battery firmware.

Usage:
    python test_battery.py --raw
    python test_battery.py --listen 30
"""

import argparse
import os
import sys
import time

APP_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "app")
sys.path.insert(0, APP_DIR)

import keychron_battery as kb  # noqa: E402


def print_state(state):
    if state is None:
        print("raw HID: no response")
        return
    print(f"percent:   {state.percent}")
    print(f"voltage:   {state.voltage_mv} mV")
    print(f"charging:  {state.charging}")
    print(f"sample:    {state.has_sample}")
    print(f"transport: {state.rate} (0 none, 1 usb, 2 bluetooth)")
    print(f"bt state:  {state.bt_state}")
    print(f"flags:     0x{state.flags:02x}")
    print(f"age:       {state.age} s")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--raw", action="store_true", help="query the raw HID interface")
    parser.add_argument("--listen", type=int, default=0, metavar="SECONDS", help="listen for Bluetooth beacons")
    args = parser.parse_args()

    monitor = kb.BatteryMonitor(kb.DEFAULT_CONFIG)

    if args.raw:
        print("raw HID device:", kb._find_device(kb.RAW_USAGE_PAGE, kb.RAW_USAGE))
        print_state(monitor.raw_query())

    if args.listen:
        dev_info = kb._find_device(kb.CONSUMER_USAGE_PAGE, kb.CONSUMER_USAGE, prefer_bluetooth=True)
        if not dev_info:
            print("Bluetooth consumer collection not found")
            return 1
        dev = monitor._open(dev_info)
        print(f"listening for beacons for {args.listen}s (type on the keyboard)...")
        deadline = time.time() + args.listen
        try:
            while time.time() < deadline:
                data = dev.read(64, 250)
                if data:
                    raw = bytes(data)
                    print(time.strftime("%H:%M:%S"), raw.hex(" "))
                    monitor._handle_consumer(raw)
                    if monitor.state.known:
                        print(f"  -> {monitor.state.percent}% {'charging' if monitor.state.charging else ''}")
        finally:
            dev.close()

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
