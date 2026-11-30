#pragma once

#include "desktop_store.h"
#include "renderer.h"

#include <windows.h>
#include <shellapi.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace deskdrawer {

class AppController {
public:
    static constexpr UINT kMsgToggleDrawer = WM_APP + 101;
    static constexpr UINT kMsgTrayIcon = WM_APP + 102;
    static constexpr UINT kMsgDesktopChanged = WM_APP + 103;
    static constexpr UINT kMsgRecentChanged = WM_APP + 104;
    static const wchar_t* kMainWindowClass;

    explicit AppController(HINSTANCE hInstance);
    ~AppController();

    AppController(const AppController&) = delete;
    AppController& operator=(const AppController&) = delete;

    bool Initialize();
    void Shutdown();
    int RunSelfTest();

    HWND MainHwnd() const { return drawerHwnd_; }

private:
    enum class DrawerAnimState {
        Hidden,
        Opening,
        Open,
        Closing
    };

    enum class ScrollDragTarget {
        None,
        CategoryBar,
        GridBar
    };

    static LRESULT CALLBACK DrawerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EdgeWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK BallWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    LRESULT HandleDrawerMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleEdgeMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleBallMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool RegisterWindowClasses();
    bool CreateAllWindows();
    void CreateTrayIcon();
    void DestroyTrayIcon();
    HICON BuildTrayHIcon(UINT dpi) const;

    void RefreshFilteredItems();
    void RecalcLayout();
    void MarkDirtyAndPaint();
    void UpdateIdleIndicatorsVisibility();
    void PositionEdgePill();
    void PositionFloatingBall();
    void UpdateEdgePillLayered();
    void UpdateFloatingBallLayered();

    void ShowDrawer();
    void HideDrawer(bool immediate = false);
    void ToggleDrawer();
    void StepSlideAnimation();
    void SetHighResTimerActive(bool active);
    void EnsureUiAnimRunning();
    void StepUiAnimations();
    void ClearGridHoverAnimations();
    void ClearTransientAnimations();

    void OnDrawerPaint();
    void OnDrawerMouseMove(POINT pt);
    void OnDrawerLeftDown(POINT pt);
    void OnDrawerLeftUp(POINT pt);
    void OnDrawerRightUp(POINT pt);
    void OnDrawerMouseWheel(short delta, POINT clientPt);
    void OnDrawerDropFiles(HDROP hDrop);
    void UpdateScrollFromDragY(int clientY);

    void ShowTrayContextMenu();
    void ShowItemContextMenu(POINT screenPt, const ShortcutItem* item);
    void ShowDriveContextMenu(POINT screenPt, const ShortcutItem* drive);
    void ShowCategoryContextMenu(POINT screenPt, const Category* cat);
    bool PromptCategoryName(const std::wstring& title, const std::wstring& initialText, std::wstring& outName);

    void SwitchHideMode(HideMode mode);
    void SwitchDockSide(DockSide side);
    void RescanDesktop();
    void RescanDrives();
    void RescanRecentFolders();

    void ReloadBackgroundCache();
    void PickBackgroundImage();
    void ApplyDrawerAppearance();
    void SetWindowOpacity(int opacityPercent);
    void AppendWindowOpacitySubmenu(HMENU parentMenu) const;
    bool HandleWindowOpacityCommand(UINT cmd);
    void ClearBackgroundImage();
    void ResetWindowGeometry();
    void ShowBackgroundMenu(POINT screenPt);
    void ShowDrawerBlankContextMenu(POINT screenPt);
    LRESULT HitTestDrawerNonClient(POINT screenPt) const;
    void ApplySavedGeometryForOpen(RECT& outWork, int& outOpenX, int& outOpenY);
    void SyncGeometryFromCurrentRect(bool saveConfig);

    void StartAutoHideWatchdog();
    void StopAutoHideWatchdog();
    void CheckAutoHideWatchdog();
    void TriggerAutoHide();
    UINT RunDrawerPopupMenu(HMENU menu, POINT screenPt, bool autoHideIfDismissedOutside);
    bool ShouldAutoHideForOutsideClick(const RECT& drawerRect, POINT screenPt) const;

    RECT GetTargetWorkArea() const;
    int GetIconSizeForDpi() const;

    HINSTANCE hInstance_ = nullptr;
    HWND drawerHwnd_ = nullptr;
    HWND edgeHwnd_ = nullptr;
    HWND ballHwnd_ = nullptr;

    NOTIFYICONDATAW trayNid_{};
    HICON trayIcon_ = nullptr;
    bool trayAdded_ = false;
    bool hotkeyRegistered_ = false;

    DesktopStore store_;
    OffscreenSurface drawerSurface_;
    OffscreenSurface edgeSurface_;
    OffscreenSurface ballSurface_;
    IconBitmap bgImageCache_;
    DrawerLayout layout_;
    DrawerRenderState renderState_;
    std::vector<const ShortcutItem*> filteredItems_;

    UINT dpi_ = 96;
    int drawerW_ = 700;
    int drawerH_ = 460;
    int drawerOpenX_ = 0;
    int drawerY_ = 0;
    int animStartX_ = 0;
    int animTargetX_ = 0;
    LARGE_INTEGER animStartTime_{};
    LARGE_INTEGER qpcFreq_{};
    DrawerAnimState animState_ = DrawerAnimState::Hidden;

    bool drawerDirty_ = true;
    bool inSizeMove_ = false;
    bool drawerTrackingMouse_ = false;
    bool edgeTrackingMouse_ = false;
    bool edgeHovered_ = false;
    bool ballTrackingMouse_ = false;
    bool ballHovered_ = false;
    bool suppressAutoHide_ = false;
    bool drawerHadForeground_ = false;
    bool watchdogPrevBtnDown_ = false;
    ULONGLONG lastAutoHideTick_ = 0;

    bool leftMouseDown_ = false;
    int downItemIndex_ = -1;
    POINT downPoint_{};
    ScrollDragTarget scrollDragTarget_ = ScrollDragTarget::None;
    int scrollDragGrabOffset_ = 0;

    bool ballMouseDown_ = false;
    bool ballDragging_ = false;
    POINT ballDownScreen_{};
    POINT ballStartPos_{};

    struct SpringState {
        float value = 0.0f;
        float velocity = 0.0f;
    };
    bool highResTimerActive_ = false;
    bool uiAnimRunning_ = false;
    LARGE_INTEGER uiAnimLastTick_{};
    std::unordered_map<int, SpringState> itemSprings_;
    float smoothScrollOffset_ = 0.0f;
    float targetScrollOffset_ = 0.0f;
    float smoothCatScrollOffset_ = 0.0f;
    float targetCatScrollOffset_ = 0.0f;
    float ballHoverAnim_ = 0.0f;
    float edgeHoverAnim_ = 0.0f;
};

} // namespace deskdrawer
