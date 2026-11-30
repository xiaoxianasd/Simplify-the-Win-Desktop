#pragma once

#include <windows.h>
#include <string>

namespace deskdrawer {

void EnablePerMonitorDpiAwareness();
UINT GetWindowDpi(HWND hwnd);

bool IsSystemDarkTheme();
bool ApplyGlassBackdrop(HWND hwnd, bool darkMode, bool* usedWin11Dwm = nullptr);
bool ApplyWindowOpacity(HWND hwnd, bool darkMode, int opacityPercent, bool* usedWin11Dwm = nullptr);
bool IsFullscreenAppActive();
bool ForceForegroundWindow(HWND hwnd);

double GetProcessPrivateMemoryMB();
double GetProcessWorkingSetMB();
void TrimWorkingSetOnce();

std::wstring Utf8ToWide(const std::string& utf8);
std::string WideToUtf8(const std::wstring& wide);
std::wstring ToLowerWide(std::wstring s);
std::string ToLowerAscii(std::string s);

} // namespace deskdrawer
