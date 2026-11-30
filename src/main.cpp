#include "app_controller.h"
#include "win_compat.h"

#include <windows.h>
#include <objidl.h>
#include <shellapi.h>
#include <gdiplus.h>

#include <cstring>

namespace {

bool HasSelfTestFlag() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        return false;
    }
    bool found = false;
    for (int i = 1; i < argc; ++i) {
        if (wcscmp(argv[i], L"--self-test") == 0) {
            found = true;
            break;
        }
    }
    LocalFree(argv);
    return found;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    deskdrawer::EnablePerMonitorDpiAwareness();

    HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    Gdiplus::GdiplusStartupInput gdiInput;
    ULONG_PTR gdiToken = 0;
    if (Gdiplus::GdiplusStartup(&gdiToken, &gdiInput, nullptr) != Gdiplus::Ok) {
        if (SUCCEEDED(comHr)) {
            CoUninitialize();
        }
        return 1;
    }

    int exitCode = 0;
    if (HasSelfTestFlag()) {
        deskdrawer::AppController app(hInstance);
        exitCode = app.RunSelfTest();
    } else {
        HANDLE instanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\DeskDrawer_SingleInstance_v1");
        if (instanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            HWND existing = FindWindowW(deskdrawer::AppController::kMainWindowClass, nullptr);
            if (existing) {
                PostMessageW(existing, deskdrawer::AppController::kMsgToggleDrawer, 0, 0);
            }
            CloseHandle(instanceMutex);
            Gdiplus::GdiplusShutdown(gdiToken);
            if (SUCCEEDED(comHr)) {
                CoUninitialize();
            }
            return 0;
        }

        deskdrawer::AppController app(hInstance);
        if (!app.Initialize()) {
            MessageBoxW(
                nullptr,
                L"DeskDrawer 初始化窗口失败，请检查系统版本或权限。",
                L"DeskDrawer",
                MB_ICONERROR | MB_OK);
            exitCode = 1;
        } else {
            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            exitCode = static_cast<int>(msg.wParam);
            app.Shutdown();
        }

        if (instanceMutex) {
            ReleaseMutex(instanceMutex);
            CloseHandle(instanceMutex);
        }
    }

    Gdiplus::GdiplusShutdown(gdiToken);
    if (SUCCEEDED(comHr)) {
        CoUninitialize();
    }
    return exitCode;
}
