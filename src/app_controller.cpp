#include "app_controller.h"

#include "theme.h"
#include "win_compat.h"

#include <commdlg.h>
#include <dbt.h>
#include <mmsystem.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace deskdrawer {

const wchar_t* AppController::kMainWindowClass = L"DeskDrawer_MainWindow_v1";

namespace {

const wchar_t* kEdgeWindowClass = L"DeskDrawer_EdgePill_v1";
const wchar_t* kBallWindowClass = L"DeskDrawer_FloatingBall_v1";
const wchar_t* kPromptWindowClass = L"DeskDrawer_PromptDialog_v1";

constexpr UINT_PTR kTimerAnim = 1;
constexpr UINT_PTR kTimerEdgeHover = 2;
constexpr UINT_PTR kTimerIdleReclaim = 3;
constexpr UINT_PTR kTimerUiAnim = 4;
constexpr UINT_PTR kTimerAutoHideCheck = 5;
constexpr UINT_PTR kHotkeyToggleId = 1;

#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

constexpr UINT kCmdOpenItem = 1001;
constexpr UINT kCmdRunAdmin = 1002;
constexpr UINT kCmdOpenLocation = 1003;
constexpr UINT kCmdRemoveCustom = 1004;
constexpr UINT kCmdViewAllDrives = 1005;
constexpr UINT kCmdMoveCatBase = 1100;

constexpr UINT kCmdRenameCategory = 2001;
constexpr UINT kCmdDeleteCategory = 2002;

constexpr UINT kCmdTrayToggle = 3001;
constexpr UINT kCmdTrayModeEdge = 3002;
constexpr UINT kCmdTrayModeBall = 3003;
constexpr UINT kCmdTrayDockLeft = 3004;
constexpr UINT kCmdTrayDockRight = 3005;
constexpr UINT kCmdTrayRefresh = 3006;
constexpr UINT kCmdTrayExit = 3007;
constexpr UINT kCmdBgChoose = 3101;
constexpr UINT kCmdBgClear = 3102;
constexpr UINT kCmdWinOpacityGlass = 3103;
constexpr UINT kCmdWinOpacity30 = 3104;
constexpr UINT kCmdWinOpacity50 = 3105;
constexpr UINT kCmdWinOpacity70 = 3106;
constexpr UINT kCmdWinOpacity85 = 3107;
constexpr UINT kCmdWinOpacity100 = 3108;
constexpr UINT kCmdResetGeometry = 3110;

struct PromptDialogState {
    HWND hwnd = nullptr;
    HWND editHwnd = nullptr;
    bool done = false;
    bool accepted = false;
    std::wstring text;
};

LRESULT CALLBACK PromptWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<PromptDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    case WM_COMMAND: {
        WORD id = LOWORD(wParam);
        if (id == IDOK && state) {
            int len = GetWindowTextLengthW(state->editHwnd);
            std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
            GetWindowTextW(state->editHwnd, &buf[0], len + 1);
            buf.resize(static_cast<size_t>(len));
            state->text = std::move(buf);
            state->accepted = true;
            state->done = true;
            return 0;
        }
        if (id == IDCANCEL && state) {
            state->accepted = false;
            state->done = true;
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        if (state) {
            state->accepted = false;
            state->done = true;
        }
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool HitScrollbarTrack(POINT pt, const RECT& r, int padPx) {
    return r.right > r.left && r.bottom > r.top &&
           pt.x >= r.left - padPx && pt.x < r.right + padPx &&
           pt.y >= r.top && pt.y < r.bottom;
}

void WriteStdoutLine(const std::string& line) {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!hOut || hOut == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        }
    }
    if (hOut && hOut != INVALID_HANDLE_VALUE) {
        std::string withNl = line + "\r\n";
        DWORD written = 0;
        WriteFile(hOut, withNl.data(), static_cast<DWORD>(withNl.size()), &written, nullptr);
    }
}

bool IsAnyMouseButtonDown() {
    return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
}

} // namespace

AppController::AppController(HINSTANCE hInstance) : hInstance_(hInstance) {
    QueryPerformanceFrequency(&qpcFreq_);
}

AppController::~AppController() {
    Shutdown();
}

bool AppController::RegisterWindowClasses() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.hInstance = hInstance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);

    wc.lpfnWndProc = DrawerWndProc;
    wc.lpszClassName = kMainWindowClass;
    wc.style = CS_DBLCLKS;
    if (!RegisterClassExW(&wc)) {
        return false;
    }

    wc.lpfnWndProc = EdgeWndProc;
    wc.lpszClassName = kEdgeWindowClass;
    wc.style = 0;
    if (!RegisterClassExW(&wc)) {
        return false;
    }

    wc.lpfnWndProc = BallWndProc;
    wc.lpszClassName = kBallWindowClass;
    wc.style = 0;
    if (!RegisterClassExW(&wc)) {
        return false;
    }

    WNDCLASSEXW promptWc{};
    promptWc.cbSize = sizeof(promptWc);
    promptWc.hInstance = hInstance_;
    promptWc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    promptWc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    promptWc.lpfnWndProc = PromptWndProc;
    promptWc.lpszClassName = kPromptWindowClass;
    RegisterClassExW(&promptWc);

    return true;
}

bool AppController::CreateAllWindows() {
    drawerHwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kMainWindowClass,
        L"DeskDrawer",
        WS_POPUP | WS_CAPTION | WS_THICKFRAME,
        0, 0, 700, 460,
        nullptr,
        nullptr,
        hInstance_,
        this);
    if (!drawerHwnd_) {
        return false;
    }

    DragAcceptFiles(drawerHwnd_, TRUE);
    dpi_ = GetWindowDpi(drawerHwnd_);
    renderState_.darkMode = IsSystemDarkTheme();
    ApplyDrawerAppearance();

    edgeHwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        kEdgeWindowClass,
        L"DeskDrawerEdge",
        WS_POPUP,
        0, 0, 14, 116,
        nullptr,
        nullptr,
        hInstance_,
        this);

    ballHwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        kBallWindowClass,
        L"DeskDrawerBall",
        WS_POPUP,
        0, 0, 54, 54,
        nullptr,
        nullptr,
        hInstance_,
        this);

    return edgeHwnd_ != nullptr && ballHwnd_ != nullptr;
}

