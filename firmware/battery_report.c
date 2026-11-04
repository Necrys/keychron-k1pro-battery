/* Copyright 2026
 *
 * Battery reporting for Keychron K1 Pro (CKBT51).
 *
 * See battery_report.h for the protocol overview.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

#include "quantum.h"
#include "raw_hid.h"
#include "battery_report.h"

#ifdef KC_BLUETOOTH_ENABLE
#    include "bluetooth.h"
#    include "transport.h"
#    include "battery.h"
#    include "lpm.h"

extern void bluetooth_send_consumer(uint16_t data);
#endif

#define BATTERY_BEACON_BASE_DISCHARGING 0x0300
#define BATTERY_BEACON_BASE_CHARGING    0x0380
#define BATTERY_BEACON_RELEASE          0x0000

#ifndef BATTERY_BEACON_ACTIVITY_WINDOW
#    define BATTERY_BEACON_ACTIVITY_WINDOW 60000
#endif
#ifndef BATTERY_BEACON_MIN_INTERVAL
#    define BATTERY_BEACON_MIN_INTERVAL 60000
#endif
#ifndef BATTERY_BEACON_RELEASE_DELAY
#    define BATTERY_BEACON_RELEASE_DELAY 20
#endif
#ifndef BATTERY_BEACON_QUIET_TIME
#    define BATTERY_BEACON_QUIET_TIME 400
#endif
#ifndef BATTERY_REPORT_KEY_STALE_MS
#    define BATTERY_REPORT_KEY_STALE_MS 5000
#endif

static bool     has_sample      = false;
static uint32_t sample_time     = 0;
static uint32_t last_activity   = 0;
static uint32_t last_key_event  = 0;
static uint32_t last_beacon     = 0;
static uint32_t release_timer   = 0;
static uint8_t  last_percent    = BATTERY_REPORT_PERCENT_UNKNOWN;
static bool     last_charging   = false;
static bool     release_pending = false;
static uint8_t  held_keys       = 0;

void battery_report_notify_sample(void) {
    has_sample  = true;
    sample_time = sync_timer_read32() | 1;
}

void battery_report_notify_key_activity(bool pressed) {
    last_activity  = sync_timer_read32() | 1;
    last_key_event = last_activity;

    if (pressed) {
        if (held_keys < 255) held_keys++;
    } else if (held_keys > 0) {
        held_keys--;
    }
}

static uint8_t battery_report_percent(void) {
    uint8_t percent = battery_get_percentage();
    return percent > 100 ? 100 : percent;
}

static void battery_report_send_beacon(void) {
    uint8_t  percent  = battery_report_percent();
    bool     charging = usb_power_connected();
    uint16_t usage    = (charging ? BATTERY_BEACON_BASE_CHARGING : BATTERY_BEACON_BASE_DISCHARGING) + percent;

    bluetooth_send_consumer(usage);

    last_beacon     = sync_timer_read32() | 1;
    last_percent    = percent;
    last_charging   = charging;
    release_pending = true;
    release_timer   = last_beacon;
}

void battery_report_task(void) {
#ifdef KC_BLUETOOTH_ENABLE
    /* A key release can be lost across a layer change or disconnect. Decay the
     * held-key counter so the beacon cannot get stuck forever. */
    if (held_keys && timer_elapsed32(last_key_event) > BATTERY_REPORT_KEY_STALE_MS) {
        held_keys = 0;
    }

    if (release_pending) {
        if (timer_elapsed32(release_timer) >= BATTERY_BEACON_RELEASE_DELAY) {
            bluetooth_send_consumer(BATTERY_BEACON_RELEASE);
            release_pending = false;
        }
        return;
    }

    if (!has_sample) return;
    if (get_transport() != TRANSPORT_BLUETOOTH) return;
    if (bluetooth_get_state() != BLUETOOTH_CONNECTED) return;
    if (held_keys) return;
    if (!last_activity || timer_elapsed32(last_activity) > BATTERY_BEACON_ACTIVITY_WINDOW) return;
    if (!last_key_event || timer_elapsed32(last_key_event) < BATTERY_BEACON_QUIET_TIME) return;

    uint8_t percent  = battery_report_percent();
    bool    charging = usb_power_connected();
    bool    due      = last_beacon == 0 || timer_elapsed32(last_beacon) >= BATTERY_BEACON_MIN_INTERVAL || percent != last_percent || charging != last_charging;

    if (due) battery_report_send_beacon();
#endif
}

bool battery_report_raw_hid_rx(uint8_t *data, uint8_t length) {
    if (length < 2 || data[0] != BATTERY_REPORT_RAW_HID_CMD) return false;
    if (data[1] != BATTERY_REPORT_SUB_GET) return true;

    uint8_t buf[RAW_EPSIZE] = {0};

    buf[BATTERY_REPORT_OFF_CMD]     = BATTERY_REPORT_RAW_HID_CMD;
    buf[BATTERY_REPORT_OFF_SUB]     = BATTERY_REPORT_SUB_STATE;
    buf[BATTERY_REPORT_OFF_VERSION] = BATTERY_REPORT_PROTOCOL_VERSION;
    buf[BATTERY_REPORT_OFF_PERCENT] = has_sample ? battery_report_percent() : BATTERY_REPORT_PERCENT_UNKNOWN;

    uint16_t voltage = battery_get_voltage();
    buf[BATTERY_REPORT_OFF_VOLTAGE]     = voltage & 0xFF;
    buf[BATTERY_REPORT_OFF_VOLTAGE + 1] = voltage >> 8;

    uint8_t flags = 0;
#ifdef KC_BLUETOOTH_ENABLE
    if (usb_power_connected()) flags |= BATTERY_REPORT_FLAG_USB_POWER;
    buf[BATTERY_REPORT_OFF_TRANSPORT] = (uint8_t)get_transport();
    buf[BATTERY_REPORT_OFF_BT_STATE]  = (uint8_t)bluetooth_get_state();
#endif
    if (has_sample) flags |= BATTERY_REPORT_FLAG_HAS_SAMPLE;
    if (battery_is_empty()) flags |= BATTERY_REPORT_FLAG_EMPTY;
    if (battery_is_critical_low()) flags |= BATTERY_REPORT_FLAG_CRITICAL;
    buf[BATTERY_REPORT_OFF_FLAGS] = flags;

    uint16_t age = has_sample ? (uint16_t)(timer_elapsed32(sample_time) / 1000) : 0xFFFF;
    buf[BATTERY_REPORT_OFF_AGE]     = age & 0xFF;
    buf[BATTERY_REPORT_OFF_AGE + 1] = age >> 8;

    uint16_t checksum = 0;
    for (uint8_t i = 1; i < RAW_EPSIZE - 2; i++) checksum += buf[i];
    buf[RAW_EPSIZE - 2] = checksum & 0xFF;
    buf[RAW_EPSIZE - 1] = checksum >> 8;

    raw_hid_send(buf, RAW_EPSIZE);
    return true;
}
