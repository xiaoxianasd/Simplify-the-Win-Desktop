#pragma once

#include "desktop_store.h"
#include "theme.h"

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace deskdrawer {

class OffscreenSurface {
public:
    OffscreenSurface() = default;
    ~OffscreenSurface();

    OffscreenSurface(const OffscreenSurface&) = delete;
    OffscreenSurface& operator=(const OffscreenSurface&) = delete;

    bool EnsureSize(int width, int height);
    void Release();
    void Clear();

    HDC MemDC() const { return memDc_; }
    uint8_t* Bits() const { return bits_; }
    int Width() const { return width_; }
    int Height() const { return height_; }
    bool IsValid() const { return memDc_ != nullptr && dib_ != nullptr && bits_ != nullptr; }

private:
    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HBITMAP oldBmp_ = nullptr;
    uint8_t* bits_ = nullptr;
    int width_ = 0;
    int height_ = 0;
};

enum class HeaderButton {
    None = -1,
    Pin = 0,
    Background = 1,
    Mode = 2,
    Dock = 3,
    Refresh = 4
};
static constexpr int kHeaderButtonCount = 5;

struct CategorySlot {
    std::string id;
    RECT rect{};
};

struct GridSlot {
    int itemIndex = -1;
    RECT rect{};
};

struct DriveChipSlot {
    int driveIndex = -1;
    RECT rect{};
};

struct DrawerLayout {
    int width = 0;
    int height = 0;
    UINT dpi = 96;

    RECT sidebarRect{};
    RECT contentRect{};
    RECT headerRect{};
    RECT sidebarDragRect{};
    RECT headerDragRect{};
    RECT searchRect{};
    RECT driveBarRect{};
    RECT addCategoryRect{};
    RECT categoryViewportRect{};
    RECT catScrollbarTrackRect{};
    RECT catScrollbarThumbRect{};
    RECT gridViewportRect{};
    RECT scrollbarTrackRect{};
    RECT scrollbarThumbRect{};

    RECT headerButtons[kHeaderButtonCount]{};
    std::vector<CategorySlot> categorySlots;
    std::vector<DriveChipSlot> driveChipSlots;
    std::vector<GridSlot> visibleGridSlots;

    int columns = 4;
    int cellWidth = 120;
    int cellHeight = 96;
    int totalContentHeight = 0;
    int maxScrollOffset = 0;
    int totalCategoryHeight = 0;
    int maxCategoryScrollOffset = 0;

    std::string HitTestCategory(POINT pt) const;
    int HitTestDriveChip(POINT pt) const;
    int HitTestGridItem(POINT pt) const;
    HeaderButton HitTestHeaderButton(POINT pt) const;
    bool HitTestAddCategory(POINT pt) const;
    bool HitTestSearchBox(POINT pt) const;
    bool HitTestDragCaption(POINT pt) const;
};

struct DrawerRenderState {
    std::string activeCategoryId = "all";
    std::wstring searchQuery;
    bool searchFocused = false;
    bool pinned = false;
    bool darkMode = true;
    bool useOpaquePanelBase = true;
    HideMode hideMode = HideMode::EdgeAutoHide;
    DockSide dockSide = DockSide::Right;
    const IconBitmap* backgroundImage = nullptr;
    bool hasCustomBackground = false;

    int scrollOffset = 0;
    int categoryScrollOffset = 0;
    int hoverItemIndex = -1;
    int hoverDriveIndex = -1;
    std::string hoverCategoryId;
    HeaderButton hoverHeaderButton = HeaderButton::None;
    bool hoverAddCategory = false;
    bool hoverSearch = false;

    std::unordered_map<int, float> itemHoverAnim;
    std::unordered_map<int, float> itemHoverSpring;
    std::unordered_map<int, float> driveHoverAnim;
    std::unordered_map<std::string, float> catHoverAnim;
    float headerBtnHoverAnim[kHeaderButtonCount]{};
    float addCatHoverAnim = 0.0f;
    float activeCatIndicatorY = -1.0f;

    bool isDraggingItem = false;
    const ShortcutItem* dragItem = nullptr;
    POINT dragCursorClient{};
    std::string dragTargetCategoryId;

    double privateRamMB = 0.0;
    double workingSetMB = 0.0;
};

class DrawerRenderer {
public:
    static void ComputeLayout(
        int width,
        int height,
        UINT dpi,
        const DesktopStore& store,
        const std::vector<const ShortcutItem*>& filteredItems,
        int scrollOffset,
        int categoryScrollOffset,
        DrawerLayout& outLayout);

    static void RenderDrawer(
        OffscreenSurface& surface,
        const DesktopStore& store,
        const std::vector<const ShortcutItem*>& filteredItems,
        const DrawerRenderState& state,
        const DrawerLayout& layout);

    static void RenderFloatingBall(
        OffscreenSurface& surface,
        int size,
        UINT dpi,
        float hoverAnim,
        bool darkMode);

    static void RenderEdgePill(
        OffscreenSurface& surface,
        int width,
        int height,
        UINT dpi,
        float hoverAnim,
        bool darkMode,
        DockSide side);
};

} // namespace deskdrawer