HICON AppController::BuildTrayHIcon(UINT dpi) const {
    int size = ScalePx(16, dpi);
    size = (std::max)(16, (std::min)(size, 32));
    Gdiplus::Bitmap bmp(size, size, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    Gdiplus::REAL pad = size * 0.08f;
    Gdiplus::REAL cell = (size - pad * 3.0f) * 0.5f;
    Gdiplus::SolidBrush accent(Gdiplus::Color(255, 86, 178, 255));
    Gdiplus::SolidBrush tile(Gdiplus::Color(245, 240, 246, 255));

    g.FillRectangle(&accent, pad, pad, cell, cell);
    g.FillRectangle(&tile, pad * 2.0f + cell, pad, cell, cell);
    g.FillRectangle(&tile, pad, pad * 2.0f + cell, cell, cell);
    g.FillRectangle(&tile, pad * 2.0f + cell, pad * 2.0f + cell, cell, cell);

    HICON icon = nullptr;
    bmp.GetHICON(&icon);
    return icon;
}

void AppController::CreateTrayIcon() {
    if (trayAdded_ || !drawerHwnd_) {
        return;
    }
    trayIcon_ = BuildTrayHIcon(dpi_);
    trayNid_ = {};
    trayNid_.cbSize = sizeof(trayNid_);
    trayNid_.hWnd = drawerHwnd_;
    trayNid_.uID = 1;
    trayNid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    trayNid_.uCallbackMessage = kMsgTrayIcon;
    trayNid_.hIcon = trayIcon_;
    std::swprintf(trayNid_.szTip, 128, L"DeskDrawer 桌面抽屉 (Alt+Space)");
    if (Shell_NotifyIconW(NIM_ADD, &trayNid_)) {
        trayAdded_ = true;
    }
}

void AppController::DestroyTrayIcon() {
    if (trayAdded_) {
        Shell_NotifyIconW(NIM_DELETE, &trayNid_);
        trayAdded_ = false;
    }
    if (trayIcon_) {
        DestroyIcon(trayIcon_);
        trayIcon_ = nullptr;
    }
}

bool AppController::Initialize() {
    store_.LoadConfig();
    renderState_.hideMode = store_.Settings().hideMode;
    renderState_.dockSide = store_.Settings().dockSide;
    renderState_.hasCustomBackground = !store_.Settings().backgroundImagePath.empty();

    if (!RegisterWindowClasses()) {
        return false;
    }
    if (!CreateAllWindows()) {
        return false;
    }

    RECT initWork{};
    int initX = 0;
    int initY = 0;
    ApplySavedGeometryForOpen(initWork, initX, initY);

    int iconSz = GetIconSizeForDpi();
    store_.ScanDesktop(iconSz);
    store_.ScanDrives(iconSz);
    store_.ScanRecentFolders(iconSz);
    RefreshFilteredItems();
    RecalcLayout();

    CreateTrayIcon();
    hotkeyRegistered_ = (RegisterHotKey(drawerHwnd_, kHotkeyToggleId, MOD_ALT | MOD_NOREPEAT, VK_SPACE) != FALSE);
    store_.StartWatcher(drawerHwnd_, kMsgDesktopChanged, kMsgRecentChanged);

    PositionEdgePill();
    PositionFloatingBall();
    UpdateEdgePillLayered();
    UpdateFloatingBallLayered();
    UpdateIdleIndicatorsVisibility();

    // Release drawer backbuffer until the user actually opens it.
    drawerSurface_.Release();
    TrimWorkingSetOnce();
    return true;
}

void AppController::Shutdown() {
    if (drawerHwnd_) {
        KillTimer(drawerHwnd_, kTimerAnim);
        KillTimer(drawerHwnd_, kTimerUiAnim);
        KillTimer(drawerHwnd_, kTimerIdleReclaim);
        KillTimer(drawerHwnd_, kTimerAutoHideCheck);
    }
    uiAnimRunning_ = false;
    SetHighResTimerActive(false);
    store_.StopWatcher();
    if (hotkeyRegistered_ && drawerHwnd_) {
        UnregisterHotKey(drawerHwnd_, kHotkeyToggleId);
        hotkeyRegistered_ = false;
    }
    DestroyTrayIcon();
    if (ballHwnd_) {
        DestroyWindow(ballHwnd_);
        ballHwnd_ = nullptr;
    }
    if (edgeHwnd_) {
        DestroyWindow(edgeHwnd_);
        edgeHwnd_ = nullptr;
    }
    if (drawerHwnd_) {
        DestroyWindow(drawerHwnd_);
        drawerHwnd_ = nullptr;
    }
    drawerSurface_.Release();
    edgeSurface_.Release();
    ballSurface_.Release();
    bgImageCache_.pixels.clear();
    bgImageCache_.pixels.shrink_to_fit();
    bgImageCache_.width = 0;
    bgImageCache_.height = 0;
    renderState_.backgroundImage = nullptr;
}

int AppController::RunSelfTest() {
    // Load existing config read-only if present without mutating user settings.
    store_.LoadConfig();
    renderState_.hideMode = store_.Settings().hideMode;
    renderState_.dockSide = store_.Settings().dockSide;

    if (!RegisterWindowClasses()) {
        WriteStdoutLine("[FAIL] RegisterWindowClasses failed");
        return 1;
    }
    if (!CreateAllWindows()) {
        WriteStdoutLine("[FAIL] CreateAllWindows failed");
        return 1;
    }

    bool usedWin11Dwm = false;
    renderState_.useOpaquePanelBase = false;
    bool backdropOk = ApplyWindowOpacity(drawerHwnd_, renderState_.darkMode, 0, &usedWin11Dwm);
    LONG_PTR ex0 = GetWindowLongPtrW(drawerHwnd_, GWL_EXSTYLE);

    int iconSz = GetIconSizeForDpi();
    store_.ScanDesktop(iconSz);
    store_.ScanDrives(iconSz);
    store_.ScanRecentFolders(iconSz);
    RefreshFilteredItems();

    drawerW_ = ScalePx(700, dpi_);
    drawerH_ = ScalePx(460, dpi_);
    SetWindowPos(
        drawerHwnd_, nullptr, 0, 0, drawerW_, drawerH_,
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    RECT winRc{}, cliRc{};
    GetWindowRect(drawerHwnd_, &winRc);
    GetClientRect(drawerHwnd_, &cliRc);
    bool ncZeroOk = ((winRc.right - winRc.left) == (cliRc.right - cliRc.left)) &&
                    ((winRc.bottom - winRc.top) == (cliRc.bottom - cliRc.top));

    if (!drawerSurface_.EnsureSize(drawerW_, drawerH_)) {
        WriteStdoutLine("[FAIL] OffscreenSurface EnsureSize failed");
        Shutdown();
        return 1;
    }

    RecalcLayout();
    int defaultCols = layout_.columns;
    bool driveBarOk = !store_.DriveItems().empty() &&
                      (layout_.driveChipSlots.size() == store_.DriveItems().size() ||
                       !layout_.driveChipSlots.empty());
    renderState_.privateRamMB = GetProcessPrivateMemoryMB();
    renderState_.workingSetMB = GetProcessWorkingSetMB();
    DrawerRenderer::RenderDrawer(drawerSurface_, store_, filteredItems_, renderState_, layout_);

    // Verify rendering Drives & Recent Folders views cleanly
    auto drivesQuery = store_.QueryItems("drives", L"");
    DrawerLayout drivesLayout;
    DrawerRenderer::ComputeLayout(
        drawerW_, drawerH_, dpi_, store_, drivesQuery, 0, 0, drivesLayout);
    renderState_.activeCategoryId = "drives";
    DrawerRenderer::RenderDrawer(drawerSurface_, store_, drivesQuery, renderState_, drivesLayout);

    auto recentQuery = store_.QueryItems("recent_folders", L"");
    DrawerLayout recentLayout;
    DrawerRenderer::ComputeLayout(
        drawerW_, drawerH_, dpi_, store_, recentQuery, 0, 0, recentLayout);
    renderState_.activeCategoryId = "recent_folders";
    DrawerRenderer::RenderDrawer(drawerSurface_, store_, recentQuery, renderState_, recentLayout);
    renderState_.activeCategoryId = "all";

    bool drivesViewOk = !drivesQuery.empty() && !drivesLayout.visibleGridSlots.empty();
    bool recentViewOk = !recentQuery.empty();

    // Benchmark 10 animated hover frames to verify high-FPS CPU rasterization speed
    renderState_.hoverItemIndex = 0;
    renderState_.itemHoverAnim[0] = 0.85f;
    renderState_.itemHoverSpring[0] = 1.06f;
    LARGE_INTEGER benchStart{}, benchEnd{};
    QueryPerformanceCounter(&benchStart);
    for (int f = 0; f < 10; ++f) {
        renderState_.itemHoverSpring[0] = 0.90f + 0.02f * f;
        DrawerRenderer::RenderDrawer(drawerSurface_, store_, filteredItems_, renderState_, layout_);
    }
    QueryPerformanceCounter(&benchEnd);
    double totalBenchMs = static_cast<double>(benchEnd.QuadPart - benchStart.QuadPart) * 1000.0 /
                          static_cast<double>(qpcFreq_.QuadPart);
    double avgFrameMs = totalBenchMs / 10.0;
    ClearTransientAnimations();
    renderState_.hoverItemIndex = -1;

    // Verify resize layout reflow (920x580 scaled)
    int resizedW = ScalePx(920, dpi_);
    int resizedH = ScalePx(580, dpi_);
    DrawerLayout resizedLayout;
    DrawerRenderer::ComputeLayout(
        resizedW, resizedH, dpi_, store_, filteredItems_, 0, 0, resizedLayout);
    bool resizeReflowOk = (resizedLayout.columns >= defaultCols);

    // Verify compact-height sidebar scroll & scrollbar calculation
    DrawerLayout compactLayout;
    DrawerRenderer::ComputeLayout(
        drawerW_, ScalePx(220, dpi_), dpi_, store_, filteredItems_, 0, 0, compactLayout);
    bool catScrollCheckOk = (compactLayout.maxCategoryScrollOffset > 0) &&
                            (compactLayout.catScrollbarThumbRect.bottom > compactLayout.catScrollbarThumbRect.top);
    if (catScrollCheckOk) {
        DrawerLayout scrolledCatLayout;
        DrawerRenderer::ComputeLayout(
            drawerW_, ScalePx(220, dpi_), dpi_, store_, filteredItems_, 0,
            compactLayout.maxCategoryScrollOffset, scrolledCatLayout);
        if (scrolledCatLayout.categorySlots.empty() ||
            scrolledCatLayout.catScrollbarThumbRect.bottom <= scrolledCatLayout.catScrollbarThumbRect.top ||
            scrolledCatLayout.catScrollbarThumbRect.top <= compactLayout.catScrollbarThumbRect.top) {
            catScrollCheckOk = false;
        }
    }

    // Verify custom background image load + render pipeline using a temporary 64x64 24bpp BMP
    bool bgTestOk = false;
    wchar_t tempDir[MAX_PATH]{};
    if (GetTempPathW(MAX_PATH, tempDir) > 0) {
        std::wstring bmpPath = std::wstring(tempDir) + L"deskdrawer_selftest_bg.bmp";
        const int bw = 64;
        const int bh = 64;
        const int rowStride = bw * 3;
        const int pixelBytes = rowStride * bh;
        std::vector<uint8_t> bmpFile(54 + pixelBytes, 0);
        bmpFile[0] = 'B';
        bmpFile[1] = 'M';
        uint32_t fileSize = static_cast<uint32_t>(bmpFile.size());
        std::memcpy(&bmpFile[2], &fileSize, 4);
        uint32_t pixOff = 54;
        std::memcpy(&bmpFile[10], &pixOff, 4);
        uint32_t infoSize = 40;
        std::memcpy(&bmpFile[14], &infoSize, 4);
        int32_t w32 = bw, h32 = bh;
        std::memcpy(&bmpFile[18], &w32, 4);
        std::memcpy(&bmpFile[22], &h32, 4);
        uint16_t planes = 1, bpp = 24;
        std::memcpy(&bmpFile[26], &planes, 2);
        std::memcpy(&bmpFile[28], &bpp, 2);
        for (int y = 0; y < bh; ++y) {
            for (int x = 0; x < bw; ++x) {
                size_t idx = 54 + static_cast<size_t>(y) * rowStride + static_cast<size_t>(x) * 3;
                bmpFile[idx + 0] = static_cast<uint8_t>(x * 4);
                bmpFile[idx + 1] = static_cast<uint8_t>(y * 4);
                bmpFile[idx + 2] = 140;
            }
        }
        HANDLE hFile = CreateFileW(
            bmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(hFile, bmpFile.data(), static_cast<DWORD>(bmpFile.size()), &written, nullptr);
            CloseHandle(hFile);

            IconBitmap bg = DesktopStore::LoadBackgroundImagePARGB(bmpPath, drawerW_, drawerH_, 60);
            if (bg.width == drawerW_ && bg.height == drawerH_ && !bg.pixels.empty()) {
                renderState_.backgroundImage = &bg;
                renderState_.hasCustomBackground = true;
                DrawerRenderer::RenderDrawer(drawerSurface_, store_, filteredItems_, renderState_, layout_);
                renderState_.backgroundImage = nullptr;
                renderState_.hasCustomBackground = false;
                bgTestOk = true;
            }
            DeleteFileW(bmpPath.c_str());
        }
    }

    // Verify true window-to-desktop transparency (WS_EX_LAYERED + LWA_ALPHA) and Acrylic switch
    bool layered50 = ApplyWindowOpacity(drawerHwnd_, renderState_.darkMode, 50);
    LONG_PTR ex50 = GetWindowLongPtrW(drawerHwnd_, GWL_EXSTYLE);
    BYTE actualAlpha = 0;
    DWORD actualFlags = 0;
    BOOL gotAttr = GetLayeredWindowAttributes(drawerHwnd_, nullptr, &actualAlpha, &actualFlags);
    BYTE expectedAlpha50 = static_cast<BYTE>(MulDiv(50, 255, 100));

    renderState_.useOpaquePanelBase = true;
    DrawerRenderer::RenderDrawer(drawerSurface_, store_, filteredItems_, renderState_, layout_);
    uint8_t opaqueBaseAlpha = drawerSurface_.Bits() ? drawerSurface_.Bits()[3] : 0;

    bool solid100 = ApplyWindowOpacity(drawerHwnd_, renderState_.darkMode, 100);
    LONG_PTR ex100 = GetWindowLongPtrW(drawerHwnd_, GWL_EXSTYLE);

    bool restoredGlass = ApplyWindowOpacity(drawerHwnd_, renderState_.darkMode, 0);
    LONG_PTR exRestored = GetWindowLongPtrW(drawerHwnd_, GWL_EXSTYLE);
    renderState_.useOpaquePanelBase = (store_.Settings().windowOpacity > 0);

    bool opacityTestOk = backdropOk && ((ex0 & WS_EX_LAYERED) == 0) &&
                         layered50 && ((ex50 & WS_EX_LAYERED) != 0) &&
                         gotAttr && ((actualFlags & LWA_ALPHA) != 0) &&
                         (actualAlpha == expectedAlpha50) &&
                         (opaqueBaseAlpha == 255) &&
                         solid100 && ((ex100 & WS_EX_LAYERED) == 0) &&
                         restoredGlass && ((exRestored & WS_EX_LAYERED) == 0);

    bool autoHideGuardOk = false;
    {
        const bool savedPinned = renderState_.pinned;
        const bool savedSuppress = suppressAutoHide_;
        const bool savedSizeMove = inSizeMove_;
        const bool savedLmb = leftMouseDown_;
        const ScrollDragTarget savedDragTarget = scrollDragTarget_;
        const bool savedDragging = renderState_.isDraggingItem;

        renderState_.pinned = false;
        suppressAutoHide_ = false;
        inSizeMove_ = false;
        leftMouseDown_ = false;
        scrollDragTarget_ = ScrollDragTarget::None;
        renderState_.isDraggingItem = false;

        RECT sampleRc{100, 100, 800, 560};
        bool outTrue = ShouldAutoHideForOutsideClick(sampleRc, {50, 50});
        bool insideFalse = !ShouldAutoHideForOutsideClick(sampleRc, {200, 200});
        bool borderTolFalse = !ShouldAutoHideForOutsideClick(sampleRc, {97, 200});

        renderState_.pinned = true;
        bool pinnedFalse = !ShouldAutoHideForOutsideClick(sampleRc, {50, 50});
        renderState_.pinned = false;

        suppressAutoHide_ = true;
        bool suppressFalse = !ShouldAutoHideForOutsideClick(sampleRc, {50, 50});
        suppressAutoHide_ = false;

        inSizeMove_ = true;
        bool sizeMoveFalse = !ShouldAutoHideForOutsideClick(sampleRc, {50, 50});

        renderState_.pinned = savedPinned;
        suppressAutoHide_ = savedSuppress;
        inSizeMove_ = savedSizeMove;
        leftMouseDown_ = savedLmb;
        scrollDragTarget_ = savedDragTarget;
        renderState_.isDraggingItem = savedDragging;

        autoHideGuardOk = outTrue && insideFalse && borderTolFalse &&
                          pinnedFalse && suppressFalse && sizeMoveFalse;
    }

    UpdateEdgePillLayered();
    UpdateFloatingBallLayered();

    double activePrivMB = GetProcessPrivateMemoryMB();
    double activeWsMB = GetProcessWorkingSetMB();

    drawerSurface_.Release();
    bgImageCache_.pixels.clear();
    bgImageCache_.pixels.shrink_to_fit();
    TrimWorkingSetOnce();
    Sleep(60);

    double idlePrivMB = GetProcessPrivateMemoryMB();
    double idleWsMB = GetProcessWorkingSetMB();

    int iconExtracted = 0;
    for (const auto& item : store_.Items()) {
        if (!item.icon.pixels.empty()) {
            ++iconExtracted;
        }
    }

    char buf[256];
    std::snprintf(buf, sizeof(buf), "DeskDrawer Self-Test Report");
    WriteStdoutLine(buf);
    std::snprintf(buf, sizeof(buf), "  DPI: %u | DarkMode: %s | Backdrop: %s (%s)",
                  dpi_,
                  renderState_.darkMode ? "dark" : "light",
                  backdropOk ? "OK" : "FAILED",
                  usedWin11Dwm ? "Win11 DWM Acrylic" : "Win10 Accent Fallback");
    WriteStdoutLine(buf);
    std::snprintf(buf, sizeof(buf), "  WS_THICKFRAME Client==Window: %s | Resize reflow cols: %d -> %d (%s)",
                  ncZeroOk ? "OK" : "MISMATCH",
                  defaultCols,
                  resizedLayout.columns,
                  resizeReflowOk ? "OK" : "FAIL");
    WriteStdoutLine(buf);
    std::snprintf(buf, sizeof(buf), "  Background Image Load/Render: %s | Sidebar Scrollbar: %s",
                  bgTestOk ? "OK" : "FAIL",
                  catScrollCheckOk ? "OK" : "FAIL");
    WriteStdoutLine(buf);
    std::snprintf(buf, sizeof(buf),
                  "  Window Desktop Opacity (LWA_ALPHA + Acrylic switch): %s (50%% -> alpha=%u, opaqueBaseAlpha=%u)",
                  opacityTestOk ? "OK" : "FAIL",
                  static_cast<unsigned>(actualAlpha),
                  static_cast<unsigned>(opaqueBaseAlpha));
    WriteStdoutLine(buf);
    std::snprintf(buf, sizeof(buf), "  Auto-Hide Outside-Click Guard: %s",
                  autoHideGuardOk ? "OK" : "FAIL");
    WriteStdoutLine(buf);
    std::snprintf(buf, sizeof(buf), "  Drives: %zu (QuickBar: %s) | Recent Folders: %zu",
                  store_.DriveItems().size(),
                  driveBarOk ? "OK" : "FAIL",
                  store_.RecentFolderItems().size());
    WriteStdoutLine(buf);
    std::snprintf(buf, sizeof(buf), "  Hover Anim Frame Time: %.2f ms (~%.0f FPS max)",
                  avgFrameMs,
                  avgFrameMs > 0.01 ? (1000.0 / avgFrameMs) : 999.0);
    WriteStdoutLine(buf);
    std::snprintf(buf, sizeof(buf), "  Desktop items scanned: %zu | Extracted 48px PARGB icons: %d",
                  store_.Items().size(), iconExtracted);
    WriteStdoutLine(buf);
    std::snprintf(buf, sizeof(buf), "  Categories: %zu | Active frame: %dx%d",
                  store_.Categories().size(), drawerW_, drawerH_);
    WriteStdoutLine(buf);
    std::snprintf(buf, sizeof(buf), "  Active Memory  -> Private: %.2f MB | WorkingSet: %.2f MB",
                  activePrivMB, activeWsMB);
    WriteStdoutLine(buf);
    std::snprintf(buf, sizeof(buf), "  Idle Memory    -> Private: %.2f MB | WorkingSet: %.2f MB",
                  idlePrivMB, idleWsMB);
    WriteStdoutLine(buf);

    Shutdown();
    return (backdropOk && ncZeroOk && resizeReflowOk && bgTestOk && opacityTestOk &&
            autoHideGuardOk && catScrollCheckOk && driveBarOk && drivesViewOk && recentViewOk) ? 0 : 1;
}

int AppController::GetIconSizeForDpi() const {
    int sz = ScalePx(48, dpi_);
    return (std::max)(48, (std::min)(sz, 64));
}

RECT AppController::GetTargetWorkArea() const {
    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        return mi.rcWork;
    }
    RECT fallback{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    return fallback;
}

void AppController::RefreshFilteredItems() {
    filteredItems_ = store_.QueryItems(renderState_.activeCategoryId, renderState_.searchQuery);
}

void AppController::RecalcLayout() {
    DrawerRenderer::ComputeLayout(
        drawerW_,
        drawerH_,
        dpi_,
        store_,
        filteredItems_,
        renderState_.scrollOffset,
        renderState_.categoryScrollOffset,
        layout_);
    renderState_.scrollOffset = (std::max)(0, (std::min)(renderState_.scrollOffset, layout_.maxScrollOffset));
    renderState_.categoryScrollOffset =
        (std::max)(0, (std::min)(renderState_.categoryScrollOffset, layout_.maxCategoryScrollOffset));
}

void AppController::MarkDirtyAndPaint() {
    drawerDirty_ = true;
    if (drawerHwnd_) {
        InvalidateRect(drawerHwnd_, nullptr, FALSE);
    }
}

void AppController::UpdateIdleIndicatorsVisibility() {
    bool drawerVisible = (animState_ != DrawerAnimState::Hidden);
    if (drawerVisible) {
        if (edgeHwnd_) ShowWindow(edgeHwnd_, SW_HIDE);
        if (ballHwnd_) ShowWindow(ballHwnd_, SW_HIDE);
        return;
    }
    if (store_.Settings().hideMode == HideMode::FloatingBall) {
        if (edgeHwnd_) ShowWindow(edgeHwnd_, SW_HIDE);
        if (ballHwnd_) {
            PositionFloatingBall();
            UpdateFloatingBallLayered();
            ShowWindow(ballHwnd_, SW_SHOWNOACTIVATE);
        }
    } else {
        if (ballHwnd_) ShowWindow(ballHwnd_, SW_HIDE);
        if (edgeHwnd_) {
            PositionEdgePill();
            UpdateEdgePillLayered();
            ShowWindow(edgeHwnd_, SW_SHOWNOACTIVATE);
        }
    }
}

void AppController::PositionEdgePill() {
    if (!edgeHwnd_) {
        return;
    }
    RECT work = GetTargetWorkArea();
    int w = ScalePx(14, dpi_);
    int h = ScalePx(116, dpi_);
    int x = (store_.Settings().dockSide == DockSide::Left) ? work.left : (work.right - w);
    int y = work.top + ((work.bottom - work.top) - h) / 2;
    SetWindowPos(edgeHwnd_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

void AppController::PositionFloatingBall() {
    if (!ballHwnd_) {
        return;
    }
    RECT work = GetTargetWorkArea();
    int size = ScalePx(54, dpi_);
    int margin = ScalePx(14, dpi_);
    int x = (store_.Settings().dockSide == DockSide::Left)
                ? (work.left + margin)
                : (work.right - size - margin);
    int availH = (std::max)(1, (static_cast<int>(work.bottom - work.top) - size - margin * 2));
    int y = work.top + margin + (availH * store_.Settings().ballYPercent) / 100;
    SetWindowPos(ballHwnd_, HWND_TOPMOST, x, y, size, size, SWP_NOACTIVATE);
}

void AppController::UpdateEdgePillLayered() {
    if (!edgeHwnd_) {
        return;
    }
    RECT rc{};
    GetWindowRect(edgeHwnd_, &rc);
    int w = (std::max)(1, static_cast<int>(rc.right - rc.left));
    int h = (std::max)(1, static_cast<int>(rc.bottom - rc.top));
    DrawerRenderer::RenderEdgePill(
        edgeSurface_, w, h, dpi_, edgeHoverAnim_, renderState_.darkMode, store_.Settings().dockSide);

    HDC screenDc = GetDC(nullptr);
    POINT srcPt{0, 0};
    SIZE sz{w, h};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(edgeHwnd_, screenDc, nullptr, &sz, edgeSurface_.MemDC(), &srcPt, 0, &bf, ULW_ALPHA);
    if (screenDc) {
        ReleaseDC(nullptr, screenDc);
    }
}

void AppController::UpdateFloatingBallLayered() {
    if (!ballHwnd_) {
        return;
    }
    int size = ScalePx(54, dpi_);
    DrawerRenderer::RenderFloatingBall(ballSurface_, size, dpi_, ballHoverAnim_, renderState_.darkMode);

    HDC screenDc = GetDC(nullptr);
    POINT srcPt{0, 0};
    SIZE sz{size, size};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(ballHwnd_, screenDc, nullptr, &sz, ballSurface_.MemDC(), &srcPt, 0, &bf, ULW_ALPHA);
    if (screenDc) {
        ReleaseDC(nullptr, screenDc);
    }
}

void AppController::ApplySavedGeometryForOpen(RECT& outWork, int& outOpenX, int& outOpenY) {
    const auto& settings = store_.Settings();

    HMONITOR mon = nullptr;
    if (settings.useCustomPosition) {
        RECT probe{
            settings.customX,
            settings.customY,
            settings.customX + ScalePx(settings.drawerWidthDip, dpi_),
            settings.customY + ScalePx(settings.drawerHeightDip, dpi_)};
        mon = MonitorFromRect(&probe, MONITOR_DEFAULTTONEAREST);
    } else {
        POINT pt{};
        GetCursorPos(&pt);
        mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    }

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        outWork = mi.rcWork;
    } else {
        outWork = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }

    dpi_ = GetWindowDpi(drawerHwnd_);
    if (dpi_ < 96) {
        dpi_ = 96;
    }

    int workW = static_cast<int>(outWork.right - outWork.left);
    int workH = static_cast<int>(outWork.bottom - outWork.top);
    int minW = (std::min)(ScalePx(460, dpi_), workW);
    int minH = (std::min)(ScalePx(320, dpi_), workH);
    int maxW = (std::max)(minW, workW - ScalePx(16, dpi_));
    int maxH = (std::max)(minH, workH - ScalePx(16, dpi_));

    drawerW_ = (std::max)(minW, (std::min)(ScalePx(settings.drawerWidthDip, dpi_), maxW));
    drawerH_ = (std::max)(minH, (std::min)(ScalePx(settings.drawerHeightDip, dpi_), maxH));

    if (settings.useCustomPosition) {
        int maxX = (std::max)(static_cast<int>(outWork.left), static_cast<int>(outWork.right) - drawerW_);
        int maxY = (std::max)(static_cast<int>(outWork.top), static_cast<int>(outWork.bottom) - drawerH_);
        outOpenX = (std::max)(static_cast<int>(outWork.left), (std::min)(settings.customX, maxX));
        outOpenY = (std::max)(static_cast<int>(outWork.top), (std::min)(settings.customY, maxY));
    } else {
        int margin = ScalePx(12, dpi_);
        outOpenX = (settings.dockSide == DockSide::Left)
                       ? (outWork.left + margin)
                       : (outWork.right - drawerW_ - margin);
        outOpenY = outWork.top + (workH - drawerH_) / 2;
    }

    drawerOpenX_ = outOpenX;
    drawerY_ = outOpenY;
}

void AppController::SyncGeometryFromCurrentRect(bool saveConfig) {
    if (!drawerHwnd_) {
        return;
    }
    RECT rc{};
    if (!GetWindowRect(drawerHwnd_, &rc)) {
        return;
    }
    int w = static_cast<int>(rc.right - rc.left);
    int h = static_cast<int>(rc.bottom - rc.top);
    if (w <= 0 || h <= 0) {
        return;
    }

    dpi_ = GetWindowDpi(drawerHwnd_);
    if (dpi_ < 96) {
        dpi_ = 96;
    }

    bool sizeChanged = (w != drawerW_ || h != drawerH_);
    drawerW_ = w;
    drawerH_ = h;
    drawerOpenX_ = rc.left;
    drawerY_ = rc.top;

    HMONITOR mon = MonitorFromWindow(drawerHwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
    }

    int centerX = (rc.left + rc.right) / 2;
    DockSide nearestSide = (centerX < (work.left + work.right) / 2) ? DockSide::Left : DockSide::Right;

    auto& settings = store_.MutableSettings();
    settings.drawerWidthDip = (std::max)(460, (std::min)(1600, MulDiv(drawerW_, 96, static_cast<int>(dpi_))));
    settings.drawerHeightDip = (std::max)(320, (std::min)(1100, MulDiv(drawerH_, 96, static_cast<int>(dpi_))));
    settings.useCustomPosition = true;
    settings.customX = rc.left;
    settings.customY = rc.top;
    settings.dockSide = nearestSide;
    renderState_.dockSide = nearestSide;

    if (saveConfig) {
        store_.SaveConfig();
    }
    if (sizeChanged) {
        ReloadBackgroundCache();
    }
    RecalcLayout();
    MarkDirtyAndPaint();
}

void AppController::SetHighResTimerActive(bool active) {
    if (active == highResTimerActive_) {
        return;
    }
    if (active) {
        timeBeginPeriod(1);
        highResTimerActive_ = true;
    } else {
        timeEndPeriod(1);
        highResTimerActive_ = false;
    }
}

void AppController::ClearGridHoverAnimations() {
    itemSprings_.clear();
    renderState_.itemHoverAnim.clear();
    renderState_.itemHoverSpring.clear();
    renderState_.hoverItemIndex = -1;
}

void AppController::ClearTransientAnimations() {
    ClearGridHoverAnimations();
    renderState_.driveHoverAnim.clear();
    renderState_.catHoverAnim.clear();
    for (int i = 0; i < kHeaderButtonCount; ++i) {
        renderState_.headerBtnHoverAnim[i] = 0.0f;
    }
    renderState_.addCatHoverAnim = 0.0f;
    renderState_.hoverDriveIndex = -1;
    renderState_.hoverCategoryId.clear();
    renderState_.hoverHeaderButton = HeaderButton::None;
    renderState_.hoverAddCategory = false;
}

void AppController::EnsureUiAnimRunning() {
    if (!drawerHwnd_) {
        return;
    }
    if (!uiAnimRunning_) {
        uiAnimRunning_ = true;
        QueryPerformanceCounter(&uiAnimLastTick_);
        SetHighResTimerActive(true);
        SetTimer(drawerHwnd_, kTimerUiAnim, 4, nullptr);
    }
}

void AppController::StepUiAnimations() {
    if (!drawerHwnd_) {
        return;
    }
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    float dt = static_cast<float>(now.QuadPart - uiAnimLastTick_.QuadPart) /
               static_cast<float>(qpcFreq_.QuadPart);
    dt = (std::max)(0.001f, (std::min)(0.04f, dt));
    uiAnimLastTick_ = now;

    auto expFactor = [dt](float rate) -> float {
        return 1.0f - std::exp(-rate * dt);
    };

    bool anyDrawerAnim = false;
    bool needRecalc = false;
    const bool drawerVisible = (animState_ != DrawerAnimState::Hidden) && IsWindowVisible(drawerHwnd_);

    if (drawerVisible) {
        // 1. Grid icon hover fade trail
        if (renderState_.hoverItemIndex >= 0) {
            renderState_.itemHoverAnim.emplace(renderState_.hoverItemIndex, 0.0f);
            itemSprings_.emplace(renderState_.hoverItemIndex, SpringState{});
        }
        for (auto it = renderState_.itemHoverAnim.begin(); it != renderState_.itemHoverAnim.end();) {
            float target = (it->first == renderState_.hoverItemIndex) ? 1.0f : 0.0f;
            float rate = (target > 0.5f) ? 24.0f : 12.5f;
            it->second += (target - it->second) * expFactor(rate);
            if (target == 0.0f && it->second < 0.004f) {
                it = renderState_.itemHoverAnim.erase(it);
                anyDrawerAnim = true;
            } else if (target == 1.0f && (1.0f - it->second) < 0.004f) {
                if (it->second != 1.0f) {
                    it->second = 1.0f;
                    anyDrawerAnim = true;
                }
                ++it;
            } else {
                anyDrawerAnim = true;
                ++it;
            }
        }

        // 2. Underdamped spring physics for lively icon lift & scale
        constexpr float kStiffness = 340.0f;
        constexpr float kDamping = 21.0f;
        for (auto it = itemSprings_.begin(); it != itemSprings_.end();) {
            float target = (it->first == renderState_.hoverItemIndex) ? 1.0f : 0.0f;
            float accel = kStiffness * (target - it->second.value) - kDamping * it->second.velocity;
            it->second.velocity += accel * dt;
            it->second.value += it->second.velocity * dt;
            if (target == 0.0f &&
                std::fabs(it->second.value) < 0.003f &&
                std::fabs(it->second.velocity) < 0.01f) {
                renderState_.itemHoverSpring.erase(it->first);
                it = itemSprings_.erase(it);
                anyDrawerAnim = true;
            } else if (target == 1.0f &&
                       std::fabs(1.0f - it->second.value) < 0.002f &&
                       std::fabs(it->second.velocity) < 0.01f) {
                if (it->second.value != 1.0f) {
                    it->second.value = 1.0f;
                    it->second.velocity = 0.0f;
                    renderState_.itemHoverSpring[it->first] = 1.0f;
                    anyDrawerAnim = true;
                }
                ++it;
            } else {
                renderState_.itemHoverSpring[it->first] = it->second.value;
                anyDrawerAnim = true;
                ++it;
            }
        }

        // 3. Drive chips hover animation
        if (renderState_.hoverDriveIndex >= 0) {
            renderState_.driveHoverAnim.emplace(renderState_.hoverDriveIndex, 0.0f);
        }
        for (auto it = renderState_.driveHoverAnim.begin(); it != renderState_.driveHoverAnim.end();) {
            float target = (it->first == renderState_.hoverDriveIndex) ? 1.0f : 0.0f;
            float rate = (target > 0.5f) ? 22.0f : 13.0f;
            it->second += (target - it->second) * expFactor(rate);
            if (target == 0.0f && it->second < 0.004f) {
                it = renderState_.driveHoverAnim.erase(it);
                anyDrawerAnim = true;
            } else if (target == 1.0f && (1.0f - it->second) < 0.004f) {
                if (it->second != 1.0f) {
                    it->second = 1.0f;
                    anyDrawerAnim = true;
                }
                ++it;
            } else {
                anyDrawerAnim = true;
                ++it;
            }
        }

        // 4. Category hover fade animation
        if (!renderState_.hoverCategoryId.empty() &&
            renderState_.hoverCategoryId != renderState_.activeCategoryId) {
            renderState_.catHoverAnim.emplace(renderState_.hoverCategoryId, 0.0f);
        }
        for (auto it = renderState_.catHoverAnim.begin(); it != renderState_.catHoverAnim.end();) {
            float target = (it->first == renderState_.hoverCategoryId &&
                            it->first != renderState_.activeCategoryId)
                               ? 1.0f
                               : 0.0f;
            float rate = (target > 0.5f) ? 22.0f : 13.0f;
            it->second += (target - it->second) * expFactor(rate);
            if (target == 0.0f && it->second < 0.004f) {
                it = renderState_.catHoverAnim.erase(it);
                anyDrawerAnim = true;
            } else if (target == 1.0f && (1.0f - it->second) < 0.004f) {
                if (it->second != 1.0f) {
                    it->second = 1.0f;
                    anyDrawerAnim = true;
                }
                ++it;
            } else {
                anyDrawerAnim = true;
                ++it;
            }
        }

        // 5. Header buttons & "+ 新建分类" hover animations
        for (int i = 0; i < kHeaderButtonCount; ++i) {
            float target = (static_cast<int>(renderState_.hoverHeaderButton) == i) ? 1.0f : 0.0f;
            float& val = renderState_.headerBtnHoverAnim[i];
            if (std::fabs(target - val) > 0.004f) {
                val += (target - val) * expFactor(target > 0.5f ? 24.0f : 13.0f);
                if (std::fabs(target - val) <= 0.004f) {
                    val = target;
                }
                anyDrawerAnim = true;
            }
        }
        {
            float target = renderState_.hoverAddCategory ? 1.0f : 0.0f;
            if (std::fabs(target - renderState_.addCatHoverAnim) > 0.004f) {
                renderState_.addCatHoverAnim +=
                    (target - renderState_.addCatHoverAnim) * expFactor(target > 0.5f ? 22.0f : 13.0f);
                if (std::fabs(target - renderState_.addCatHoverAnim) <= 0.004f) {
                    renderState_.addCatHoverAnim = target;
                }
                anyDrawerAnim = true;
            }
        }

        // 6. Smooth momentum scrolling (grid & sidebar)
        float maxGrid = static_cast<float>(layout_.maxScrollOffset);
        targetScrollOffset_ = (std::max)(0.0f, (std::min)(targetScrollOffset_, maxGrid));
        if (std::fabs(targetScrollOffset_ - smoothScrollOffset_) > 0.35f) {
            smoothScrollOffset_ += (targetScrollOffset_ - smoothScrollOffset_) * expFactor(18.0f);
            int nextInt = static_cast<int>(std::lround(smoothScrollOffset_));
            if (nextInt != renderState_.scrollOffset) {
                renderState_.scrollOffset = nextInt;
                needRecalc = true;
                anyDrawerAnim = true;
            }
        } else if (smoothScrollOffset_ != targetScrollOffset_) {
            smoothScrollOffset_ = targetScrollOffset_;
            int nextInt = static_cast<int>(std::lround(smoothScrollOffset_));
            if (nextInt != renderState_.scrollOffset) {
                renderState_.scrollOffset = nextInt;
                needRecalc = true;
                anyDrawerAnim = true;
            }
        }

        float maxCat = static_cast<float>(layout_.maxCategoryScrollOffset);
        targetCatScrollOffset_ = (std::max)(0.0f, (std::min)(targetCatScrollOffset_, maxCat));
        if (std::fabs(targetCatScrollOffset_ - smoothCatScrollOffset_) > 0.35f) {
            smoothCatScrollOffset_ +=
                (targetCatScrollOffset_ - smoothCatScrollOffset_) * expFactor(18.0f);
            int nextInt = static_cast<int>(std::lround(smoothCatScrollOffset_));
            if (nextInt != renderState_.categoryScrollOffset) {
                renderState_.categoryScrollOffset = nextInt;
                needRecalc = true;
                anyDrawerAnim = true;
            }
        } else if (smoothCatScrollOffset_ != targetCatScrollOffset_) {
            smoothCatScrollOffset_ = targetCatScrollOffset_;
            int nextInt = static_cast<int>(std::lround(smoothCatScrollOffset_));
            if (nextInt != renderState_.categoryScrollOffset) {
                renderState_.categoryScrollOffset = nextInt;
                needRecalc = true;
                anyDrawerAnim = true;
            }
        }

        if (needRecalc) {
            RecalcLayout();
        }

        // 7. Gliding active category accent bar
        float targetBarY = -1.0f;
        for (const auto& slot : layout_.categorySlots) {
            if (slot.id == renderState_.activeCategoryId) {
                targetBarY = static_cast<float>(slot.rect.top);
                break;
            }
        }
        if (targetBarY >= 0.0f) {
            if (renderState_.activeCatIndicatorY < 0.0f) {
                renderState_.activeCatIndicatorY = targetBarY;
                anyDrawerAnim = true;
            } else if (std::fabs(targetBarY - renderState_.activeCatIndicatorY) > 0.4f) {
                renderState_.activeCatIndicatorY +=
                    (targetBarY - renderState_.activeCatIndicatorY) * expFactor(22.0f);
                if (std::fabs(targetBarY - renderState_.activeCatIndicatorY) <= 0.4f) {
                    renderState_.activeCatIndicatorY = targetBarY;
                }
                anyDrawerAnim = true;
            }
        } else {
            renderState_.activeCatIndicatorY = -1.0f;
        }
    }

    // 8. Smooth idle Floating Ball & Edge Pill hover transitions
    bool anyIndicatorAnim = false;
    if (animState_ == DrawerAnimState::Hidden) {
        if (store_.Settings().hideMode == HideMode::FloatingBall) {
            float target = ballHovered_ ? 1.0f : 0.0f;
            if (std::fabs(target - ballHoverAnim_) > 0.004f) {
                ballHoverAnim_ += (target - ballHoverAnim_) * expFactor(ballHovered_ ? 20.0f : 12.0f);
                if (std::fabs(target - ballHoverAnim_) <= 0.004f) {
                    ballHoverAnim_ = target;
                }
                UpdateFloatingBallLayered();
                anyIndicatorAnim = true;
            }
        } else {
            float target = edgeHovered_ ? 1.0f : 0.0f;
            if (std::fabs(target - edgeHoverAnim_) > 0.004f) {
                edgeHoverAnim_ += (target - edgeHoverAnim_) * expFactor(edgeHovered_ ? 20.0f : 12.0f);
                if (std::fabs(target - edgeHoverAnim_) <= 0.004f) {
                    edgeHoverAnim_ = target;
                }
                UpdateEdgePillLayered();
                anyIndicatorAnim = true;
            }
        }
    }

    if (anyDrawerAnim && drawerVisible) {
        drawerDirty_ = true;
        InvalidateRect(drawerHwnd_, nullptr, FALSE);
        UpdateWindow(drawerHwnd_);
    }

    if (!anyDrawerAnim && !anyIndicatorAnim) {
        KillTimer(drawerHwnd_, kTimerUiAnim);
        uiAnimRunning_ = false;
        if (animState_ != DrawerAnimState::Opening && animState_ != DrawerAnimState::Closing) {
            SetHighResTimerActive(false);
        }
    }
}

void AppController::StartAutoHideWatchdog() {
    if (!drawerHwnd_) {
        return;
    }
    watchdogPrevBtnDown_ = IsAnyMouseButtonDown();
    SetTimer(drawerHwnd_, kTimerAutoHideCheck, 40, nullptr);
}

void AppController::StopAutoHideWatchdog() {
    if (drawerHwnd_) {
        KillTimer(drawerHwnd_, kTimerAutoHideCheck);
    }
    watchdogPrevBtnDown_ = false;
}

void AppController::TriggerAutoHide() {
    if (renderState_.pinned || suppressAutoHide_ || inSizeMove_) {
        return;
    }
    if (animState_ == DrawerAnimState::Open || animState_ == DrawerAnimState::Opening) {
        lastAutoHideTick_ = GetTickCount64();
        HideDrawer(false);
    }
}

bool AppController::ShouldAutoHideForOutsideClick(const RECT& drawerRect, POINT screenPt) const {
    if (renderState_.pinned || suppressAutoHide_ || inSizeMove_ ||
        leftMouseDown_ || scrollDragTarget_ != ScrollDragTarget::None ||
        renderState_.isDraggingItem) {
        return false;
    }
    RECT padded = drawerRect;
    InflateRect(&padded, 4, 4);
    return !PtInRect(&padded, screenPt);
}

void AppController::CheckAutoHideWatchdog() {
    if (!drawerHwnd_ ||
        animState_ == DrawerAnimState::Hidden ||
        animState_ == DrawerAnimState::Closing) {
        StopAutoHideWatchdog();
        return;
    }

    const bool btnDown = IsAnyMouseButtonDown();
    if (renderState_.pinned || suppressAutoHide_ || inSizeMove_) {
        watchdogPrevBtnDown_ = btnDown;
        return;
    }

    HWND fg = GetForegroundWindow();
    if (fg == drawerHwnd_) {
        drawerHadForeground_ = true;
    } else if (drawerHadForeground_) {
        DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
        if (fgTid != GetCurrentThreadId()) {
            watchdogPrevBtnDown_ = btnDown;
            TriggerAutoHide();
            return;
        }
    }

    if (btnDown && !watchdogPrevBtnDown_ && GetCapture() != drawerHwnd_) {
        POINT pt{};
        RECT rc{};
        if (GetCursorPos(&pt) && GetWindowRect(drawerHwnd_, &rc) &&
            ShouldAutoHideForOutsideClick(rc, pt)) {
            watchdogPrevBtnDown_ = btnDown;
            TriggerAutoHide();
            return;
        }
    }

    watchdogPrevBtnDown_ = btnDown;
}

UINT AppController::RunDrawerPopupMenu(HMENU menu, POINT screenPt, bool autoHideIfDismissedOutside) {
    if (!menu || !drawerHwnd_) {
        return 0;
    }
    suppressAutoHide_ = true;
    UINT cmd = TrackPopupMenu(
        menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screenPt.x, screenPt.y, 0, drawerHwnd_, nullptr);
    suppressAutoHide_ = false;
    watchdogPrevBtnDown_ = IsAnyMouseButtonDown();

    if (animState_ == DrawerAnimState::Open || animState_ == DrawerAnimState::Opening) {
        if (cmd == 0) {
            POINT cur{};
            RECT rc{};
            GetCursorPos(&cur);
            GetWindowRect(drawerHwnd_, &rc);
            if (autoHideIfDismissedOutside && !renderState_.pinned &&
                (!PtInRect(&rc, cur) || GetForegroundWindow() != drawerHwnd_)) {
                TriggerAutoHide();
            } else if (IsWindowVisible(drawerHwnd_)) {
                drawerHadForeground_ = ForceForegroundWindow(drawerHwnd_);
            }
        } else if (IsWindowVisible(drawerHwnd_)) {
            drawerHadForeground_ = ForceForegroundWindow(drawerHwnd_);
        }
    }
    return cmd;
}

void AppController::ShowDrawer() {
    if (!drawerHwnd_) {
        return;
    }
    KillTimer(drawerHwnd_, kTimerIdleReclaim);
    KillTimer(edgeHwnd_, kTimerEdgeHover);

    if (animState_ == DrawerAnimState::Open || animState_ == DrawerAnimState::Opening) {
        drawerHadForeground_ = ForceForegroundWindow(drawerHwnd_);
        SetFocus(drawerHwnd_);
        return;
    }

    RECT work{};
    int openX = 0;
    int openY = 0;
    ApplySavedGeometryForOpen(work, openX, openY);

    int margin = ScalePx(12, dpi_);
    int closedX = (store_.Settings().dockSide == DockSide::Left)
                      ? (work.left - drawerW_ - margin)
                      : (work.right + margin);

    if (animState_ == DrawerAnimState::Closing) {
        RECT curRc{};
        GetWindowRect(drawerHwnd_, &curRc);
        animStartX_ = curRc.left;
    } else {
        animStartX_ = closedX;
    }
    animTargetX_ = openX;
    animState_ = DrawerAnimState::Opening;
    QueryPerformanceCounter(&animStartTime_);

    renderState_.hideMode = store_.Settings().hideMode;
    renderState_.dockSide = store_.Settings().dockSide;
    ApplyDrawerAppearance();
    ReloadBackgroundCache();
    renderState_.privateRamMB = GetProcessPrivateMemoryMB();
    renderState_.workingSetMB = GetProcessWorkingSetMB();
    RecalcLayout();
    smoothScrollOffset_ = static_cast<float>(renderState_.scrollOffset);
    targetScrollOffset_ = smoothScrollOffset_;
    smoothCatScrollOffset_ = static_cast<float>(renderState_.categoryScrollOffset);
    targetCatScrollOffset_ = smoothCatScrollOffset_;
    ballHoverAnim_ = 0.0f;
    edgeHoverAnim_ = 0.0f;
    drawerDirty_ = true;

    UpdateIdleIndicatorsVisibility();

    SetWindowPos(
        drawerHwnd_, HWND_TOPMOST,
        animStartX_, drawerY_, drawerW_, drawerH_,
        SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    drawerHadForeground_ = ForceForegroundWindow(drawerHwnd_);
    SetFocus(drawerHwnd_);
    StartAutoHideWatchdog();
    SetHighResTimerActive(true);
    SetTimer(drawerHwnd_, kTimerAnim, 4, nullptr);
}

void AppController::HideDrawer(bool immediate) {
    if (!drawerHwnd_ || animState_ == DrawerAnimState::Hidden) {
        return;
    }

    StopAutoHideWatchdog();
    drawerHadForeground_ = false;
    leftMouseDown_ = false;
    scrollDragTarget_ = ScrollDragTarget::None;
    renderState_.isDraggingItem = false;
    renderState_.dragItem = nullptr;

    if (immediate) {
        KillTimer(drawerHwnd_, kTimerAnim);
        KillTimer(drawerHwnd_, kTimerUiAnim);
        uiAnimRunning_ = false;
        SetHighResTimerActive(false);
        ClearTransientAnimations();
        animState_ = DrawerAnimState::Hidden;
        ShowWindow(drawerHwnd_, SW_HIDE);
        UpdateIdleIndicatorsVisibility();
        SetTimer(drawerHwnd_, kTimerIdleReclaim, 5000, nullptr);
        return;
    }

    HMONITOR mon = MonitorFromWindow(drawerHwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT work = GetTargetWorkArea();
    if (GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
    }
    int margin = ScalePx(12, dpi_);
    int closedX = (store_.Settings().dockSide == DockSide::Left)
                      ? (work.left - drawerW_ - margin)
                      : (work.right + margin);

    RECT curRc{};
    GetWindowRect(drawerHwnd_, &curRc);
    animStartX_ = curRc.left;
    animTargetX_ = closedX;
    animState_ = DrawerAnimState::Closing;
    QueryPerformanceCounter(&animStartTime_);
    SetHighResTimerActive(true);
    SetTimer(drawerHwnd_, kTimerAnim, 4, nullptr);
}

void AppController::ToggleDrawer() {
    if (animState_ == DrawerAnimState::Open || animState_ == DrawerAnimState::Opening) {
        HideDrawer(false);
    } else {
        ShowDrawer();
    }
}

void AppController::StepSlideAnimation() {
    if (animState_ != DrawerAnimState::Opening && animState_ != DrawerAnimState::Closing) {
        KillTimer(drawerHwnd_, kTimerAnim);
        if (!uiAnimRunning_) {
            SetHighResTimerActive(false);
        }
        return;
    }

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    double elapsed = static_cast<double>(now.QuadPart - animStartTime_.QuadPart) /
                     static_cast<double>(qpcFreq_.QuadPart);
    constexpr double kDurationSec = 0.19;
    double t = (std::max)(0.0, (std::min)(1.0, elapsed / kDurationSec));
    double eased = 1.0 - std::pow(1.0 - t, 3.0);

    int curX = animStartX_ + static_cast<int>(std::lround((animTargetX_ - animStartX_) * eased));
    SetWindowPos(
        drawerHwnd_, HWND_TOPMOST, curX, drawerY_, drawerW_, drawerH_,
        SWP_NOSIZE | SWP_NOACTIVATE);

    if (t >= 1.0) {
        KillTimer(drawerHwnd_, kTimerAnim);
        if (animState_ == DrawerAnimState::Opening) {
            animState_ = DrawerAnimState::Open;
        } else {
            animState_ = DrawerAnimState::Hidden;
            KillTimer(drawerHwnd_, kTimerUiAnim);
            uiAnimRunning_ = false;
            ClearTransientAnimations();
            ShowWindow(drawerHwnd_, SW_HIDE);
            UpdateIdleIndicatorsVisibility();
            SetTimer(drawerHwnd_, kTimerIdleReclaim, 5000, nullptr);
        }
        if (!uiAnimRunning_) {
            SetHighResTimerActive(false);
        }
    }
}

void AppController::OnDrawerPaint() {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(drawerHwnd_, &ps);
    if (!drawerSurface_.EnsureSize(drawerW_, drawerH_)) {
        EndPaint(drawerHwnd_, &ps);
        return;
    }
    if (drawerDirty_) {
        renderState_.privateRamMB = GetProcessPrivateMemoryMB();
        renderState_.workingSetMB = GetProcessWorkingSetMB();
        DrawerRenderer::RenderDrawer(drawerSurface_, store_, filteredItems_, renderState_, layout_);
        drawerDirty_ = false;
    }
    BitBlt(hdc, 0, 0, drawerW_, drawerH_, drawerSurface_.MemDC(), 0, 0, SRCCOPY);
    EndPaint(drawerHwnd_, &ps);
}

void AppController::OnDrawerMouseMove(POINT pt) {
    if (!drawerTrackingMouse_) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, drawerHwnd_, 0};
        TrackMouseEvent(&tme);
        drawerTrackingMouse_ = true;
    }

    if (scrollDragTarget_ != ScrollDragTarget::None) {
        UpdateScrollFromDragY(pt.y);
        return;
    }

    if (leftMouseDown_ && downItemIndex_ >= 0 &&
        downItemIndex_ < static_cast<int>(filteredItems_.size())) {
        int dx = pt.x - downPoint_.x;
        int dy = pt.y - downPoint_.y;
        if (!renderState_.isDraggingItem && (dx * dx + dy * dy >= 36)) {
            renderState_.isDraggingItem = true;
            renderState_.dragItem = filteredItems_[downItemIndex_];
        }
        if (renderState_.isDraggingItem) {
            renderState_.dragCursorClient = pt;
            std::string hitCat = layout_.HitTestCategory(pt);
            const Category* targetCat = !hitCat.empty() ? store_.FindCategory(hitCat) : nullptr;
            if (!targetCat || targetCat->isSpecialView) {
                hitCat.clear();
            }
            renderState_.dragTargetCategoryId = hitCat;
            MarkDirtyAndPaint();
            return;
        }
    }

    int newHoverItem = layout_.HitTestGridItem(pt);
    int newHoverDrive = layout_.HitTestDriveChip(pt);
    std::string newHoverCat = layout_.HitTestCategory(pt);
    HeaderButton newHoverBtn = layout_.HitTestHeaderButton(pt);
    bool newHoverAdd = layout_.HitTestAddCategory(pt);
    bool newHoverSearch = layout_.HitTestSearchBox(pt);

    if (newHoverItem != renderState_.hoverItemIndex ||
        newHoverDrive != renderState_.hoverDriveIndex ||
        newHoverCat != renderState_.hoverCategoryId ||
        newHoverBtn != renderState_.hoverHeaderButton ||
        newHoverAdd != renderState_.hoverAddCategory ||
        newHoverSearch != renderState_.hoverSearch) {
        bool searchChanged = (newHoverSearch != renderState_.hoverSearch);
        renderState_.hoverItemIndex = newHoverItem;
        renderState_.hoverDriveIndex = newHoverDrive;
        renderState_.hoverCategoryId = std::move(newHoverCat);
        renderState_.hoverHeaderButton = newHoverBtn;
        renderState_.hoverAddCategory = newHoverAdd;
        renderState_.hoverSearch = newHoverSearch;
        EnsureUiAnimRunning();
        if (searchChanged) {
            MarkDirtyAndPaint();
        }
    }
}

void AppController::OnDrawerLeftDown(POINT pt) {
    SetFocus(drawerHwnd_);

    HeaderButton btn = layout_.HitTestHeaderButton(pt);
    if (btn != HeaderButton::None) {
        switch (btn) {
        case HeaderButton::Pin:
            renderState_.pinned = !renderState_.pinned;
            MarkDirtyAndPaint();
            return;
        case HeaderButton::Background: {
            const RECT& btnRc = layout_.headerButtons[static_cast<int>(HeaderButton::Background)];
            POINT menuPt{btnRc.left, btnRc.bottom + ScalePx(4, dpi_)};
            ClientToScreen(drawerHwnd_, &menuPt);
            ShowBackgroundMenu(menuPt);
            return;
        }
        case HeaderButton::Mode:
            SwitchHideMode(
                store_.Settings().hideMode == HideMode::EdgeAutoHide
                    ? HideMode::FloatingBall
                    : HideMode::EdgeAutoHide);
            return;
        case HeaderButton::Dock:
            SwitchDockSide(
                store_.Settings().dockSide == DockSide::Left
                    ? DockSide::Right
                    : DockSide::Left);
            return;
        case HeaderButton::Refresh:
            RescanDesktop();
            return;
        default:
            break;
        }
    }

    if (layout_.HitTestSearchBox(pt)) {
        renderState_.searchFocused = true;
        MarkDirtyAndPaint();
        return;
    }

    int hitDrive = layout_.HitTestDriveChip(pt);
    if (hitDrive >= 0 && hitDrive < static_cast<int>(store_.DriveItems().size())) {
        store_.LaunchItem(store_.DriveItems()[hitDrive], false);
        if (!renderState_.pinned) {
            HideDrawer(false);
        }
        return;
    }

    if (layout_.HitTestAddCategory(pt)) {
        std::wstring newName;
        if (PromptCategoryName(L"新建分类", L"", newName) && !newName.empty()) {
            std::string createdId = store_.AddCategory(newName);
            if (!createdId.empty()) {
                ClearGridHoverAnimations();
                renderState_.activeCategoryId = createdId;
                renderState_.scrollOffset = 0;
                smoothScrollOffset_ = 0.0f;
                targetScrollOffset_ = 0.0f;
                RefreshFilteredItems();
                RecalcLayout();
                renderState_.categoryScrollOffset = layout_.maxCategoryScrollOffset;
                smoothCatScrollOffset_ = static_cast<float>(layout_.maxCategoryScrollOffset);
                targetCatScrollOffset_ = smoothCatScrollOffset_;
                RecalcLayout();
                EnsureUiAnimRunning();
                MarkDirtyAndPaint();
            }
        }
        return;
    }

    const int sbPad = ScalePx(5, dpi_);
    if (layout_.maxCategoryScrollOffset > 0 &&
        HitScrollbarTrack(pt, layout_.catScrollbarTrackRect, sbPad)) {
        scrollDragTarget_ = ScrollDragTarget::CategoryBar;
        if (pt.y >= layout_.catScrollbarThumbRect.top &&
            pt.y < layout_.catScrollbarThumbRect.bottom) {
            scrollDragGrabOffset_ = pt.y - layout_.catScrollbarThumbRect.top;
        } else {
            int thumbH = layout_.catScrollbarThumbRect.bottom - layout_.catScrollbarThumbRect.top;
            scrollDragGrabOffset_ = thumbH / 2;
            UpdateScrollFromDragY(pt.y);
        }
        SetCapture(drawerHwnd_);
        return;
    }

    if (layout_.maxScrollOffset > 0 &&
        HitScrollbarTrack(pt, layout_.scrollbarTrackRect, sbPad)) {
        scrollDragTarget_ = ScrollDragTarget::GridBar;
        if (pt.y >= layout_.scrollbarThumbRect.top &&
            pt.y < layout_.scrollbarThumbRect.bottom) {
            scrollDragGrabOffset_ = pt.y - layout_.scrollbarThumbRect.top;
        } else {
            int thumbH = layout_.scrollbarThumbRect.bottom - layout_.scrollbarThumbRect.top;
            scrollDragGrabOffset_ = thumbH / 2;
            UpdateScrollFromDragY(pt.y);
        }
        SetCapture(drawerHwnd_);
        return;
    }

    std::string hitCat = layout_.HitTestCategory(pt);
    if (!hitCat.empty()) {
        if (hitCat != renderState_.activeCategoryId) {
            ClearGridHoverAnimations();
            renderState_.activeCategoryId = hitCat;
            renderState_.scrollOffset = 0;
            smoothScrollOffset_ = 0.0f;
            targetScrollOffset_ = 0.0f;
            RefreshFilteredItems();
            RecalcLayout();
            EnsureUiAnimRunning();
            MarkDirtyAndPaint();
        }
        return;
    }

    int hitItem = layout_.HitTestGridItem(pt);
    if (hitItem >= 0) {
        if (hitItem < static_cast<int>(filteredItems_.size()) &&
            filteredItems_[hitItem] && filteredItems_[hitItem]->isVirtualItem) {
            // Virtual drive/recent-folder cards click directly without cross-category drag.
            leftMouseDown_ = true;
            downItemIndex_ = hitItem;
            downPoint_ = pt;
            SetCapture(drawerHwnd_);
            return;
        }
        leftMouseDown_ = true;
        downItemIndex_ = hitItem;
        downPoint_ = pt;
        SetCapture(drawerHwnd_);
    }
}

void AppController::OnDrawerLeftUp(POINT pt) {
    if (GetCapture() == drawerHwnd_) {
        ReleaseCapture();
    }
    if (scrollDragTarget_ != ScrollDragTarget::None) {
        scrollDragTarget_ = ScrollDragTarget::None;
        return;
    }
    bool wasDragging = renderState_.isDraggingItem;
    const ShortcutItem* dragged = renderState_.dragItem;
    std::string dropCat = renderState_.dragTargetCategoryId;

    leftMouseDown_ = false;
    scrollDragTarget_ = ScrollDragTarget::None;
    renderState_.isDraggingItem = false;
    renderState_.dragItem = nullptr;
    renderState_.dragTargetCategoryId.clear();

    if (wasDragging) {
        if (dragged && !dragged->isVirtualItem && !dropCat.empty()) {
            store_.MoveItemToCategory(dragged->id, dropCat);
            RefreshFilteredItems();
            RecalcLayout();
        }
        MarkDirtyAndPaint();
        downItemIndex_ = -1;
        return;
    }

    int hitItem = layout_.HitTestGridItem(pt);
    if (hitItem >= 0 && hitItem == downItemIndex_ &&
        hitItem < static_cast<int>(filteredItems_.size())) {
        const ShortcutItem* item = filteredItems_[hitItem];
        if (item) {
            bool recordVisit = (item->isDirectory && item->usagePercent < 0);
            std::wstring visitPath = item->fullPath;
            store_.LaunchItem(*item, false);
            if (recordVisit) {
                store_.RecordFolderVisit(visitPath, GetIconSizeForDpi());
                if (renderState_.activeCategoryId == "recent_folders") {
                    RefreshFilteredItems();
                    RecalcLayout();
                    MarkDirtyAndPaint();
                }
            }
            if (!renderState_.pinned) {
                HideDrawer(false);
            }
        }
    }
    downItemIndex_ = -1;
}

void AppController::OnDrawerRightUp(POINT pt) {
    POINT screenPt = pt;
    ClientToScreen(drawerHwnd_, &screenPt);

    int hitDrive = layout_.HitTestDriveChip(pt);
    if (hitDrive >= 0 && hitDrive < static_cast<int>(store_.DriveItems().size())) {
        ShowDriveContextMenu(screenPt, &store_.DriveItems()[hitDrive]);
        return;
    }

    int hitItem = layout_.HitTestGridItem(pt);
    if (hitItem >= 0 && hitItem < static_cast<int>(filteredItems_.size())) {
        ShowItemContextMenu(screenPt, filteredItems_[hitItem]);
        return;
    }

    std::string hitCat = layout_.HitTestCategory(pt);
    if (!hitCat.empty()) {
        const Category* cat = store_.FindCategory(hitCat);
        if (cat && !cat->isVirtualAll) {
            ShowCategoryContextMenu(screenPt, cat);
        }
        return;
    }

    ShowDrawerBlankContextMenu(screenPt);
}

void AppController::UpdateScrollFromDragY(int clientY) {
    auto dragTrack = [&](const RECT& track, const RECT& thumb, int maxOffset, int& offset) {
        if (maxOffset <= 0) {
            return false;
        }
        int trackTop = static_cast<int>(track.top);
        int trackBottom = static_cast<int>(track.bottom);
        int trackH = trackBottom - trackTop;
        int thumbH = static_cast<int>(thumb.bottom - thumb.top);
        int movableH = (std::max)(1, trackH - thumbH);
        int thumbTop = (std::max)(
            trackTop,
            (std::min)(clientY - scrollDragGrabOffset_, trackBottom - thumbH));
        int next = static_cast<int>(std::lround(
            static_cast<double>(thumbTop - trackTop) / movableH * maxOffset));
        next = (std::max)(0, (std::min)(next, maxOffset));
        if (next != offset) {
            offset = next;
            return true;
        }
        return false;
    };

    bool changed = false;
    if (scrollDragTarget_ == ScrollDragTarget::CategoryBar) {
        changed = dragTrack(
            layout_.catScrollbarTrackRect,
            layout_.catScrollbarThumbRect,
            layout_.maxCategoryScrollOffset,
            renderState_.categoryScrollOffset);
    } else if (scrollDragTarget_ == ScrollDragTarget::GridBar) {
        changed = dragTrack(
            layout_.scrollbarTrackRect,
            layout_.scrollbarThumbRect,
            layout_.maxScrollOffset,
            renderState_.scrollOffset);
    }
    if (changed) {
        if (scrollDragTarget_ == ScrollDragTarget::CategoryBar) {
            smoothCatScrollOffset_ = static_cast<float>(renderState_.categoryScrollOffset);
            targetCatScrollOffset_ = smoothCatScrollOffset_;
        } else if (scrollDragTarget_ == ScrollDragTarget::GridBar) {
            smoothScrollOffset_ = static_cast<float>(renderState_.scrollOffset);
            targetScrollOffset_ = smoothScrollOffset_;
        }
        RecalcLayout();
        MarkDirtyAndPaint();
    }
}

void AppController::OnDrawerMouseWheel(short delta, POINT clientPt) {
    if (clientPt.x < layout_.sidebarRect.right) {
        if (layout_.maxCategoryScrollOffset <= 0) {
            return;
        }
        float step = static_cast<float>(ScalePx(46, dpi_));
        float next = targetCatScrollOffset_ - static_cast<float>(delta) * step / static_cast<float>(WHEEL_DELTA);
        next = (std::max)(0.0f, (std::min)(next, static_cast<float>(layout_.maxCategoryScrollOffset)));
        if (next != targetCatScrollOffset_) {
            targetCatScrollOffset_ = next;
            EnsureUiAnimRunning();
        }
        return;
    }

    if (layout_.maxScrollOffset <= 0) {
        return;
    }
    float step = static_cast<float>(ScalePx(62, dpi_));
    float next = targetScrollOffset_ - static_cast<float>(delta) * step / static_cast<float>(WHEEL_DELTA);
    next = (std::max)(0.0f, (std::min)(next, static_cast<float>(layout_.maxScrollOffset)));
    if (next != targetScrollOffset_) {
        targetScrollOffset_ = next;
        EnsureUiAnimRunning();
    }
}

void AppController::OnDrawerDropFiles(HDROP hDrop) {
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    std::string targetCat = renderState_.activeCategoryId;
    if (targetCat == "all") {
        targetCat.clear();
    }
    bool added = false;
    for (UINT i = 0; i < count; ++i) {
        UINT chars = DragQueryFileW(hDrop, i, nullptr, 0);
        if (chars == 0) {
            continue;
        }
        std::wstring path(chars + 1, L'\0');
        DragQueryFileW(hDrop, i, &path[0], chars + 1);
        path.resize(chars);
        if (store_.AddExternalFile(path, targetCat, GetIconSizeForDpi())) {
            added = true;
        }
    }
    DragFinish(hDrop);
    if (added) {
        RefreshFilteredItems();
        RecalcLayout();
        MarkDirtyAndPaint();
    }
}

void AppController::ShowItemContextMenu(POINT screenPt, const ShortcutItem* item) {
    if (!item) {
        return;
    }
    // Copy item metadata locally because watcher messages can trigger rescan during TrackPopupMenu.
    ShortcutItem itemCopy = *item;
    itemCopy.icon.pixels.clear();

    HMENU menu = CreatePopupMenu();
    HMENU moveMenu = CreatePopupMenu();

    AppendMenuW(menu, MF_STRING, kCmdOpenItem, L"打开");
    if (!itemCopy.isDirectory) {
        AppendMenuW(menu, MF_STRING, kCmdRunAdmin, L"以管理员身份运行");
    }
    if (itemCopy.usagePercent < 0) {
        AppendMenuW(menu, MF_STRING, kCmdOpenLocation, L"打开所在位置");
    }

    std::vector<std::string> moveCatIds;
    if (itemCopy.usagePercent < 0) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        const auto& cats = store_.Categories();
        for (size_t i = 0; i < cats.size(); ++i) {
            if (cats[i].isSpecialView) {
                continue;
            }
            UINT flags = MF_STRING;
            if (!itemCopy.isVirtualItem && cats[i].id == itemCopy.categoryId) {
                flags |= MF_CHECKED;
            }
            AppendMenuW(moveMenu, flags, kCmdMoveCatBase + static_cast<UINT>(moveCatIds.size()), cats[i].name.c_str());
            moveCatIds.push_back(cats[i].id);
        }
        AppendMenuW(
            menu, MF_POPUP, reinterpret_cast<UINT_PTR>(moveMenu),
            itemCopy.isVirtualItem ? L"固定到分类" : L"移动到分类");
    } else {
        DestroyMenu(moveMenu);
    }

    if (itemCopy.isCustomAdded && !itemCopy.isVirtualItem) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kCmdRemoveCustom, L"从抽屉移除");
    }

    UINT cmd = RunDrawerPopupMenu(menu, screenPt, true);
    DestroyMenu(menu);

    if (cmd == kCmdOpenItem) {
        store_.LaunchItem(itemCopy, false);
        if (itemCopy.isDirectory && itemCopy.usagePercent < 0) {
            store_.RecordFolderVisit(itemCopy.fullPath, GetIconSizeForDpi());
            if (renderState_.activeCategoryId == "recent_folders") {
                RefreshFilteredItems();
                RecalcLayout();
                MarkDirtyAndPaint();
            }
        }
        if (!renderState_.pinned) {
            HideDrawer(false);
        }
    } else if (cmd == kCmdRunAdmin) {
        store_.LaunchItem(itemCopy, true);
        if (!renderState_.pinned) {
            HideDrawer(false);
        }
    } else if (cmd == kCmdOpenLocation) {
        store_.OpenItemLocation(itemCopy);
    } else if (cmd == kCmdRemoveCustom) {
        store_.RemoveCustomItem(itemCopy.id);
        RefreshFilteredItems();
        RecalcLayout();
        MarkDirtyAndPaint();
    } else if (cmd >= kCmdMoveCatBase &&
               cmd < kCmdMoveCatBase + static_cast<UINT>(moveCatIds.size())) {
        const std::string& targetCat = moveCatIds[cmd - kCmdMoveCatBase];
        if (itemCopy.isVirtualItem) {
            store_.AddExternalFile(itemCopy.fullPath, targetCat, GetIconSizeForDpi());
        } else {
            store_.MoveItemToCategory(itemCopy.id, targetCat);
        }
        RefreshFilteredItems();
        RecalcLayout();
        MarkDirtyAndPaint();
    }
}

