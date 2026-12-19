#include <windows.h>
#include <shellapi.h>

#include <cwchar>
#include <iterator>
#include <string>

#include "battery_monitor.h"
#include "hid_device.h"
#include "log.h"

namespace {

constexpr wchar_t kWindowClass[] = L"KeychronBatteryNativeWindow";
constexpr UINT_PTR kUiTimer = 1;
constexpr UINT kTrayId = 1;
constexpr UINT WM_APP_TRAY = WM_APP + 2;

constexpr int kMenuRefresh = 1001;
constexpr int kMenuAutostart = 1002;
constexpr int kMenuOpenLog = 1003;
constexpr int kMenuQuit = 1004;
constexpr int kMenuShowStatus = 1005;

constexpr int kNotifyThreshold = 10;
constexpr int kNotifyResetThreshold = 15;

HINSTANCE g_instance = nullptr;
BatteryMonitor* g_monitor = nullptr;
NOTIFYICONDATAW g_nid{};
bool g_trayOk = false;
HICON g_defaultIcon = nullptr;
HFONT g_fontPercent = nullptr;
HFONT g_fontStatus = nullptr;
int g_dpi = 96;
bool g_dragging = false;
POINT g_dragOffset{};
BatteryState g_lastState{};
bool g_lowBatteryNotified = false;
UINT g_taskbarCreatedMessage = 0;
ULONGLONG g_lastTopmostRefresh = 0;

int Scale(int value) {
    return MulDiv(value, g_dpi, 96);
}

int GetSystemDpi() {
    using GetDpiForSystemFn = UINT(WINAPI*)();
    const auto user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != nullptr) {
        const auto getDpiForSystem = reinterpret_cast<GetDpiForSystemFn>(
            GetProcAddress(user32, "GetDpiForSystem"));
        if (getDpiForSystem != nullptr) {
            const UINT dpi = getDpiForSystem();
            if (dpi != 0) {
                return static_cast<int>(dpi);
            }
        }
    }
    HDC dc = GetDC(nullptr);
    const int dpi = dc != nullptr ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc != nullptr) {
        ReleaseDC(nullptr, dc);
    }
    return dpi > 0 ? dpi : 96;
}

void DestroyIconSafe(HICON icon) {
    if (icon != nullptr && icon != g_defaultIcon) {
        DestroyIcon(icon);
    }
}

std::wstring FormatStateText(const BatteryState& state) {
    if (!state.has_sample || state.percent < 0) {
        if (state.source == L"USB") {
            return L"Keychron K1 Pro: no battery sample";
        }
        return L"Keychron K1 Pro: waiting for data";
    }

    std::wstring text = L"Keychron K1 Pro: " + std::to_wstring(state.percent) + L"%";
    if (state.charging) {
        text += L" charging";
    }
    if (state.source == L"USB") {
        text += L" (USB)";
    } else if (state.source == L"Bluetooth") {
        text += L" (Bluetooth)";
    }
    if (state.ageSeconds > 90 && !state.charging) {
        text += L", " + std::to_wstring(state.ageSeconds / 60) + L" min old";
    }
    return text;
}

COLORREF BatteryColor(int percent) {
    if (percent < 0) {
        return RGB(158, 158, 158);
    }
    if (percent <= 15) {
        return RGB(234, 67, 53);
    }
    if (percent <= 35) {
        return RGB(242, 153, 0);
    }
    return RGB(52, 168, 83);
}

