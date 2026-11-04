/* Copyright 2026
 *
 * Battery reporting for Keychron K1 Pro (CKBT51).
 *
 * The CKBT51 module is Bluetooth Classic only and its HID descriptor has no
 * battery usage, so the host cannot use the standard HID/BLE battery path.
 * This module adds:
 *
 *   1. Raw HID over USB - exact percentage, voltage and flags on request.
 *      The K1 Pro keeps USB enumerated in Bluetooth mode, so this works while
 *      the mode switch is on Bluetooth and a USB cable is connected.
 *   2. Consumer-page beacon - the level is encoded in unused Consumer usages
 *      (0x0300 + percent while discharging, 0x0380 + percent while charging).
 *      A userspace HID client can read the raw input report over Bluetooth.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>

#define BATTERY_REPORT_RAW_HID_CMD 0xAC
#define BATTERY_REPORT_PROTOCOL_VERSION 0x01

enum battery_report_subcmd {
    BATTERY_REPORT_SUB_GET   = 0x01,
    BATTERY_REPORT_SUB_STATE = 0x81,
};

enum battery_report_offset {
    BATTERY_REPORT_OFF_CMD       = 0,
    BATTERY_REPORT_OFF_SUB       = 1,
    BATTERY_REPORT_OFF_VERSION   = 2,
    BATTERY_REPORT_OFF_PERCENT   = 3,
    BATTERY_REPORT_OFF_VOLTAGE   = 4,
    BATTERY_REPORT_OFF_FLAGS     = 6,
    BATTERY_REPORT_OFF_TRANSPORT = 7,
    BATTERY_REPORT_OFF_BT_STATE  = 8,
    BATTERY_REPORT_OFF_AGE       = 10,
};

enum battery_report_flags {
    BATTERY_REPORT_FLAG_USB_POWER  = 1 << 0,
    BATTERY_REPORT_FLAG_HAS_SAMPLE = 1 << 1,
    BATTERY_REPORT_FLAG_EMPTY      = 1 << 2,
    BATTERY_REPORT_FLAG_CRITICAL   = 1 << 3,
};

#define BATTERY_REPORT_PERCENT_UNKNOWN 0xFF

void battery_report_notify_sample(void);
void battery_report_notify_key_activity(bool pressed);
void battery_report_task(void);
bool battery_report_raw_hid_rx(uint8_t *data, uint8_t length);