void AppController::ShowDriveContextMenu(POINT screenPt, const ShortcutItem* drive) {
    if (!drive) {
        return;
    }
    ShortcutItem driveCopy = *drive;
    driveCopy.icon.pixels.clear();

    HMENU menu = CreatePopupMenu();
    std::wstring openLabel = L"打开 " + driveCopy.fullPath;
    AppendMenuW(menu, MF_STRING, kCmdOpenItem, openLabel.c_str());
    AppendMenuW(menu, MF_STRING, kCmdViewAllDrives, L"切换到「本地磁盘」视图");

    UINT cmd = RunDrawerPopupMenu(menu, screenPt, true);
    DestroyMenu(menu);

    if (cmd == kCmdOpenItem) {
        store_.LaunchItem(driveCopy, false);
        if (!renderState_.pinned) {
            HideDrawer(false);
        }
    } else if (cmd == kCmdViewAllDrives) {
        renderState_.activeCategoryId = "drives";
        renderState_.scrollOffset = 0;
        RefreshFilteredItems();
        RecalcLayout();
        MarkDirtyAndPaint();
    }
}

void AppController::ShowCategoryContextMenu(POINT screenPt, const Category* cat) {
    if (!cat || cat->isVirtualAll) {
        return;
    }
    std::string catId = cat->id;
    std::wstring catName = cat->name;
    bool isSystem = cat->isSystem;

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kCmdRenameCategory, L"重命名分类");
    if (!isSystem) {
        AppendMenuW(menu, MF_STRING, kCmdDeleteCategory, L"删除分类");
    }

    UINT cmd = RunDrawerPopupMenu(menu, screenPt, true);
    DestroyMenu(menu);

    if (cmd == kCmdRenameCategory) {
        std::wstring newName;
        if (PromptCategoryName(L"重命名分类", catName, newName) && !newName.empty()) {
            store_.RenameCategory(catId, newName);
            MarkDirtyAndPaint();
        }
    } else if (cmd == kCmdDeleteCategory && !isSystem) {
        if (store_.DeleteCategory(catId)) {
            if (renderState_.activeCategoryId == catId) {
                renderState_.activeCategoryId = "all";
                renderState_.scrollOffset = 0;
            }
            RefreshFilteredItems();
            RecalcLayout();
            MarkDirtyAndPaint();
        }
    }
}