HICON CreateBatteryIcon(int percent, bool charging) {
    constexpr int kSize = 32;
    BITMAPINFO bitmapInfo{};
    bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmapInfo.bmiHeader.biWidth = kSize;
    bitmapInfo.bmiHeader.biHeight = -kSize;
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 32;
    bitmapInfo.bmiHeader.biCompression = BI_RGB;

    void* pixels = nullptr;
    HBITMAP colorBitmap = CreateDIBSection(nullptr, &bitmapInfo, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (colorBitmap == nullptr) {
        return g_defaultIcon;
    }

    HDC dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr) {
        DeleteObject(colorBitmap);
        return g_defaultIcon;
    }

    HGDIOBJ oldBitmap = SelectObject(dc, colorBitmap);

    RECT background{0, 0, kSize, kSize};
    HBRUSH backgroundBrush = CreateSolidBrush(RGB(32, 33, 36));
    FillRect(dc, &background, backgroundBrush);
    DeleteObject(backgroundBrush);

    const COLORREF fillColor = BatteryColor(percent);
    HPEN outlinePen = CreatePen(PS_SOLID, 2, RGB(230, 230, 230));
    HGDIOBJ oldPen = SelectObject(dc, outlinePen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, 4, 8, 25, 25);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(outlinePen);

    HBRUSH nubBrush = CreateSolidBrush(RGB(230, 230, 230));
    RECT nub{25, 12, 28, 21};
    FillRect(dc, &nub, nubBrush);
    DeleteObject(nubBrush);

    if (percent > 0) {
        const int clamped = percent > 100 ? 100 : percent;
        HBRUSH fillBrush = CreateSolidBrush(fillColor);
        RECT fill{6, 10, 6 + (18 * clamped) / 100, 23};
        FillRect(dc, &fill, fillBrush);
        DeleteObject(fillBrush);
    }

    if (charging) {
        POINT bolt[] = {{16, 3}, {10, 15}, {14, 15}, {12, 28}, {22, 13}, {17, 13}, {20, 3}};
        HBRUSH boltBrush = CreateSolidBrush(RGB(138, 180, 248));
        HPEN boltPen = CreatePen(PS_SOLID, 1, RGB(138, 180, 248));
        HGDIOBJ oldBoltBrush = SelectObject(dc, boltBrush);
        HGDIOBJ oldBoltPen = SelectObject(dc, boltPen);
        Polygon(dc, bolt, static_cast<int>(std::size(bolt)));
        SelectObject(dc, oldBoltBrush);
        SelectObject(dc, oldBoltPen);
        DeleteObject(boltBrush);
        DeleteObject(boltPen);
    }

    if (pixels != nullptr) {
        auto* bytes = static_cast<uint8_t*>(pixels);
        for (int i = 0; i < kSize * kSize; ++i) {
            bytes[i * 4 + 3] = 255;
        }
    }

    SelectObject(dc, oldBitmap);
    DeleteDC(dc);

    HBITMAP maskBitmap = CreateBitmap(kSize, kSize, 1, 1, nullptr);
    ICONINFO iconInfo{};
    iconInfo.fIcon = TRUE;
    iconInfo.hbmMask = maskBitmap;
    iconInfo.hbmColor = colorBitmap;
    HICON icon = CreateIconIndirect(&iconInfo);
    DeleteObject(maskBitmap);
    DeleteObject(colorBitmap);
    return icon != nullptr ? icon : g_defaultIcon;
}

bool AddTrayIcon(HWND hwnd) {
    if (g_trayOk) {
        return true;
    }

    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = kTrayId;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon = CreateBatteryIcon(-1, false);
    wcscpy_s(g_nid.szTip, L"Keychron K1 Pro: starting...");

    if (Shell_NotifyIconW(NIM_ADD, &g_nid)) {
        g_trayOk = true;
        LogInfo(L"Tray icon registered");
    } else {
        g_trayOk = false;
        DestroyIconSafe(g_nid.hIcon);
        g_nid.hIcon = nullptr;
        LogInfo(L"Shell_NotifyIcon(NIM_ADD) failed: " + std::to_wstring(GetLastError()));
    }
    return g_trayOk;
}

void RemoveTrayIcon() {
    if (g_trayOk) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_trayOk = false;
    }
    DestroyIconSafe(g_nid.hIcon);
    g_nid.hIcon = nullptr;
}

void UpdateTray(const BatteryState& state) {
    if (!g_trayOk) {
        return;
    }

    HICON icon = CreateBatteryIcon(state.has_sample ? state.percent : -1, state.charging);
    const std::wstring tooltip = FormatStateText(state);
    HICON previous = g_nid.hIcon;
    g_nid.uFlags = NIF_ICON | NIF_TIP;
    g_nid.hIcon = icon;
    wcsncpy_s(g_nid.szTip, tooltip.c_str(), _TRUNCATE);
    if (!Shell_NotifyIconW(NIM_MODIFY, &g_nid)) {
        g_trayOk = false;
        g_nid.hIcon = previous;
        DestroyIconSafe(icon);
        LogInfo(L"Shell_NotifyIcon(NIM_MODIFY) failed");
        return;
    }
    DestroyIconSafe(previous);
}

