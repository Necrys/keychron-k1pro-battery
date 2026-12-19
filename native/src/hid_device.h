#pragma once

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct HidDeviceInfo {
    std::wstring path;
    unsigned short vendorId = 0;
    unsigned short productId = 0;
    unsigned short usagePage = 0;
    unsigned short usage = 0;
    bool bluetooth = false;
    bool rawHid = false;
};

struct RawBatteryState {
    bool valid = false;
    uint8_t version = 0;
    uint8_t percent = 0xFF;
    uint16_t voltageMv = 0;
    uint8_t flags = 0;
    uint8_t transport = 0;
    uint8_t btState = 0;
    uint16_t ageSeconds = 0xFFFF;
};

struct BeaconReading {
    int percent = -1;
    bool charging = false;
};

struct HidReadResult {
    DWORD bytes = 0;
    DWORD error = 0;
};

std::vector<HidDeviceInfo> EnumerateKeychronHidDevices();
std::optional<HidDeviceInfo> FindRawHidDevice();
std::optional<HidDeviceInfo> FindBluetoothConsumerDevice();
std::optional<RawBatteryState> QueryRawBattery(const HidDeviceInfo& device, DWORD timeoutMs = 800);
std::optional<BeaconReading> ParseConsumerReport(const uint8_t* data, DWORD length);

bool HidWriteWithTimeout(HANDLE handle, const void* data, DWORD length, DWORD timeoutMs);
HidReadResult HidReadWithTimeout(HANDLE handle, void* buffer, DWORD length, DWORD timeoutMs);
