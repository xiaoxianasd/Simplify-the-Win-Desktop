#include "win_compat.h"

#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>

namespace deskdrawer {

namespace {

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif

#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

#ifndef DWMSBT_NONE
#define DWMSBT_NONE 1
#endif

#ifndef DWMSBT_TRANSIENTWINDOW
#define DWMSBT_TRANSIENTWINDOW 3
#endif

// Undocumented Win10 Acrylic composition structs for fallback on Win10 1803+.
enum AccentState {
    ACCENT_DISABLED = 0,
    ACCENT_ENABLE_GRADIENT = 1,
    ACCENT_ENABLE_TRANSPARENTGRADIENT = 2,
    ACCENT_ENABLE_BLURBEHIND = 3,
    ACCENT_ENABLE_ACRYLICBLURBEHIND = 4,
    ACCENT_INVALID_STATE = 5
};

struct AccentPolicy {
    int accentState;
    int accentFlags;
    DWORD gradientColor; // AABBGGRR
    int animationId;
};

struct WindowCompositionAttribData {
    int attrib;
    PVOID pvData;
    SIZE_T cbData;
};

constexpr int kWcaAccentPolicy = 19;

void DisableWin10Accent(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32 || !hwnd) {
        return;
    }
    using FnSetWindowCompositionAttribute = BOOL(WINAPI*)(HWND, WindowCompositionAttribData*);
    auto fn = reinterpret_cast<FnSetWindowCompositionAttribute>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetWindowCompositionAttribute")));
    if (!fn) {
        return;
    }
    AccentPolicy policy{};
    policy.accentState = ACCENT_DISABLED;
    WindowCompositionAttribData data{};
    data.attrib = kWcaAccentPolicy;
    data.pvData = &policy;
    data.cbData = sizeof(policy);
    fn(hwnd, &data);
}

} // namespace

void EnablePerMonitorDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using FnSetProcessDpiAwarenessContext = BOOL(WINAPI*)(HANDLE);
        auto fn = reinterpret_cast<FnSetProcessDpiAwarenessContext>(
            reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
        if (fn) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == ((DPI_AWARENESS_CONTEXT)-4)
            if (fn(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4)))) {
                return;
            }
            // Fallback: DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE == -3
            if (fn(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-3)))) {
                return;
            }
        }
    }
    SetProcessDPIAware();
}

UINT GetWindowDpi(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 && hwnd) {
        using FnGetDpiForWindow = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<FnGetDpiForWindow>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
        if (fn) {
            UINT dpi = fn(hwnd);
            if (dpi >= 96) {
                return dpi;
            }
        }
    }
    HDC hdc = GetDC(hwnd);
    UINT dpi = 96;
    if (hdc) {
        int lx = GetDeviceCaps(hdc, LOGPIXELSX);
        if (lx > 0) {
            dpi = static_cast<UINT>(lx);
        }
        ReleaseDC(hwnd, hdc);
    }
    return dpi;
}

bool IsSystemDarkTheme() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    LONG rc = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &value,
        &size);
    if (rc == ERROR_SUCCESS) {
        return value == 0;
    }
    return true;
}

bool ApplyGlassBackdrop(HWND hwnd, bool darkMode, bool* usedWin11Dwm) {
    if (usedWin11Dwm) {
        *usedWin11Dwm = false;
    }
    if (!hwnd) {
        return false;
    }

    MARGINS margins = {-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(hwnd, &margins);

    BOOL immersiveDark = darkMode ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &immersiveDark, sizeof(immersiveDark));

    DWORD corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

    DWORD backdrop = DWMSBT_TRANSIENTWINDOW; // Win11 22H2+ Acrylic
    HRESULT hr = DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
    if (SUCCEEDED(hr)) {
        if (usedWin11Dwm) {
            *usedWin11Dwm = true;
        }
        return true;
    }

    // Fallback for Windows 10 (1803+) via SetWindowCompositionAttribute.
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) {
        return false;
    }
    using FnSetWindowCompositionAttribute = BOOL(WINAPI*)(HWND, WindowCompositionAttribData*);
    auto fn = reinterpret_cast<FnSetWindowCompositionAttribute>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetWindowCompositionAttribute")));
    if (!fn) {
        return false;
    }

    AccentPolicy policy{};
    policy.accentState = ACCENT_ENABLE_ACRYLICBLURBEHIND;
    policy.accentFlags = 2;
    // AABBGGRR tint
    policy.gradientColor = darkMode ? 0xA8181C24u : 0xB8F0F4FAu;
    policy.animationId = 0;

    WindowCompositionAttribData data{};
    data.attrib = kWcaAccentPolicy;
    data.pvData = &policy;
    data.cbData = sizeof(policy);
    return fn(hwnd, &data) != FALSE;
}

