#include "hid_device.h"

#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>

#include <algorithm>
#include <cwctype>
#include <cstring>
#include <vector>

#include "log.h"

namespace {

constexpr unsigned short kKeychronVendorId = 0x3434;
constexpr unsigned short kKeychronProductId = 0x0210;
constexpr unsigned short kRawUsagePage = 0xFF60;
constexpr unsigned short kRawUsage = 0x61;
constexpr unsigned short kConsumerUsagePage = 0x0C;
constexpr unsigned short kConsumerUsage = 0x01;

bool WideContainsNoCase(const std::wstring& haystack, const wchar_t* needle) {
    if (needle == nullptr || *needle == L'\0') {
        return false;
    }
    const size_t needleLength = wcslen(needle);
    if (haystack.size() < needleLength) {
        return false;
    }
    for (size_t i = 0; i + needleLength <= haystack.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needleLength; ++j) {
            if (towlower(haystack[i + j]) != towlower(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

}  // namespace

std::vector<HidDeviceInfo> EnumerateKeychronHidDevices() {
    std::vector<HidDeviceInfo> result;
    GUID hidGuid{};
    HidD_GetHidGuid(&hidGuid);

    HDEVINFO deviceInfo = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (deviceInfo == INVALID_HANDLE_VALUE) {
        LogInfo(L"SetupDiGetClassDevs failed");
        return result;
    }

    for (DWORD index = 0;; ++index) {
        SP_DEVICE_INTERFACE_DATA interfaceData{};
        interfaceData.cbSize = sizeof(interfaceData);
        if (!SetupDiEnumDeviceInterfaces(deviceInfo, nullptr, &hidGuid, index, &interfaceData)) {
            break;
        }

        DWORD required = 0;
        SetupDiGetDeviceInterfaceDetailW(deviceInfo, &interfaceData, nullptr, 0, &required, nullptr);
        if (required == 0) {
            continue;
        }

        std::vector<BYTE> buffer(required);
        auto* detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(buffer.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(deviceInfo, &interfaceData, detail, required, &required, nullptr)) {
            continue;
        }

        const std::wstring path = detail->DevicePath;
        HANDLE handle = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            continue;
        }

        HIDD_ATTRIBUTES attributes{};
        attributes.Size = sizeof(attributes);
        if (!HidD_GetAttributes(handle, &attributes) ||
            attributes.VendorID != kKeychronVendorId ||
            attributes.ProductID != kKeychronProductId) {
            CloseHandle(handle);
            continue;
        }

        PHIDP_PREPARSED_DATA preparsed = nullptr;
        HIDP_CAPS caps{};
        if (!HidD_GetPreparsedData(handle, &preparsed)) {
            CloseHandle(handle);
            continue;
        }
        HidP_GetCaps(preparsed, &caps);
        HidD_FreePreparsedData(preparsed);
        CloseHandle(handle);

        HidDeviceInfo info;
        info.path = path;
        info.vendorId = attributes.VendorID;
        info.productId = attributes.ProductID;
        info.usagePage = caps.UsagePage;
        info.usage = caps.Usage;
        info.bluetooth = WideContainsNoCase(path, L"00001124-0000-1000-8000-00805f9b34fb");
        info.rawHid = (caps.UsagePage == kRawUsagePage && caps.Usage == kRawUsage);
        result.push_back(std::move(info));
    }

    SetupDiDestroyDeviceInfoList(deviceInfo);
    return result;
}

std::optional<HidDeviceInfo> FindRawHidDevice() {
    for (const auto& device : EnumerateKeychronHidDevices()) {
        if (device.rawHid) {
            return device;
        }
    }
    return std::nullopt;
}

std::optional<HidDeviceInfo> FindBluetoothConsumerDevice() {
    std::optional<HidDeviceInfo> fallback;
    for (const auto& device : EnumerateKeychronHidDevices()) {
        if (device.usagePage != kConsumerUsagePage || device.usage != kConsumerUsage) {
            continue;
        }
        if (device.bluetooth) {
            return device;
        }
        if (!fallback.has_value()) {
            fallback = device;
        }
    }
    return fallback;
}

bool HidWriteWithTimeout(HANDLE handle, const void* data, DWORD length, DWORD timeoutMs) {
    OVERLAPPED overlapped{};
    overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (overlapped.hEvent == nullptr) {
        return false;
    }

    BOOL ok = WriteFile(handle, data, length, nullptr, &overlapped);
    if (!ok) {
        const DWORD error = GetLastError();
        if (error != ERROR_IO_PENDING) {
            CloseHandle(overlapped.hEvent);
            SetLastError(error);
            return false;
        }

        const DWORD wait = WaitForSingleObject(overlapped.hEvent, timeoutMs);
        if (wait != WAIT_OBJECT_0) {
            CancelIoEx(handle, &overlapped);
            WaitForSingleObject(overlapped.hEvent, 2000);
            CloseHandle(overlapped.hEvent);
            SetLastError(ERROR_TIMEOUT);
            return false;
        }

        DWORD written = 0;
        if (!GetOverlappedResult(handle, &overlapped, &written, FALSE)) {
            const DWORD resultError = GetLastError();
            CloseHandle(overlapped.hEvent);
            SetLastError(resultError);
            return false;
        }
    }

    CloseHandle(overlapped.hEvent);
    return true;
}

HidReadResult HidReadWithTimeout(HANDLE handle, void* buffer, DWORD length, DWORD timeoutMs) {
    HidReadResult result{};
    OVERLAPPED overlapped{};
    overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (overlapped.hEvent == nullptr) {
        result.error = GetLastError();
        return result;
    }

    BOOL ok = ReadFile(handle, buffer, length, nullptr, &overlapped);
    if (!ok) {
        const DWORD error = GetLastError();
        if (error != ERROR_IO_PENDING) {
            result.error = error;
            CloseHandle(overlapped.hEvent);
            return result;
        }

        const DWORD wait = WaitForSingleObject(overlapped.hEvent, timeoutMs);
        if (wait != WAIT_OBJECT_0) {
            CancelIoEx(handle, &overlapped);
            WaitForSingleObject(overlapped.hEvent, 2000);
            CloseHandle(overlapped.hEvent);
            result.error = (wait == WAIT_TIMEOUT) ? ERROR_TIMEOUT : GetLastError();
            return result;
        }
    }

    DWORD bytesRead = 0;
    if (GetOverlappedResult(handle, &overlapped, &bytesRead, FALSE)) {
        result.bytes = bytesRead;
    } else {
        result.error = GetLastError();
    }

    CloseHandle(overlapped.hEvent);
    return result;
}

std::optional<RawBatteryState> QueryRawBattery(const HidDeviceInfo& device, DWORD timeoutMs) {
    HANDLE handle = CreateFileW(
        device.path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED,
        nullptr);

    if (handle == INVALID_HANDLE_VALUE) {
        LogInfo(L"QueryRawBattery: CreateFile failed: " + std::to_wstring(GetLastError()));
        return std::nullopt;
    }

    HidD_FlushQueue(handle);

    uint8_t payload[32]{};
    payload[0] = 0xAC;
    payload[1] = 0x01;

    uint8_t response[64]{};
    DWORD responseLength = 0;
    bool received = false;

    if (HidWriteWithTimeout(handle, payload, sizeof(payload), timeoutMs)) {
        const HidReadResult read = HidReadWithTimeout(handle, response, sizeof(response), timeoutMs);
        if (read.bytes > 0) {
            responseLength = read.bytes;
            received = true;
        }
    }

    if (!received) {
        uint8_t payloadWithReportId[33]{};
        payloadWithReportId[0] = 0x00;
        payloadWithReportId[1] = 0xAC;
        payloadWithReportId[2] = 0x01;
        if (HidWriteWithTimeout(handle, payloadWithReportId, sizeof(payloadWithReportId), timeoutMs)) {
            const HidReadResult read = HidReadWithTimeout(handle, response, sizeof(response), timeoutMs);
            if (read.bytes > 0) {
                responseLength = read.bytes;
                received = true;
            }
        }
    }

    CloseHandle(handle);

    if (!received) {
        LogInfo(L"QueryRawBattery: no response");
        return std::nullopt;
    }

    const uint8_t* data = response;
    DWORD length = responseLength;
    if (length >= 2 && data[0] == 0x00 && data[1] == 0xAC) {
        ++data;
        --length;
    }
    if (length < 12 || data[0] != 0xAC || data[1] != 0x81) {
        LogInfo(L"QueryRawBattery: unexpected header");
        return std::nullopt;
    }

    RawBatteryState state;
    state.version = data[2];
    state.percent = data[3];
    state.voltageMv = static_cast<uint16_t>(data[4] | (data[5] << 8));
    state.flags = data[6];
    state.transport = data[7];
    state.btState = data[8];
    state.ageSeconds = static_cast<uint16_t>(data[10] | (data[11] << 8));
    state.valid = (state.flags & 0x02) != 0 && state.percent <= 100;

    LogInfo(L"QueryRawBattery: percent=" + std::to_wstring(state.percent) +
            L" mV=" + std::to_wstring(state.voltageMv) +
            L" flags=" + std::to_wstring(state.flags) +
            L" transport=" + std::to_wstring(state.transport));
    return state;
}

std::optional<BeaconReading> ParseConsumerReport(const uint8_t* data, DWORD length) {
    if (data == nullptr || length < 6) {
        return std::nullopt;
    }

    auto parse = [](const uint8_t* usages) -> std::optional<BeaconReading> {
        for (int i = 0; i < 3; ++i) {
            const uint16_t usage = static_cast<uint16_t>(usages[i * 2] | (usages[i * 2 + 1] << 8));
            if (usage >= 0x0300 && usage <= 0x0364) {
                return BeaconReading{static_cast<int>(usage - 0x0300), false};
            }
            if (usage >= 0x0380 && usage <= 0x03E4) {
                return BeaconReading{static_cast<int>(usage - 0x0380), true};
            }
        }
        return std::nullopt;
    };

    if (length >= 7) {
        if (auto reading = parse(data + 1)) {
            return reading;
        }
    }
    if (length >= 6) {
        if (auto reading = parse(data)) {
            return reading;
        }
    }
    return std::nullopt;
}