void AppController::ShowTrayContextMenu() {
    POINT pt{};
    GetCursorPos(&pt);

    HMENU menu = CreatePopupMenu();
    bool isOpen = (animState_ == DrawerAnimState::Open || animState_ == DrawerAnimState::Opening);
    AppendMenuW(menu, MF_STRING, kCmdTrayToggle, isOpen ? L"收起抽屉 (Alt+Space)" : L"展开抽屉 (Alt+Space)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(
        menu,
        MF_STRING | (store_.Settings().hideMode == HideMode::EdgeAutoHide ? MF_CHECKED : 0),
        kCmdTrayModeEdge,
        L"隐藏方式：贴边自动隐藏");
    AppendMenuW(
        menu,
        MF_STRING | (store_.Settings().hideMode == HideMode::FloatingBall ? MF_CHECKED : 0),
        kCmdTrayModeBall,
        L"隐藏方式：桌面悬浮球");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(
        menu,
        MF_STRING | (store_.Settings().dockSide == DockSide::Left ? MF_CHECKED : 0),
        kCmdTrayDockLeft,
        L"停靠位置：屏幕左侧");
    AppendMenuW(
        menu,
        MF_STRING | (store_.Settings().dockSide == DockSide::Right ? MF_CHECKED : 0),
        kCmdTrayDockRight,
        L"停靠位置：屏幕右侧");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdBgChoose, L"更换背景图片...");
    AppendWindowOpacitySubmenu(menu);
    if (!store_.Settings().backgroundImagePath.empty()) {
        AppendMenuW(menu, MF_STRING, kCmdBgClear, L"恢复默认纯毛玻璃");
    }
    AppendMenuW(menu, MF_STRING, kCmdResetGeometry, L"重置窗口位置与大小");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdTrayRefresh, L"刷新桌面快捷方式");
    AppendMenuW(menu, MF_STRING, kCmdTrayExit, L"退出 DeskDrawer");

    ForceForegroundWindow(drawerHwnd_);
    UINT cmd = RunDrawerPopupMenu(menu, pt, isOpen);
    DestroyMenu(menu);

    if (HandleWindowOpacityCommand(cmd)) {
        return;
    }

    switch (cmd) {
    case kCmdTrayToggle:
        ToggleDrawer();
        break;
    case kCmdTrayModeEdge:
        SwitchHideMode(HideMode::EdgeAutoHide);
        break;
    case kCmdTrayModeBall:
        SwitchHideMode(HideMode::FloatingBall);
        break;
    case kCmdTrayDockLeft:
        SwitchDockSide(DockSide::Left);
        break;
    case kCmdTrayDockRight:
        SwitchDockSide(DockSide::Right);
        break;
    case kCmdBgChoose:
        PickBackgroundImage();
        break;
    case kCmdBgClear:
        ClearBackgroundImage();
        break;
    case kCmdResetGeometry:
        ResetWindowGeometry();
        break;
    case kCmdTrayRefresh:
        RescanDesktop();
        break;
    case kCmdTrayExit:
        PostQuitMessage(0);
        break;
    default:
        break;
    }
}

