#include "battery_monitor.h"

#include <chrono>

#include "hid_device.h"
#include "log.h"

BatteryMonitor::BatteryMonitor(HWND notifyWindow, UINT notifyMessage)
    : notifyWindow_(notifyWindow), notifyMessage_(notifyMessage) {}

BatteryMonitor::~BatteryMonitor() {
    Stop();
}

void BatteryMonitor::Start() {
    stop_ = false;
    rawThread_ = std::thread(&BatteryMonitor::RawThread, this);
    beaconThread_ = std::thread(&BatteryMonitor::BeaconThread, this);
}

void BatteryMonitor::Stop() {
    if (stop_.exchange(true)) {
        return;
    }
    refreshCondition_.notify_all();
    if (rawThread_.joinable()) {
        rawThread_.join();
    }
    if (beaconThread_.joinable()) {
        beaconThread_.join();
    }
}

void BatteryMonitor::Refresh() {
    {
        std::lock_guard<std::mutex> lock(refreshMutex_);
        refreshRequested_ = true;
    }
    refreshCondition_.notify_all();
}

BatteryState BatteryMonitor::Snapshot() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return state_;
}

void BatteryMonitor::WaitForRefresh(int seconds) {
    std::unique_lock<std::mutex> lock(refreshMutex_);
    refreshCondition_.wait_for(lock, std::chrono::seconds(seconds), [this] {
        return stop_.load() || refreshRequested_;
    });
    refreshRequested_ = false;
}

void BatteryMonitor::NotifyUi() {
    if (notifyWindow_ != nullptr) {
        PostMessageW(notifyWindow_, notifyMessage_, 0, 0);
    }
}

void BatteryMonitor::Publish(const BatteryState& state) {
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_ = state;
    }
    NotifyUi();
}

void BatteryMonitor::RawThread() {
    while (!stop_.load()) {
        const auto device = FindRawHidDevice();
        if (device.has_value()) {
            const auto raw = QueryRawBattery(*device);
            if (raw.has_value() && raw->valid) {
                BatteryState state;
                state.has_sample = true;
                state.percent = raw->percent;
                state.voltageMv = raw->voltageMv;
                state.charging = (raw->flags & 0x01) != 0;
                state.transport = raw->transport;
                state.btState = raw->btState;
                state.ageSeconds = raw->ageSeconds == 0xFFFF ? -1 : raw->ageSeconds;
                state.source = L"USB";
                state.updatedMs = GetTickCount64();
                Publish(state);
            }
        } else {
            LogInfo(L"Raw HID device not present");
        }
        WaitForRefresh(device.has_value() ? 60 : 5);
    }
}

void BatteryMonitor::BeaconThread() {
    while (!stop_.load()) {
        const auto device = FindBluetoothConsumerDevice();
        if (!device.has_value()) {
            WaitForRefresh(2);
            continue;
        }

        HANDLE handle = CreateFileW(
            device->path.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED,
            nullptr);

        if (handle == INVALID_HANDLE_VALUE) {
            LogInfo(L"Beacon: CreateFile failed: " + std::to_wstring(GetLastError()));
            WaitForRefresh(2);
            continue;
        }

        LogInfo(device->bluetooth ? L"Beacon: listening on Bluetooth consumer"
                                  : L"Beacon: listening on consumer (non-Bluetooth)");

        while (!stop_.load()) {
            uint8_t buffer[64]{};
            const HidReadResult read = HidReadWithTimeout(handle, buffer, sizeof(buffer), 500);
            if (read.bytes > 0) {
                if (const auto beacon = ParseConsumerReport(buffer, read.bytes); beacon.has_value()) {
                    BatteryState state;
                    state.has_sample = true;
                    state.percent = beacon->percent;
                    state.charging = beacon->charging;
                    state.transport = 2;
                    state.btState = 3;
                    state.ageSeconds = 0;
                    state.source = L"Bluetooth";
                    state.updatedMs = GetTickCount64();

                    {
                        std::lock_guard<std::mutex> lock(stateMutex_);
                        if (state_.source == L"USB" && state_.voltageMv > 0 &&
                            GetTickCount64() - state_.updatedMs < 120000) {
                            state.voltageMv = state_.voltageMv;
                        }
                    }

                    Publish(state);
                    LogInfo(L"Beacon: " + std::to_wstring(state.percent) + L"%" +
                            (state.charging ? L" charging" : L""));
                }
            } else if (read.error != ERROR_TIMEOUT) {
                LogInfo(L"Beacon: read error " + std::to_wstring(read.error));
                break;
            }
        }

        CloseHandle(handle);
        WaitForRefresh(2);
    }
}