void NotifyUser(HWND hwnd, const std::wstring& message) {
    MessageBeep(MB_ICONWARNING);
    if (g_trayOk) {
        NOTIFYICONDATAW notification = g_nid;
        notification.uFlags = NIF_INFO;
        notification.dwInfoFlags = NIIF_WARNING;
        wcscpy_s(notification.szInfoTitle, L"Keychron K1 Pro");
        wcsncpy_s(notification.szInfo, message.c_str(), _TRUNCATE);
        if (Shell_NotifyIconW(NIM_MODIFY, &notification)) {
            return;
        }
    }
    MessageBoxW(hwnd, message.c_str(), L"Keychron K1 Pro",
                MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
}

void MaybeNotifyLowBattery(HWND hwnd, const BatteryState& state) {
    if (!state.has_sample || state.percent < 0) {
        return;
    }
    if (state.charging || state.percent >= kNotifyResetThreshold) {
        g_lowBatteryNotified = false;
        return;
    }
    if (state.percent < kNotifyThreshold && !g_lowBatteryNotified) {
        g_lowBatteryNotified = true;
        NotifyUser(hwnd, L"Keyboard battery low: " + std::to_wstring(state.percent) +
                         L"% remaining. Please charge it.");
    }
}

bool IsAutostartEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }

    wchar_t value[MAX_PATH * 2]{};
    DWORD size = sizeof(value);
    DWORD type = 0;
    bool enabled = false;
    if (RegQueryValueExW(key, L"KeychronBattery", nullptr, &type,
                         reinterpret_cast<LPBYTE>(value), &size) == ERROR_SUCCESS &&
        type == REG_SZ) {
        wchar_t exe[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        enabled = _wcsicmp(value, exe) == 0;
    }
    RegCloseKey(key);
    return enabled;
}

void SetAutostart(bool enable) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                        0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        LogInfo(L"SetAutostart: cannot open Run key");
        return;
    }

    if (enable) {
        wchar_t exe[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        const DWORD bytes = static_cast<DWORD>((wcslen(exe) + 1) * sizeof(wchar_t));
        RegSetValueExW(key, L"KeychronBattery", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(exe), bytes);
        LogInfo(L"Autostart enabled");
    } else {
        RegDeleteValueW(key, L"KeychronBattery");
        LogInfo(L"Autostart disabled");
    }
    RegCloseKey(key);
}