bool AppController::PromptCategoryName(
    const std::wstring& title,
    const std::wstring& initialText,
    std::wstring& outName) {
    PromptDialogState state;

    RECT ownerRc{};
    if (drawerHwnd_ && IsWindowVisible(drawerHwnd_)) {
        GetWindowRect(drawerHwnd_, &ownerRc);
    } else {
        ownerRc = GetTargetWorkArea();
    }

    int dlgW = ScalePx(310, dpi_);
    int dlgH = ScalePx(134, dpi_);
    int dlgX = ownerRc.left + ((ownerRc.right - ownerRc.left) - dlgW) / 2;
    int dlgY = ownerRc.top + ((ownerRc.bottom - ownerRc.top) - dlgH) / 2;

    suppressAutoHide_ = true;
    EnableWindow(drawerHwnd_, FALSE);

    state.hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kPromptWindowClass,
        title.c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        dlgX, dlgY, dlgW, dlgH,
        drawerHwnd_,
        nullptr,
        hInstance_,
        &state);

    if (!state.hwnd) {
        EnableWindow(drawerHwnd_, TRUE);
        suppressAutoHide_ = false;
        return false;
    }

    HFONT uiFont = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

    HWND label = CreateWindowExW(
        0, L"STATIC", L"请输入分类名称：",
        WS_CHILD | WS_VISIBLE,
        ScalePx(14, dpi_), ScalePx(12, dpi_), dlgW - ScalePx(28, dpi_), ScalePx(20, dpi_),
        state.hwnd, nullptr, hInstance_, nullptr);
    SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont), TRUE);

    state.editHwnd = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"EDIT", initialText.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        ScalePx(14, dpi_), ScalePx(36, dpi_), dlgW - ScalePx(36, dpi_), ScalePx(24, dpi_),
        state.hwnd, nullptr, hInstance_, nullptr);
    SendMessageW(state.editHwnd, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont), TRUE);

    int btnW = ScalePx(76, dpi_);
    int btnH = ScalePx(26, dpi_);
    HWND okBtn = CreateWindowExW(
        0, L"BUTTON", L"确定",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        dlgW - ScalePx(22, dpi_) - btnW * 2 - ScalePx(8, dpi_),
        ScalePx(72, dpi_), btnW, btnH,
        state.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDOK)), hInstance_, nullptr);
    SendMessageW(okBtn, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont), TRUE);

    HWND cancelBtn = CreateWindowExW(
        0, L"BUTTON", L"取消",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        dlgW - ScalePx(22, dpi_) - btnW,
        ScalePx(72, dpi_), btnW, btnH,
        state.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDCANCEL)), hInstance_, nullptr);
    SendMessageW(cancelBtn, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont), TRUE);

    ShowWindow(state.hwnd, SW_SHOW);
    SetFocus(state.editHwnd);
    SendMessageW(state.editHwnd, EM_SETSEL, 0, -1);

    MSG msg{};
    while (!state.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(state.hwnd, WM_COMMAND, IDOK, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(state.hwnd, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(state.hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    DestroyWindow(state.hwnd);
    EnableWindow(drawerHwnd_, TRUE);
    drawerHadForeground_ = ForceForegroundWindow(drawerHwnd_);
    SetFocus(drawerHwnd_);
    watchdogPrevBtnDown_ = IsAnyMouseButtonDown();
    suppressAutoHide_ = false;

    if (state.accepted) {
        outName = state.text;
        return true;
    }
    return false;
}

void AppController::SwitchHideMode(HideMode mode) {
    store_.MutableSettings().hideMode = mode;
    renderState_.hideMode = mode;
    store_.SaveConfig();
    UpdateIdleIndicatorsVisibility();
    MarkDirtyAndPaint();
}

void AppController::SwitchDockSide(DockSide side) {
    auto& settings = store_.MutableSettings();
    settings.dockSide = side;
    settings.useCustomPosition = false;
    renderState_.dockSide = side;
    store_.SaveConfig();

    if (animState_ == DrawerAnimState::Open || animState_ == DrawerAnimState::Opening) {
        RECT work{};
        int openX = 0;
        int openY = 0;
        ApplySavedGeometryForOpen(work, openX, openY);
        animState_ = DrawerAnimState::Open;
        KillTimer(drawerHwnd_, kTimerAnim);
        SetWindowPos(drawerHwnd_, HWND_TOPMOST, openX, openY, drawerW_, drawerH_, SWP_NOACTIVATE);
        RecalcLayout();
    } else {
        UpdateIdleIndicatorsVisibility();
    }
    MarkDirtyAndPaint();
}

void AppController::RescanDesktop() {
    int iconSz = GetIconSizeForDpi();
    store_.ScanDesktop(iconSz);
    store_.ScanDrives(iconSz);
    store_.ScanRecentFolders(iconSz);
    RefreshFilteredItems();
    RecalcLayout();
    MarkDirtyAndPaint();
}

void AppController::RescanDrives() {
    store_.ScanDrives(GetIconSizeForDpi());
    RefreshFilteredItems();
    RecalcLayout();
    MarkDirtyAndPaint();
}

void AppController::RescanRecentFolders() {
    store_.ScanRecentFolders(GetIconSizeForDpi());
    if (renderState_.activeCategoryId == "recent_folders") {
        RefreshFilteredItems();
    }
    RecalcLayout();
    MarkDirtyAndPaint();
}

void AppController::ReloadBackgroundCache() {
    const auto& path = store_.Settings().backgroundImagePath;
    if (path.empty()) {
        bgImageCache_.pixels.clear();
        bgImageCache_.pixels.shrink_to_fit();
        bgImageCache_.width = 0;
        bgImageCache_.height = 0;
        renderState_.backgroundImage = nullptr;
        renderState_.hasCustomBackground = false;
        return;
    }

    const int imgAlpha = (store_.Settings().windowOpacity == 0) ? 65 : 100;
    IconBitmap loaded = DesktopStore::LoadBackgroundImagePARGB(path, drawerW_, drawerH_, imgAlpha);
    if (!loaded.pixels.empty()) {
        bgImageCache_ = std::move(loaded);
        renderState_.backgroundImage = &bgImageCache_;
        renderState_.hasCustomBackground = true;
    } else {
        bgImageCache_.pixels.clear();
        bgImageCache_.pixels.shrink_to_fit();
        bgImageCache_.width = 0;
        bgImageCache_.height = 0;
        renderState_.backgroundImage = nullptr;
        renderState_.hasCustomBackground = false;
    }
}

void AppController::PickBackgroundImage() {
    wchar_t fileBuf[MAX_PATH * 2]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = (drawerHwnd_ && IsWindowVisible(drawerHwnd_)) ? drawerHwnd_ : nullptr;
    ofn.lpstrFilter = L"图片文件 (*.png;*.jpg;*.jpeg;*.bmp;*.gif)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrTitle = L"选择抽屉背景图片";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    suppressAutoHide_ = true;
    BOOL picked = GetOpenFileNameW(&ofn);
    if (drawerHwnd_ && IsWindowVisible(drawerHwnd_)) {
        drawerHadForeground_ = ForceForegroundWindow(drawerHwnd_);
        SetFocus(drawerHwnd_);
    }
    watchdogPrevBtnDown_ = IsAnyMouseButtonDown();
    suppressAutoHide_ = false;
    if (!picked || fileBuf[0] == L'\0') {
        return;
    }

    const int imgAlpha = (store_.Settings().windowOpacity == 0) ? 65 : 100;
    IconBitmap probe = DesktopStore::LoadBackgroundImagePARGB(fileBuf, drawerW_, drawerH_, imgAlpha);
    if (probe.pixels.empty()) {
        suppressAutoHide_ = true;
        MessageBoxW(
            drawerHwnd_,
            L"无法加载所选图片，请选择有效的 PNG、JPG、BMP 或 GIF 图片。",
            L"DeskDrawer",
            MB_ICONWARNING | MB_OK);
        watchdogPrevBtnDown_ = IsAnyMouseButtonDown();
        suppressAutoHide_ = false;
        return;
    }

    store_.MutableSettings().backgroundImagePath = fileBuf;
    store_.SaveConfig();
    bgImageCache_ = std::move(probe);
    renderState_.backgroundImage = &bgImageCache_;
    renderState_.hasCustomBackground = true;
    MarkDirtyAndPaint();
}

void AppController::ApplyDrawerAppearance() {
    renderState_.useOpaquePanelBase = (store_.Settings().windowOpacity > 0);
    ApplyWindowOpacity(drawerHwnd_, renderState_.darkMode, store_.Settings().windowOpacity);
}

void AppController::SetWindowOpacity(int opacityPercent) {
    int next = (opacityPercent <= 0) ? 0 : (std::max)(20, (std::min)(100, opacityPercent));
    int prev = store_.Settings().windowOpacity;
    if (prev == next) {
        return;
    }

    store_.MutableSettings().windowOpacity = next;
    store_.SaveConfig();
    ApplyDrawerAppearance();

    if (!store_.Settings().backgroundImagePath.empty() && ((prev == 0) != (next == 0))) {
        ReloadBackgroundCache();
    }
    drawerDirty_ = true;
    if (drawerHwnd_ && IsWindowVisible(drawerHwnd_)) {
        RedrawWindow(
            drawerHwnd_, nullptr, nullptr,
            RDW_INVALIDATE | RDW_UPDATENOW | RDW_FRAME);
    } else {
        MarkDirtyAndPaint();
    }
}

void AppController::AppendWindowOpacitySubmenu(HMENU parentMenu) const {
    if (!parentMenu) {
        return;
    }
    int op = store_.Settings().windowOpacity;
    HMENU opacityMenu = CreatePopupMenu();
    AppendMenuW(
        opacityMenu, MF_STRING | (op == 0 ? MF_CHECKED : 0),
        kCmdWinOpacityGlass, L"原生毛玻璃（系统亚克力）");
    AppendMenuW(opacityMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(
        opacityMenu, MF_STRING | (op > 0 && op <= 40 ? MF_CHECKED : 0),
        kCmdWinOpacity30, L"30%（高透明）");
    AppendMenuW(
        opacityMenu, MF_STRING | (op > 40 && op <= 60 ? MF_CHECKED : 0),
        kCmdWinOpacity50, L"50%（半透明）");
    AppendMenuW(
        opacityMenu, MF_STRING | (op > 60 && op <= 78 ? MF_CHECKED : 0),
        kCmdWinOpacity70, L"70%（轻透明 · 推荐）");
    AppendMenuW(
        opacityMenu, MF_STRING | (op > 78 && op < 95 ? MF_CHECKED : 0),
        kCmdWinOpacity85, L"85%（微透明）");
    AppendMenuW(
        opacityMenu, MF_STRING | (op >= 95 ? MF_CHECKED : 0),
        kCmdWinOpacity100, L"100%（完全不透明）");

    std::wstring title = (op <= 0)
                             ? L"窗口透明度（当前：毛玻璃）"
                             : (L"窗口透明度（当前：" + std::to_wstring(op) + L"%）");
    AppendMenuW(parentMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(opacityMenu), title.c_str());
}

bool AppController::HandleWindowOpacityCommand(UINT cmd) {
    switch (cmd) {
    case kCmdWinOpacityGlass:
        SetWindowOpacity(0);
        return true;
    case kCmdWinOpacity30:
        SetWindowOpacity(30);
        return true;
    case kCmdWinOpacity50:
        SetWindowOpacity(50);
        return true;
    case kCmdWinOpacity70:
        SetWindowOpacity(70);
        return true;
    case kCmdWinOpacity85:
        SetWindowOpacity(85);
        return true;
    case kCmdWinOpacity100:
        SetWindowOpacity(100);
        return true;
    default:
        return false;
    }
}

void AppController::ClearBackgroundImage() {
    if (store_.Settings().backgroundImagePath.empty()) {
        return;
    }
    store_.MutableSettings().backgroundImagePath.clear();
    store_.SaveConfig();
    ReloadBackgroundCache();
    MarkDirtyAndPaint();
}

void AppController::ResetWindowGeometry() {
    auto& settings = store_.MutableSettings();
    settings.drawerWidthDip = 700;
    settings.drawerHeightDip = 460;
    settings.useCustomPosition = false;
    settings.customX = 0;
    settings.customY = 0;
    store_.SaveConfig();

    if (animState_ == DrawerAnimState::Open || animState_ == DrawerAnimState::Opening) {
        RECT work{};
        int openX = 0;
        int openY = 0;
        ApplySavedGeometryForOpen(work, openX, openY);
        animState_ = DrawerAnimState::Open;
        KillTimer(drawerHwnd_, kTimerAnim);
        SetWindowPos(drawerHwnd_, HWND_TOPMOST, openX, openY, drawerW_, drawerH_, SWP_NOACTIVATE);
        ReloadBackgroundCache();
        RecalcLayout();
        MarkDirtyAndPaint();
    } else {
        UpdateIdleIndicatorsVisibility();
    }
}

void AppController::ShowBackgroundMenu(POINT screenPt) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kCmdBgChoose, L"选择背景图片...");

    bool hasBg = !store_.Settings().backgroundImagePath.empty();
    AppendWindowOpacitySubmenu(menu);

    if (hasBg) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kCmdBgClear, L"恢复默认纯毛玻璃");
    }

    UINT cmd = RunDrawerPopupMenu(menu, screenPt, true);
    DestroyMenu(menu);

    if (HandleWindowOpacityCommand(cmd)) {
        return;
    }

    switch (cmd) {
    case kCmdBgChoose:
        PickBackgroundImage();
        break;
    case kCmdBgClear:
        ClearBackgroundImage();
        break;
    default:
        break;
    }
}

