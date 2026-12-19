#pragma once

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

struct BatteryState {
    bool has_sample = false;
    int percent = -1;
    int voltageMv = 0;
    bool charging = false;
    int transport = 0;
    int btState = 0;
    int ageSeconds = -1;
    std::wstring source;
    ULONGLONG updatedMs = 0;
};

constexpr UINT WM_APP_BATTERY_UPDATE = WM_APP + 1;

class BatteryMonitor {
public:
    BatteryMonitor(HWND notifyWindow, UINT notifyMessage);
    ~BatteryMonitor();

    BatteryMonitor(const BatteryMonitor&) = delete;
    BatteryMonitor& operator=(const BatteryMonitor&) = delete;

    void Start();
    void Stop();
    void Refresh();
    BatteryState Snapshot() const;

private:
    void RawThread();
    void BeaconThread();
    void WaitForRefresh(int seconds);
    void Publish(const BatteryState& state);
    void NotifyUi();

    HWND notifyWindow_ = nullptr;
    UINT notifyMessage_ = 0;

    mutable std::mutex stateMutex_;
    BatteryState state_;

    std::atomic<bool> stop_{false};
    bool refreshRequested_ = false;
    std::mutex refreshMutex_;
    std::condition_variable refreshCondition_;

    std::thread rawThread_;
    std::thread beaconThread_;
};