bool ApplyWindowOpacity(HWND hwnd, bool darkMode, int opacityPercent, bool* usedWin11Dwm) {
    if (usedWin11Dwm) {
        *usedWin11Dwm = false;
    }
    if (!hwnd) {
        return false;
    }

    if (opacityPercent <= 0) {
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (ex & WS_EX_LAYERED) {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex & ~static_cast<LONG_PTR>(WS_EX_LAYERED));
        }
        bool ok = ApplyGlassBackdrop(hwnd, darkMode, usedWin11Dwm);
        SetWindowPos(
            hwnd, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        return ok;
    }

    auto applyCornerAndTheme = [&]() {
        BOOL immersiveDark = darkMode ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &immersiveDark, sizeof(immersiveDark));
        DWORD corner = DWMWCP_ROUND;
        DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    };

    auto clearBackdropAndExtend = [&]() {
        DWORD noneBackdrop = DWMSBT_NONE;
        DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &noneBackdrop, sizeof(noneBackdrop));
        DisableWin10Accent(hwnd);
        MARGINS zeroMargins = {0, 0, 0, 0};
        DwmExtendFrameIntoClientArea(hwnd, &zeroMargins);
    };

    if (opacityPercent >= 100) {
        clearBackdropAndExtend();
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (ex & WS_EX_LAYERED) {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex & ~static_cast<LONG_PTR>(WS_EX_LAYERED));
        }
        applyCornerAndTheme();
        SetWindowPos(
            hwnd, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        return true;
    }

    int clamped = (std::max)(20, (std::min)(99, opacityPercent));
    BYTE alpha = static_cast<BYTE>(MulDiv(clamped, 255, 100));

    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    bool wasLayered = (ex & WS_EX_LAYERED) != 0;
    if (!wasLayered) {
        clearBackdropAndExtend();
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
    }

    applyCornerAndTheme();
    BOOL ok = SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);
    if (!wasLayered) {
        SetWindowPos(
            hwnd, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    return ok != FALSE;
}

bool IsFullscreenAppActive() {
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (FAILED(SHQueryUserNotificationState(&state))) {
        return false;
    }
    return state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE;
}

bool ForceForegroundWindow(HWND hwnd) {
    if (!hwnd) {
        return false;
    }
    if (GetForegroundWindow() == hwnd) {
        return true;
    }
    if (SetForegroundWindow(hwnd)) {
        return true;
    }
    HWND fg = GetForegroundWindow();
    DWORD curTid = GetCurrentThreadId();
    DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    bool attached = false;
    if (fgTid != 0 && fgTid != curTid) {
        attached = (AttachThreadInput(fgTid, curTid, TRUE) != FALSE);
    }
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetActiveWindow(hwnd);
    if (attached) {
        AttachThreadInput(fgTid, curTid, FALSE);
    }
    return GetForegroundWindow() == hwnd;
}

double GetProcessPrivateMemoryMB() {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(
            GetCurrentProcess(),
            reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&pmc),
            sizeof(pmc))) {
        return static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0);
    }
    return 0.0;
}

double GetProcessWorkingSetMB() {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(
            GetCurrentProcess(),
            reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&pmc),
            sizeof(pmc))) {
        return static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
    }
    return 0.0;
}

void TrimWorkingSetOnce() {
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &out[0], len);
    return out;
}

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) {
        return {};
    }
    int len = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), &out[0], len, nullptr, nullptr);
    return out;
}

std::wstring ToLowerWide(std::wstring s) {
    if (!s.empty()) {
        CharLowerBuffW(&s[0], static_cast<DWORD>(s.size()));
    }
    return s;
}

std::string ToLowerAscii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

} // namespace deskdrawer