void AppController::ShowDrawerBlankContextMenu(POINT screenPt) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kCmdBgChoose, L"更换背景图片...");
    AppendWindowOpacitySubmenu(menu);

    if (!store_.Settings().backgroundImagePath.empty()) {
        AppendMenuW(menu, MF_STRING, kCmdBgClear, L"恢复默认纯毛玻璃");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdResetGeometry, L"重置窗口位置与大小");
    AppendMenuW(menu, MF_STRING, kCmdTrayRefresh, L"刷新桌面快捷方式");

    UINT cmd = RunDrawerPopupMenu(menu, screenPt, true);
    DestroyMenu(menu);

    if (HandleWindowOpacityCommand(cmd)) {
        return;
    }

    switch (cmd) {
    case kCmdBgChoose:
        PickBackgroundImage();
        break;
    case kCmdBgClear:
        ClearBackgroundImage();
        break;
    case kCmdResetGeometry:
        ResetWindowGeometry();
        break;
    case kCmdTrayRefresh:
        RescanDesktop();
        break;
    default:
        break;
    }
}

LRESULT AppController::HitTestDrawerNonClient(POINT screenPt) const {
    if (!drawerHwnd_) {
        return HTCLIENT;
    }
    if (animState_ == DrawerAnimState::Opening || animState_ == DrawerAnimState::Closing ||
        renderState_.isDraggingItem) {
        return HTCLIENT;
    }

    POINT pt = screenPt;
    ScreenToClient(drawerHwnd_, &pt);

    const int border = ScalePx(7, dpi_);
    const int corner = ScalePx(12, dpi_);
    if (pt.x >= drawerW_ - corner && pt.y >= drawerH_ - corner) {
        return HTBOTTOMRIGHT;
    }

    bool left = pt.x >= 0 && pt.x < border;
    bool right = pt.x >= drawerW_ - border && pt.x < drawerW_;
    bool top = pt.y >= 0 && pt.y < border;
    bool bottom = pt.y >= drawerH_ - border && pt.y < drawerH_;

    if (top && left) return HTTOPLEFT;
    if (top && right) return HTTOPRIGHT;
    if (bottom && left) return HTBOTTOMLEFT;
    if (bottom && right) return HTBOTTOMRIGHT;
    if (left) return HTLEFT;
    if (right) return HTRIGHT;
    if (top) return HTTOP;
    if (bottom) return HTBOTTOM;

    if (layout_.HitTestDragCaption(pt)) {
        return HTCAPTION;
    }
    return HTCLIENT;
}