void OpenLogFolder() {
    std::wstring directory = GetLogDirectory();
    if (directory.empty()) {
        directory = L".";
    }
    ShellExecuteW(nullptr, L"open", directory.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void ShowStatusWindow(HWND hwnd, bool show) {
    if (show) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        InvalidateRect(hwnd, nullptr, TRUE);
        SetForegroundWindow(hwnd);
    } else {
        ShowWindow(hwnd, SW_HIDE);
    }
}

void ShowContextMenu(HWND hwnd) {
    const BatteryState state = g_monitor != nullptr ? g_monitor->Snapshot() : BatteryState{};
    const std::wstring status = FormatStateText(state);
    const bool statusVisible = IsWindowVisible(hwnd) != FALSE;

    HMENU menu = CreatePopupMenu();
    if (menu == nullptr) {
        return;
    }

    AppendMenuW(menu, MF_STRING | MF_DISABLED, 0, status.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuShowStatus,
                statusVisible ? L"Hide status" : L"Show status");
    AppendMenuW(menu, MF_STRING, kMenuRefresh, L"Refresh now");
    AppendMenuW(menu, MF_STRING | (IsAutostartEnabled() ? MF_CHECKED : MF_UNCHECKED),
                kMenuAutostart, L"Start with Windows");
    AppendMenuW(menu, MF_STRING, kMenuOpenLog, L"Open log folder");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuQuit, L"Quit");

    POINT cursor{};
    GetCursorPos(&cursor);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_BOTTOMALIGN | TPM_RIGHTBUTTON,
                   cursor.x, cursor.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void PaintWindow(HWND hwnd) {
    PAINTSTRUCT paint{};
    HDC windowDc = BeginPaint(hwnd, &paint);
    if (windowDc == nullptr) {
        return;
    }

    RECT client{};
    GetClientRect(hwnd, &client);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        EndPaint(hwnd, &paint);
        return;
    }

    HDC memoryDc = CreateCompatibleDC(windowDc);
    HBITMAP bitmap = CreateCompatibleBitmap(windowDc, width, height);
    HGDIOBJ oldBitmap = SelectObject(memoryDc, bitmap);

    HBRUSH background = CreateSolidBrush(RGB(248, 249, 250));
    FillRect(memoryDc, &client, background);
    DeleteObject(background);

    HPEN borderPen = CreatePen(PS_SOLID, 1, RGB(218, 220, 224));
    HGDIOBJ oldPen = SelectObject(memoryDc, borderPen);
    HGDIOBJ oldBrush = SelectObject(memoryDc, GetStockObject(NULL_BRUSH));
    Rectangle(memoryDc, 0, 0, width, height);
    SelectObject(memoryDc, oldBrush);
    SelectObject(memoryDc, oldPen);
    DeleteObject(borderPen);

    const BatteryState& state = g_lastState;
    const int percent = state.has_sample ? state.percent : -1;
    const COLORREF color = BatteryColor(percent);

    const int bodyLeft = Scale(10);
    const int bodyTop = Scale(14);
    const int bodyRight = Scale(64);
    const int bodyBottom = Scale(42);

    HPEN batteryPen = CreatePen(PS_SOLID, Scale(2), RGB(95, 99, 104));
    oldPen = SelectObject(memoryDc, batteryPen);
    oldBrush = SelectObject(memoryDc, GetStockObject(NULL_BRUSH));
    Rectangle(memoryDc, bodyLeft, bodyTop, bodyRight, bodyBottom);
    SelectObject(memoryDc, oldBrush);
    SelectObject(memoryDc, oldPen);
    DeleteObject(batteryPen);

    HBRUSH nubBrush = CreateSolidBrush(RGB(95, 99, 104));
    RECT nub{bodyRight, bodyTop + Scale(8), bodyRight + Scale(5), bodyBottom - Scale(8)};
    FillRect(memoryDc, &nub, nubBrush);
    DeleteObject(nubBrush);

    if (percent > 0) {
        const int clamped = percent > 100 ? 100 : percent;
        const int fillLeft = bodyLeft + Scale(2);
        const int fillTop = bodyTop + Scale(2);
        const int fillRight = fillLeft + ((bodyRight - bodyLeft - Scale(4)) * clamped) / 100;
        const int fillBottom = bodyBottom - Scale(2);
        HBRUSH fillBrush = CreateSolidBrush(color);
        RECT fill{fillLeft, fillTop, fillRight, fillBottom};
        FillRect(memoryDc, &fill, fillBrush);
        DeleteObject(fillBrush);
    }

    if (state.charging) {
        POINT bolt[] = {
            {Scale(34), Scale(4)}, {Scale(23), Scale(22)}, {Scale(31), Scale(22)},
            {Scale(26), Scale(52)}, {Scale(46), Scale(24)}, {Scale(37), Scale(24)},
            {Scale(42), Scale(4)},
        };
        HBRUSH boltBrush = CreateSolidBrush(RGB(138, 180, 248));
        HPEN boltPen = CreatePen(PS_SOLID, 1, RGB(138, 180, 248));
        oldBrush = SelectObject(memoryDc, boltBrush);
        oldPen = SelectObject(memoryDc, boltPen);
        Polygon(memoryDc, bolt, static_cast<int>(std::size(bolt)));
        SelectObject(memoryDc, oldBrush);
        SelectObject(memoryDc, oldPen);
        DeleteObject(boltBrush);
        DeleteObject(boltPen);
    }

    SetBkMode(memoryDc, TRANSPARENT);
    SetTextColor(memoryDc, color);

    std::wstring percentText = percent >= 0 ? std::to_wstring(percent) + L"%" : L"--%";
    HFONT oldFont = static_cast<HFONT>(SelectObject(memoryDc, g_fontPercent));
    RECT percentRect{Scale(78), Scale(6), width - Scale(8), Scale(36)};
    DrawTextW(memoryDc, percentText.c_str(), -1, &percentRect,
              DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);

    std::wstring statusText;
    if (!state.has_sample || state.percent < 0) {
        statusText = state.source == L"USB" ? L"no sample" : L"type to update";
    } else {
        if (state.charging) {
            statusText += L"charging";
        } else {
            statusText += L"discharging";
        }
        if (state.source == L"USB") {
            statusText += L" / USB";
        } else if (state.source == L"Bluetooth") {
            statusText += L" / BT";
        }
        if (state.voltageMv > 0 && state.source == L"USB") {
            statusText += L" / " + std::to_wstring(state.voltageMv) + L" mV";
        }
    }

    SelectObject(memoryDc, g_fontStatus);
    SetTextColor(memoryDc, RGB(95, 99, 104));
    RECT statusRect{Scale(78), Scale(38), width - Scale(8), Scale(58)};
    DrawTextW(memoryDc, statusText.c_str(), -1, &statusRect,
              DT_LEFT | DT_SINGLELINE | DT_TOP | DT_NOPREFIX);
    SelectObject(memoryDc, oldFont);

    BitBlt(windowDc, 0, 0, width, height, memoryDc, 0, 0, SRCCOPY);

    SelectObject(memoryDc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(memoryDc);
    EndPaint(hwnd, &paint);
}

void RefreshUi(HWND hwnd, bool force) {
    if (g_monitor == nullptr) {
        return;
    }

    BatteryState state = g_monitor->Snapshot();
    const ULONGLONG now = GetTickCount64();
    if (state.has_sample) {
        const int elapsed = state.updatedMs != 0 ? static_cast<int>((now - state.updatedMs) / 1000) : 0;
        const int baseAge = state.ageSeconds > 0 ? state.ageSeconds : 0;
        state.ageSeconds = baseAge + elapsed;
    }

    const bool changed =
        force ||
        state.has_sample != g_lastState.has_sample ||
        state.percent != g_lastState.percent ||
        state.charging != g_lastState.charging ||
        state.source != g_lastState.source ||
        state.ageSeconds / 60 != g_lastState.ageSeconds / 60;

    g_lastState = state;
    if (!changed) {
        return;
    }

    InvalidateRect(hwnd, nullptr, FALSE);
    UpdateTray(state);
    MaybeNotifyLowBattery(hwnd, state);
}

void CreateUiFonts() {
    g_fontPercent = CreateFontW(
        -MulDiv(20, g_dpi, 96), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fontStatus = CreateFontW(
        -MulDiv(9, g_dpi, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    if (g_fontPercent == nullptr) {
        g_fontPercent = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    }
    if (g_fontStatus == nullptr) {
        g_fontStatus = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    }
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (g_taskbarCreatedMessage != 0 && message == g_taskbarCreatedMessage) {
        g_trayOk = false;
        AddTrayIcon(hwnd);
        UpdateTray(g_lastState);
        return 0;
    }

    switch (message) {
        case WM_PAINT:
            PaintWindow(hwnd);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_TIMER:
            if (wParam == kUiTimer) {
                RefreshUi(hwnd, false);
                const ULONGLONG now = GetTickCount64();
                if (IsWindowVisible(hwnd) && now - g_lastTopmostRefresh > 2000) {
                    g_lastTopmostRefresh = now;
                    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
            }
            return 0;

        case WM_APP_BATTERY_UPDATE:
            RefreshUi(hwnd, true);
            return 0;

        case WM_APP_TRAY: {
            const UINT event = LOWORD(lParam);
            if (event == WM_LBUTTONUP) {
                RefreshUi(hwnd, true);
                ShowStatusWindow(hwnd, !IsWindowVisible(hwnd));
            } else if (event == WM_LBUTTONDBLCLK) {
                if (g_monitor != nullptr) {
                    g_monitor->Refresh();
                }
            } else if (event == WM_RBUTTONUP || event == WM_CONTEXTMENU) {
                ShowContextMenu(hwnd);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            g_dragging = true;
            SetCapture(hwnd);
            POINT cursor{};
            GetCursorPos(&cursor);
            RECT windowRect{};
            GetWindowRect(hwnd, &windowRect);
            g_dragOffset.x = cursor.x - windowRect.left;
            g_dragOffset.y = cursor.y - windowRect.top;
            return 0;
        }

        case WM_MOUSEMOVE:
            if (g_dragging) {
                POINT cursor{};
                GetCursorPos(&cursor);
                SetWindowPos(hwnd, HWND_TOPMOST, cursor.x - g_dragOffset.x,
                             cursor.y - g_dragOffset.y, 0, 0,
                             SWP_NOSIZE | SWP_NOACTIVATE);
            }
            return 0;

        case WM_LBUTTONUP:
            if (g_dragging) {
                g_dragging = false;
                ReleaseCapture();
            }
            return 0;

        case WM_LBUTTONDBLCLK:
            if (g_monitor != nullptr) {
                g_monitor->Refresh();
            }
            return 0;

        case WM_RBUTTONUP:
            ShowContextMenu(hwnd);
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case kMenuShowStatus:
                    ShowStatusWindow(hwnd, !IsWindowVisible(hwnd));
                    break;
                case kMenuRefresh:
                    if (g_monitor != nullptr) {
                        g_monitor->Refresh();
                        if (!FindRawHidDevice().has_value()) {
                            NotifyUser(hwnd, L"Type on the keyboard to send a fresh Bluetooth reading.");
                        }
                    }
                    break;
                case kMenuAutostart:
                    SetAutostart(!IsAutostartEnabled());
                    break;
                case kMenuOpenLog:
                    OpenLogFolder();
                    break;
                case kMenuQuit:
                    DestroyWindow(hwnd);
                    break;
                default:
                    break;
            }
            return 0;

        case WM_CLOSE:
            ShowWindow(hwnd, SW_HIDE);
            return 0;

        case WM_DESTROY: {
            KillTimer(hwnd, kUiTimer);
            if (g_monitor != nullptr) {
                g_monitor->Stop();
                delete g_monitor;
                g_monitor = nullptr;
            }
            RemoveTrayIcon();
            const HFONT stockFont = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
            if (g_fontPercent != nullptr && g_fontPercent != stockFont) {
                DeleteObject(g_fontPercent);
            }
            if (g_fontStatus != nullptr && g_fontStatus != stockFont) {
                DeleteObject(g_fontStatus);
            }
            g_fontPercent = nullptr;
            g_fontStatus = nullptr;
            PostQuitMessage(0);
            return 0;
        }

        default:
            break;
    }

    return DefWindowProcW(hwnd, message, wParam, lParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int) {
    HANDLE instanceMutex = CreateMutexW(nullptr, TRUE, L"KeychronK1ProBatteryNative");
    if (instanceMutex != nullptr && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(instanceMutex);
        return 0;
    }

    const bool showAtStartup = commandLine != nullptr && wcsstr(commandLine, L"--show") != nullptr;
    g_instance = instance;
    SetProcessDPIAware();
    g_dpi = GetSystemDpi();
    g_defaultIcon = LoadIconW(nullptr, IDI_APPLICATION);

    LogInit();
    g_taskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = kWindowClass;

    if (RegisterClassExW(&windowClass) == 0) {
        LogInfo(L"RegisterClassExW failed: " + std::to_wstring(GetLastError()));
        return 1;
    }

    const int width = Scale(180);
    const int height = Scale(64);

    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const int x = workArea.right - width - Scale(16);
    const int y = workArea.bottom - height - Scale(16);

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kWindowClass,
        L"Keychron K1 Pro Battery",
        WS_POPUP,
        x, y, width, height,
        nullptr, nullptr, instance, nullptr);

    if (hwnd == nullptr) {
        LogInfo(L"CreateWindowExW failed: " + std::to_wstring(GetLastError()));
        return 1;
    }

    CreateUiFonts();
    AddTrayIcon(hwnd);

    g_monitor = new BatteryMonitor(hwnd, WM_APP_BATTERY_UPDATE);
    g_monitor->Start();

    SetTimer(hwnd, kUiTimer, 500, nullptr);
    RefreshUi(hwnd, true);

    if (showAtStartup) {
        ShowStatusWindow(hwnd, true);
    }

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    return static_cast<int>(message.wParam);
}