LRESULT CALLBACK AppController::DrawerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<AppController*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<AppController*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) {
            self->drawerHwnd_ = hwnd;
        }
    }
    if (self) {
        return self->HandleDrawerMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK AppController::EdgeWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<AppController*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<AppController*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) {
            self->edgeHwnd_ = hwnd;
        }
    }
    if (self) {
        return self->HandleEdgeMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK AppController::BallWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<AppController*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<AppController*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) {
            self->ballHwnd_ = hwnd;
        }
    }
    if (self) {
        return self->HandleBallMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT AppController::HandleDrawerMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wParam == TRUE) {
            return 0;
        }
        break;
    case WM_NCHITTEST:
        return HitTestDrawerNonClient({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
    case WM_NCLBUTTONDBLCLK:
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        if (mmi) {
            RECT work = GetTargetWorkArea();
            if (drawerHwnd_) {
                HMONITOR mon = MonitorFromWindow(drawerHwnd_, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(mon, &mi)) {
                    work = mi.rcWork;
                }
            }
            mmi->ptMinTrackSize.x = ScalePx(460, dpi_);
            mmi->ptMinTrackSize.y = ScalePx(320, dpi_);
            mmi->ptMaxTrackSize.x = (std::max)(
                mmi->ptMinTrackSize.x, static_cast<LONG>(work.right - work.left));
            mmi->ptMaxTrackSize.y = (std::max)(
                mmi->ptMinTrackSize.y, static_cast<LONG>(work.bottom - work.top));
        }
        return 0;
    }
    case WM_ENTERSIZEMOVE:
        inSizeMove_ = true;
        KillTimer(drawerHwnd_, kTimerAnim);
        animState_ = DrawerAnimState::Open;
        return 0;
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            int newW = static_cast<int>(LOWORD(lParam));
            int newH = static_cast<int>(HIWORD(lParam));
            if (newW > 0 && newH > 0 && (newW != drawerW_ || newH != drawerH_)) {
                drawerW_ = newW;
                drawerH_ = newH;
                RecalcLayout();
                drawerDirty_ = true;
                InvalidateRect(drawerHwnd_, nullptr, FALSE);
                if (inSizeMove_) {
                    UpdateWindow(drawerHwnd_);
                }
            }
        }
        return 0;
    case WM_MOVE:
        if (inSizeMove_) {
            RECT rc{};
            if (GetWindowRect(drawerHwnd_, &rc)) {
                drawerOpenX_ = rc.left;
                drawerY_ = rc.top;
            }
        }
        return 0;
    case WM_EXITSIZEMOVE:
        inSizeMove_ = false;
        SyncGeometryFromCurrentRect(true);
        watchdogPrevBtnDown_ = IsAnyMouseButtonDown();
        if (GetForegroundWindow() == drawerHwnd_) {
            drawerHadForeground_ = true;
        } else {
            TriggerAutoHide();
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        OnDrawerPaint();
        return 0;
    case WM_TIMER:
        if (wParam == kTimerAutoHideCheck) {
            CheckAutoHideWatchdog();
            return 0;
        }
        if (wParam == kTimerAnim) {
            StepSlideAnimation();
            return 0;
        }
        if (wParam == kTimerUiAnim) {
            StepUiAnimations();
            return 0;
        }
        if (wParam == kTimerIdleReclaim) {
            KillTimer(drawerHwnd_, kTimerIdleReclaim);
            if (animState_ == DrawerAnimState::Hidden) {
                ClearTransientAnimations();
                drawerSurface_.Release();
                bgImageCache_.pixels.clear();
                bgImageCache_.pixels.shrink_to_fit();
                bgImageCache_.width = 0;
                bgImageCache_.height = 0;
                renderState_.backgroundImage = nullptr;
                TrimWorkingSetOnce();
            }
            return 0;
        }
        break;
    case WM_HOTKEY:
        if (wParam == kHotkeyToggleId) {
            ToggleDrawer();
            return 0;
        }
        break;
    case kMsgToggleDrawer:
        ToggleDrawer();
        return 0;
    case kMsgDesktopChanged:
        RescanDesktop();
        return 0;
    case kMsgRecentChanged:
        RescanRecentFolders();
        return 0;
    case WM_DEVICECHANGE:
        if (wParam == DBT_DEVICEARRIVAL || wParam == DBT_DEVICEREMOVECOMPLETE) {
            RescanDrives();
        }
        return 0;
    case kMsgTrayIcon:
        if (LOWORD(lParam) == WM_LBUTTONUP) {
            if (animState_ == DrawerAnimState::Closing ||
                (GetTickCount64() - lastAutoHideTick_ < 350)) {
                return 0;
            }
            ToggleDrawer();
        } else if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) {
            ShowTrayContextMenu();
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wParam) != WA_INACTIVE) {
            drawerHadForeground_ = true;
        } else {
            HWND nextHwnd = reinterpret_cast<HWND>(lParam);
            DWORD nextTid = nextHwnd ? GetWindowThreadProcessId(nextHwnd, nullptr) : 0;
            if (nextTid != GetCurrentThreadId()) {
                TriggerAutoHide();
            }
        }
        return 0;
    case WM_ACTIVATEAPP:
        if (wParam == FALSE) {
            TriggerAutoHide();
        }
        return 0;
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        leftMouseDown_ = false;
        scrollDragTarget_ = ScrollDragTarget::None;
        renderState_.isDraggingItem = false;
        renderState_.dragItem = nullptr;
        renderState_.dragTargetCategoryId.clear();
        downItemIndex_ = -1;
        return 0;
    case WM_MOUSEMOVE:
        OnDrawerMouseMove({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_MOUSELEAVE:
        drawerTrackingMouse_ = false;
        renderState_.hoverItemIndex = -1;
        renderState_.hoverDriveIndex = -1;
        renderState_.hoverCategoryId.clear();
        renderState_.hoverHeaderButton = HeaderButton::None;
        renderState_.hoverAddCategory = false;
        renderState_.hoverSearch = false;
        EnsureUiAnimRunning();
        return 0;
    case WM_LBUTTONDOWN:
        OnDrawerLeftDown({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_LBUTTONUP:
        OnDrawerLeftUp({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_RBUTTONUP:
        OnDrawerRightUp({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_MOUSEWHEEL: {
        POINT wheelPt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(drawerHwnd_, &wheelPt);
        OnDrawerMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam), wheelPt);
        return 0;
    }
    case WM_DROPFILES:
        OnDrawerDropFiles(reinterpret_cast<HDROP>(wParam));
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            if (!renderState_.searchQuery.empty()) {
                ClearGridHoverAnimations();
                renderState_.searchQuery.clear();
                renderState_.scrollOffset = 0;
                smoothScrollOffset_ = 0.0f;
                targetScrollOffset_ = 0.0f;
                RefreshFilteredItems();
                RecalcLayout();
                MarkDirtyAndPaint();
            } else {
                HideDrawer(false);
            }
            return 0;
        }
        if (wParam == VK_RETURN) {
            if (!filteredItems_.empty() && filteredItems_[0]) {
                store_.LaunchItem(*filteredItems_[0], false);
                if (!renderState_.pinned) {
                    HideDrawer(false);
                }
            }
            return 0;
        }
        if (wParam == VK_BACK && !renderState_.searchQuery.empty()) {
            ClearGridHoverAnimations();
            renderState_.searchQuery.pop_back();
            renderState_.scrollOffset = 0;
            smoothScrollOffset_ = 0.0f;
            targetScrollOffset_ = 0.0f;
            RefreshFilteredItems();
            RecalcLayout();
            MarkDirtyAndPaint();
            return 0;
        }
        break;
    case WM_CHAR: {
        wchar_t ch = static_cast<wchar_t>(wParam);
        if (ch >= 32 && ch != 127) {
            ClearGridHoverAnimations();
            renderState_.searchFocused = true;
            renderState_.searchQuery.push_back(ch);
            renderState_.scrollOffset = 0;
            smoothScrollOffset_ = 0.0f;
            targetScrollOffset_ = 0.0f;
            RefreshFilteredItems();
            RecalcLayout();
            MarkDirtyAndPaint();
        }
        return 0;
    }
    case WM_SETTINGCHANGE:
        renderState_.darkMode = IsSystemDarkTheme();
        ApplyDrawerAppearance();
        UpdateEdgePillLayered();
        UpdateFloatingBallLayered();
        MarkDirtyAndPaint();
        return 0;
    case WM_DPICHANGED: {
        dpi_ = HIWORD(wParam);
        if (dpi_ < 96) {
            dpi_ = GetWindowDpi(drawerHwnd_);
        }
        const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
        if (suggested) {
            drawerW_ = suggested->right - suggested->left;
            drawerH_ = suggested->bottom - suggested->top;
            drawerOpenX_ = suggested->left;
            drawerY_ = suggested->top;
            SetWindowPos(
                drawerHwnd_, nullptr,
                suggested->left, suggested->top, drawerW_, drawerH_,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        ReloadBackgroundCache();
        RescanDesktop();
        PositionEdgePill();
        PositionFloatingBall();
        UpdateEdgePillLayered();
        UpdateFloatingBallLayered();
        return 0;
    }
    case WM_DESTROY:
        return 0;
    default:
        break;
    }
    return DefWindowProcW(drawerHwnd_, msg, wParam, lParam);
}

LRESULT AppController::HandleEdgeMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_MOUSEMOVE:
        if (!edgeTrackingMouse_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, edgeHwnd_, 0};
            TrackMouseEvent(&tme);
            edgeTrackingMouse_ = true;
            edgeHovered_ = true;
            EnsureUiAnimRunning();
            SetTimer(edgeHwnd_, kTimerEdgeHover, 130, nullptr);
        }
        return 0;
    case WM_MOUSELEAVE:
        edgeTrackingMouse_ = false;
        edgeHovered_ = false;
        KillTimer(edgeHwnd_, kTimerEdgeHover);
        EnsureUiAnimRunning();
        return 0;
    case WM_TIMER:
        if (wParam == kTimerEdgeHover) {
            KillTimer(edgeHwnd_, kTimerEdgeHover);
            if (edgeHovered_ && !IsFullscreenAppActive()) {
                ShowDrawer();
            }
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        KillTimer(edgeHwnd_, kTimerEdgeHover);
        ShowDrawer();
        return 0;
    case WM_RBUTTONUP:
        ShowTrayContextMenu();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(edgeHwnd_, msg, wParam, lParam);
}

LRESULT AppController::HandleBallMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_MOUSEMOVE: {
        if (!ballTrackingMouse_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, ballHwnd_, 0};
            TrackMouseEvent(&tme);
            ballTrackingMouse_ = true;
            ballHovered_ = true;
            EnsureUiAnimRunning();
        }
        if (ballMouseDown_) {
            POINT cur{};
            GetCursorPos(&cur);
            int dx = cur.x - ballDownScreen_.x;
            int dy = cur.y - ballDownScreen_.y;
            if (!ballDragging_ && (dx * dx + dy * dy >= 25)) {
                ballDragging_ = true;
            }
            if (ballDragging_) {
                SetWindowPos(
                    ballHwnd_, HWND_TOPMOST,
                    ballStartPos_.x + dx, ballStartPos_.y + dy, 0, 0,
                    SWP_NOSIZE | SWP_NOACTIVATE);
            }
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        ballTrackingMouse_ = false;
        ballHovered_ = false;
        EnsureUiAnimRunning();
        return 0;
    case WM_LBUTTONDOWN: {
        ballMouseDown_ = true;
        ballDragging_ = false;
        GetCursorPos(&ballDownScreen_);
        RECT rc{};
        GetWindowRect(ballHwnd_, &rc);
        ballStartPos_ = {rc.left, rc.top};
        SetCapture(ballHwnd_);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (GetCapture() == ballHwnd_) {
            ReleaseCapture();
        }
        bool wasDragging = ballDragging_;
        ballMouseDown_ = false;
        ballDragging_ = false;

        if (!wasDragging) {
            ShowDrawer();
            return 0;
        }

        // Snap floating ball cleanly to nearest horizontal work-area edge.
        RECT rc{};
        GetWindowRect(ballHwnd_, &rc);
        int size = rc.right - rc.left;
        int centerX = (rc.left + rc.right) / 2;
        int centerY = (rc.top + rc.bottom) / 2;

        HMONITOR mon = MonitorFromPoint({centerX, centerY}, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(mon, &mi);
        RECT work = mi.rcWork;

        DockSide newSide = (centerX < (work.left + work.right) / 2) ? DockSide::Left : DockSide::Right;
        int margin = ScalePx(14, dpi_);
        int availH = (std::max)(1, static_cast<int>(work.bottom - work.top) - size - margin * 2);
        int clampedY = (std::max)(static_cast<int>(work.top) + margin,
                                  (std::min)(static_cast<int>(rc.top), static_cast<int>(work.bottom) - size - margin));
        int pct = ((clampedY - (work.top + margin)) * 100) / availH;

        store_.MutableSettings().dockSide = newSide;
        store_.MutableSettings().ballYPercent = (std::max)(5, (std::min)(95, pct));
        renderState_.dockSide = newSide;
        store_.SaveConfig();

        PositionFloatingBall();
        return 0;
    }
    case WM_CAPTURECHANGED:
        ballMouseDown_ = false;
        ballDragging_ = false;
        return 0;
    case WM_RBUTTONUP:
        ShowTrayContextMenu();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(ballHwnd_, msg, wParam, lParam);
}

} // namespace deskdrawer
