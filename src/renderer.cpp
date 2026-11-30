#include "renderer.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

namespace deskdrawer {

namespace {

bool PointInRect(POINT pt, const RECT& r) {
    return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
}

Gdiplus::RectF ToRectF(const RECT& r) {
    return Gdiplus::RectF(
        static_cast<Gdiplus::REAL>(r.left),
        static_cast<Gdiplus::REAL>(r.top),
        static_cast<Gdiplus::REAL>(r.right - r.left),
        static_cast<Gdiplus::REAL>(r.bottom - r.top));
}

void AddRoundedRectPath(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& rect, Gdiplus::REAL radius) {
    Gdiplus::REAL maxR = (std::min)(rect.Width, rect.Height) * 0.5f;
    Gdiplus::REAL r = (std::min)(radius, maxR);
    if (r <= 0.5f) {
        path.AddRectangle(rect);
        return;
    }
    Gdiplus::REAL d = r * 2.0f;
    path.AddArc(rect.X, rect.Y, d, d, 180.0f, 90.0f);
    path.AddArc(rect.X + rect.Width - d, rect.Y, d, d, 270.0f, 90.0f);
    path.AddArc(rect.X + rect.Width - d, rect.Y + rect.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(rect.X, rect.Y + rect.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void FillRoundedRect(
    Gdiplus::Graphics& g,
    const Gdiplus::RectF& rect,
    Gdiplus::REAL radius,
    const Gdiplus::Brush& brush) {
    Gdiplus::GraphicsPath path;
    AddRoundedRectPath(path, rect, radius);
    g.FillPath(&brush, &path);
}

void DrawRoundedRect(
    Gdiplus::Graphics& g,
    const Gdiplus::RectF& rect,
    Gdiplus::REAL radius,
    const Gdiplus::Pen& pen) {
    Gdiplus::GraphicsPath path;
    AddRoundedRectPath(path, rect, radius);
    g.DrawPath(&pen, &path);
}

const wchar_t* ResolveUiFontName() {
    static const wchar_t* cachedName = nullptr;
    if (!cachedName) {
        Gdiplus::FontFamily primary(L"Microsoft YaHei UI");
        if (primary.GetLastStatus() == Gdiplus::Ok) {
            cachedName = L"Microsoft YaHei UI";
        } else {
            Gdiplus::FontFamily fallback(L"Segoe UI");
            cachedName = (fallback.GetLastStatus() == Gdiplus::Ok) ? L"Segoe UI" : L"";
        }
    }
    return cachedName;
}

std::unique_ptr<Gdiplus::FontFamily> CreateUiFontFamily() {
    const wchar_t* name = ResolveUiFontName();
    if (name && name[0] != L'\0') {
        auto ff = std::make_unique<Gdiplus::FontFamily>(name);
        if (ff->GetLastStatus() == Gdiplus::Ok) {
            return ff;
        }
    }
    return std::unique_ptr<Gdiplus::FontFamily>(
        Gdiplus::FontFamily::GenericSansSerif()->Clone());
}

float Clamp01(float v) {
    return (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v);
}

Gdiplus::Color ScaleAlpha(const Gdiplus::Color& c, float factor) {
    float f = Clamp01(factor);
    int a = static_cast<int>(c.GetAlpha() * f + 0.5f);
    a = (std::max)(0, (std::min)(255, a));
    return Gdiplus::Color(static_cast<BYTE>(a), c.GetR(), c.GetG(), c.GetB());
}

Gdiplus::Color LerpColor(const Gdiplus::Color& a, const Gdiplus::Color& b, float t) {
    float k = Clamp01(t);
    auto lerpByte = [k](BYTE c0, BYTE c1) -> BYTE {
        return static_cast<BYTE>(c0 + (c1 - c0) * k + 0.5f);
    };
    return Gdiplus::Color(
        lerpByte(a.GetAlpha(), b.GetAlpha()),
        lerpByte(a.GetR(), b.GetR()),
        lerpByte(a.GetG(), b.GetG()),
        lerpByte(a.GetB(), b.GetB()));
}

template <typename MapT, typename KeyT>
float LookupAnim(const MapT& map, const KeyT& key) {
    auto it = map.find(key);
    return (it != map.end()) ? it->second : 0.0f;
}

void DrawHeaderGlyph(
    Gdiplus::Graphics& g,
    HeaderButton btn,
    const Gdiplus::RectF& rect,
    const Gdiplus::Color& color,
    bool pinned,
    HideMode hideMode,
    DockSide dockSide,
    UINT dpi) {
    Gdiplus::REAL stroke = (std::max)(1.3f, static_cast<Gdiplus::REAL>(ScalePx(15, dpi)) / 10.0f);
    Gdiplus::Pen pen(color, stroke);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);

    Gdiplus::REAL cx = rect.X + rect.Width * 0.5f;
    Gdiplus::REAL cy = rect.Y + rect.Height * 0.5f;
    Gdiplus::REAL r = rect.Width * 0.24f;

    switch (btn) {
    case HeaderButton::Pin: {
        Gdiplus::SolidBrush fill(color);
        if (pinned) {
            g.FillEllipse(&fill, cx - r * 0.68f, cy - r * 0.85f, r * 1.36f, r * 0.95f);
        } else {
            g.DrawEllipse(&pen, cx - r * 0.65f, cy - r * 0.85f, r * 1.3f, r * 0.9f);
        }
        g.DrawLine(&pen, cx - r * 0.85f, cy + r * 0.15f, cx + r * 0.85f, cy + r * 0.15f);
        g.DrawLine(&pen, cx, cy + r * 0.15f, cx, cy + r * 1.05f);
        break;
    }
    case HeaderButton::Background: {
        Gdiplus::RectF frame(cx - r, cy - r * 0.82f, r * 2.0f, r * 1.64f);
        DrawRoundedRect(g, frame, 2.0f, pen);
        Gdiplus::PointF pts[4] = {
            Gdiplus::PointF(cx - r * 0.78f, cy + r * 0.56f),
            Gdiplus::PointF(cx - r * 0.25f, cy - r * 0.08f),
            Gdiplus::PointF(cx + r * 0.18f, cy + r * 0.32f),
            Gdiplus::PointF(cx + r * 0.76f, cy - r * 0.20f)
        };
        g.DrawLines(&pen, pts, 4);
        Gdiplus::SolidBrush sun(color);
        g.FillEllipse(&sun, cx - r * 0.55f, cy - r * 0.52f, r * 0.36f, r * 0.36f);
        break;
    }
    case HeaderButton::Mode: {
        if (hideMode == HideMode::FloatingBall) {
            // Draw edge-dock icon hint (switch to Edge mode)
            g.DrawRectangle(&pen, cx - r, cy - r * 0.8f, r * 2.0f, r * 1.6f);
            Gdiplus::SolidBrush accentFill(color);
            g.FillRectangle(&accentFill, cx + r * 0.45f, cy - r * 0.55f, r * 0.3f, r * 1.1f);
        } else {
            // Draw floating ball circle icon (switch to Ball mode)
            g.DrawEllipse(&pen, cx - r * 0.9f, cy - r * 0.9f, r * 1.8f, r * 1.8f);
            Gdiplus::SolidBrush inner(color);
            g.FillEllipse(&inner, cx - r * 0.35f, cy - r * 0.35f, r * 0.7f, r * 0.7f);
        }
        break;
    }
    case HeaderButton::Dock: {
        g.DrawRectangle(&pen, cx - r, cy - r * 0.8f, r * 2.0f, r * 1.6f);
        Gdiplus::REAL arrowX = (dockSide == DockSide::Left) ? (cx + r * 0.25f) : (cx - r * 0.25f);
        Gdiplus::REAL dir = (dockSide == DockSide::Left) ? 1.0f : -1.0f;
        g.DrawLine(&pen, cx - dir * r * 0.45f, cy, cx + dir * r * 0.45f, cy);
        g.DrawLine(&pen, arrowX, cy - r * 0.35f, cx + dir * r * 0.45f, cy);
        g.DrawLine(&pen, arrowX, cy + r * 0.35f, cx + dir * r * 0.45f, cy);
        break;
    }
    case HeaderButton::Refresh: {
        g.DrawArc(&pen, cx - r * 0.85f, cy - r * 0.85f, r * 1.7f, r * 1.7f, -45.0f, 285.0f);
        g.DrawLine(&pen, cx + r * 0.45f, cy - r * 0.95f, cx + r * 0.82f, cy - r * 0.45f);
        g.DrawLine(&pen, cx + r * 0.3f, cy - r * 0.45f, cx + r * 0.82f, cy - r * 0.45f);
        break;
    }
    default:
        break;
    }
}

void DrawIconBitmap(
    Gdiplus::Graphics& g,
    const IconBitmap& icon,
    Gdiplus::REAL x,
    Gdiplus::REAL y,
    Gdiplus::REAL size) {
    if (icon.width <= 0 || icon.height <= 0 || icon.pixels.empty()) {
        return;
    }
    // Const-cast is safe because Gdiplus::Bitmap only reads pixel data during DrawImage.
    Gdiplus::Bitmap bmp(
        icon.width,
        icon.height,
        icon.width * 4,
        PixelFormat32bppPARGB,
        const_cast<uint8_t*>(icon.pixels.data()));
    g.DrawImage(&bmp, x, y, size, size);
}

} // namespace

OffscreenSurface::~OffscreenSurface() {
    Release();
}

bool OffscreenSurface::EnsureSize(int width, int height) {
    if (width <= 0 || height <= 0) {
        return false;
    }
    if (IsValid() && width_ == width && height_ == height) {
        return true;
    }
    Release();

    HDC screenDc = GetDC(nullptr);
    memDc_ = CreateCompatibleDC(screenDc);
    if (screenDc) {
        ReleaseDC(nullptr, screenDc);
    }
    if (!memDc_) {
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; // top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* rawBits = nullptr;
    dib_ = CreateDIBSection(memDc_, &bmi, DIB_RGB_COLORS, &rawBits, nullptr, 0);
    if (!dib_ || !rawBits) {
        Release();
        return false;
    }

    oldBmp_ = static_cast<HBITMAP>(SelectObject(memDc_, dib_));
    bits_ = static_cast<uint8_t*>(rawBits);
    width_ = width;
    height_ = height;
    Clear();
    return true;
}

void OffscreenSurface::Release() {
    if (memDc_ && oldBmp_) {
        SelectObject(memDc_, oldBmp_);
        oldBmp_ = nullptr;
    }
    if (dib_) {
        DeleteObject(dib_);
        dib_ = nullptr;
    }
    if (memDc_) {
        DeleteDC(memDc_);
        memDc_ = nullptr;
    }
    bits_ = nullptr;
    width_ = 0;
    height_ = 0;
}

void OffscreenSurface::Clear() {
    if (bits_ && width_ > 0 && height_ > 0) {
        std::memset(bits_, 0, static_cast<size_t>(width_) * height_ * 4);
    }
}

std::string DrawerLayout::HitTestCategory(POINT pt) const {
    if (!PointInRect(pt, categoryViewportRect)) {
        return {};
    }
    for (const auto& slot : categorySlots) {
        if (PointInRect(pt, slot.rect)) {
            return slot.id;
        }
    }
    return {};
}

int DrawerLayout::HitTestDriveChip(POINT pt) const {
    for (const auto& chip : driveChipSlots) {
        if (PointInRect(pt, chip.rect)) {
            return chip.driveIndex;
        }
    }
    return -1;
}

int DrawerLayout::HitTestGridItem(POINT pt) const {
    for (const auto& slot : visibleGridSlots) {
        if (PointInRect(pt, slot.rect)) {
            return slot.itemIndex;
        }
    }
    return -1;
}

HeaderButton DrawerLayout::HitTestHeaderButton(POINT pt) const {
    for (int i = 0; i < kHeaderButtonCount; ++i) {
        if (PointInRect(pt, headerButtons[i])) {
            return static_cast<HeaderButton>(i);
        }
    }
    return HeaderButton::None;
}

bool DrawerLayout::HitTestAddCategory(POINT pt) const {
    return PointInRect(pt, addCategoryRect);
}

bool DrawerLayout::HitTestSearchBox(POINT pt) const {
    return PointInRect(pt, searchRect);
}

bool DrawerLayout::HitTestDragCaption(POINT pt) const {
    if (PointInRect(pt, sidebarDragRect)) {
        return true;
    }
    if (PointInRect(pt, headerDragRect) &&
        !PointInRect(pt, searchRect) &&
        HitTestHeaderButton(pt) == HeaderButton::None) {
        return true;
    }
    return false;
}

void DrawerRenderer::ComputeLayout(
    int width,
    int height,
    UINT dpi,
    const DesktopStore& store,
    const std::vector<const ShortcutItem*>& filteredItems,
    int scrollOffset,
    int categoryScrollOffset,
    DrawerLayout& outLayout) {
    outLayout = DrawerLayout{};
    outLayout.width = width;
    outLayout.height = height;
    outLayout.dpi = dpi;

    const int sidebarW = (width < ScalePx(540, dpi)) ? ScalePx(142, dpi) : ScalePx(160, dpi);
    const int headerH = ScalePx(54, dpi);
    const int sidePad = ScalePx(12, dpi);
    const int bottomStatusH = ScalePx(36, dpi);
    const int addBtnH = ScalePx(32, dpi);

    outLayout.sidebarRect = {0, 0, sidebarW, height};
    outLayout.contentRect = {sidebarW, 0, width, height};
    outLayout.headerRect = {sidebarW, 0, width, headerH};

    // Header right buttons (5 square icon buttons)
    const int btnSize = ScalePx(28, dpi);
    const int btnGap = ScalePx(5, dpi);
    int btnRight = width - sidePad;
    int btnTop = (headerH - btnSize) / 2;
    for (int i = kHeaderButtonCount - 1; i >= 0; --i) {
        int left = btnRight - btnSize;
        outLayout.headerButtons[i] = {left, btnTop, btnRight, btnTop + btnSize};
        btnRight = left - btnGap;
    }

    // Search box fills remaining header width
    const int searchH = ScalePx(32, dpi);
    const int searchTop = (headerH - searchH) / 2;
    outLayout.searchRect = {
        sidebarW + sidePad,
        searchTop,
        (std::max)(sidebarW + sidePad + ScalePx(80, dpi), btnRight - ScalePx(4, dpi)),
        searchTop + searchH};

    // Sidebar categories (scrollable viewport)
    const int titleH = ScalePx(52, dpi);
    outLayout.sidebarDragRect = {0, 0, sidebarW, titleH};
    outLayout.headerDragRect = {sidebarW, 0, width, headerH};
    const int catH = ScalePx(34, dpi);
    const int catGap = ScalePx(4, dpi);
    const int catPadX = ScalePx(10, dpi);
    const int maxCatBottom = (std::max)(titleH, height - bottomStatusH - addBtnH - ScalePx(14, dpi));
    outLayout.categoryViewportRect = {0, titleH, sidebarW, maxCatBottom};

    const auto& cats = store.Categories();
    const int catCount = static_cast<int>(cats.size());
    const int stepY = catH + catGap;
    outLayout.totalCategoryHeight = (catCount > 0) ? (catCount * stepY - catGap) : 0;
    const int catViewH = maxCatBottom - titleH;
    outLayout.maxCategoryScrollOffset = (std::max)(0, outLayout.totalCategoryHeight - catViewH);
    const int clampedCatScroll = (std::max)(0, (std::min)(categoryScrollOffset, outLayout.maxCategoryScrollOffset));

    if (outLayout.maxCategoryScrollOffset > 0 && catViewH > 0) {
        int catTrackX = sidebarW - ScalePx(7, dpi);
        outLayout.catScrollbarTrackRect = {
            catTrackX,
            titleH + ScalePx(4, dpi),
            catTrackX + ScalePx(4, dpi),
            maxCatBottom - ScalePx(4, dpi)};
        int trackH = (std::max)(1, static_cast<int>(outLayout.catScrollbarTrackRect.bottom - outLayout.catScrollbarTrackRect.top));
        int thumbH = (std::max)(
            ScalePx(24, dpi),
            static_cast<int>(static_cast<double>(catViewH) / outLayout.totalCategoryHeight * trackH));
        thumbH = (std::min)(thumbH, trackH);
        double ratio = static_cast<double>(clampedCatScroll) / outLayout.maxCategoryScrollOffset;
        int thumbY = outLayout.catScrollbarTrackRect.top + static_cast<int>(ratio * (trackH - thumbH));
        outLayout.catScrollbarThumbRect = {
            outLayout.catScrollbarTrackRect.left,
            thumbY,
            outLayout.catScrollbarTrackRect.right,
            thumbY + thumbH};
    }

    const int slotRight = sidebarW - catPadX - ((outLayout.maxCategoryScrollOffset > 0) ? ScalePx(6, dpi) : 0);
    for (int i = 0; i < catCount; ++i) {
        int slotTop = titleH + i * stepY - clampedCatScroll;
        int slotBottom = slotTop + catH;
        if (slotBottom < titleH || slotTop > maxCatBottom) {
            continue;
        }
        CategorySlot slot;
        slot.id = cats[i].id;
        slot.rect = {catPadX, slotTop, slotRight, slotBottom};
        outLayout.categorySlots.push_back(std::move(slot));
    }

    int addY = (outLayout.maxCategoryScrollOffset > 0)
                   ? (maxCatBottom + ScalePx(6, dpi))
                   : (std::min)(titleH + outLayout.totalCategoryHeight + ScalePx(6, dpi),
                                maxCatBottom + ScalePx(6, dpi));
    outLayout.addCategoryRect = {catPadX, addY, sidebarW - catPadX, addY + addBtnH};

    // Quick drive bar (C, D, E, F...) with free space
    int gridTop = headerH + ScalePx(4, dpi);
    const auto& drives = store.DriveItems();
    if (!drives.empty()) {
        const int driveBarH = ScalePx(44, dpi);
        const int barTop = headerH + ScalePx(2, dpi);
        outLayout.driveBarRect = {
            sidebarW + sidePad,
            barTop,
            width - sidePad,
            barTop + driveBarH};
        int barW = outLayout.driveBarRect.right - outLayout.driveBarRect.left;
        int chipGap = ScalePx(6, dpi);
        int chipCount = static_cast<int>(drives.size());
        int maxChipW = ScalePx(150, dpi);
        int minChipW = ScalePx(92, dpi);
        int chipW = (chipCount > 0)
                        ? (std::max)(minChipW, (std::min)(maxChipW, (barW - (chipCount - 1) * chipGap) / chipCount))
                        : maxChipW;
        int curX = outLayout.driveBarRect.left;
        for (int i = 0; i < chipCount; ++i) {
            if (curX + minChipW > outLayout.driveBarRect.right) {
                break;
            }
            int w = (std::min)(chipW, static_cast<int>(outLayout.driveBarRect.right - curX));
            DriveChipSlot chip;
            chip.driveIndex = i;
            chip.rect = {curX, barTop + ScalePx(2, dpi), curX + w, barTop + driveBarH - ScalePx(2, dpi)};
            outLayout.driveChipSlots.push_back(chip);
            curX += w + chipGap;
        }
        gridTop = outLayout.driveBarRect.bottom + ScalePx(4, dpi);
    }

    // Grid viewport
    const int scrollBarW = ScalePx(8, dpi);
    outLayout.gridViewportRect = {
        sidebarW + sidePad,
        gridTop,
        width - sidePad - scrollBarW,
        height - ScalePx(12, dpi)};

    int gridW = outLayout.gridViewportRect.right - outLayout.gridViewportRect.left;
    int gridH = outLayout.gridViewportRect.bottom - outLayout.gridViewportRect.top;

    int minCellW = ScalePx(118, dpi);
    int cols = (std::max)(2, gridW / (std::max)(1, minCellW));
    cols = (std::min)(cols, 10);
    outLayout.columns = cols;
    outLayout.cellWidth = gridW / cols;
    outLayout.cellHeight = ScalePx(98, dpi);

    int itemCount = static_cast<int>(filteredItems.size());
    int rows = (itemCount + cols - 1) / cols;
    outLayout.totalContentHeight = rows * outLayout.cellHeight;
    outLayout.maxScrollOffset = (std::max)(0, outLayout.totalContentHeight - gridH);

    int clampedScroll = (std::max)(0, (std::min)(scrollOffset, outLayout.maxScrollOffset));

    if (outLayout.maxScrollOffset > 0 && gridH > 0) {
        int trackX = width - sidePad + ScalePx(2, dpi);
        outLayout.scrollbarTrackRect = {
            trackX,
            outLayout.gridViewportRect.top + ScalePx(4, dpi),
            trackX + ScalePx(5, dpi),
            outLayout.gridViewportRect.bottom - ScalePx(4, dpi)};

        int trackH = outLayout.scrollbarTrackRect.bottom - outLayout.scrollbarTrackRect.top;
        int thumbH = (std::max)(
            ScalePx(28, dpi),
            static_cast<int>(static_cast<double>(gridH) / outLayout.totalContentHeight * trackH));
        double ratio = static_cast<double>(clampedScroll) / outLayout.maxScrollOffset;
        int thumbY = outLayout.scrollbarTrackRect.top +
                     static_cast<int>(ratio * (trackH - thumbH));
        outLayout.scrollbarThumbRect = {
            outLayout.scrollbarTrackRect.left,
            thumbY,
            outLayout.scrollbarTrackRect.right,
            thumbY + thumbH};
    }

    // Virtualize: emit only slots intersecting gridViewportRect
    const int rowGap = ScalePx(4, dpi);
    for (int i = 0; i < itemCount; ++i) {
        int row = i / cols;
        int col = i % cols;
        int itemTop = outLayout.gridViewportRect.top + row * outLayout.cellHeight - clampedScroll;
        int itemBottom = itemTop + outLayout.cellHeight - rowGap;
        if (itemBottom < outLayout.gridViewportRect.top || itemTop > outLayout.gridViewportRect.bottom) {
            continue;
        }
        int itemLeft = outLayout.gridViewportRect.left + col * outLayout.cellWidth + ScalePx(3, dpi);
        int itemRight = outLayout.gridViewportRect.left + (col + 1) * outLayout.cellWidth - ScalePx(3, dpi);
        GridSlot gs;
        gs.itemIndex = i;
        gs.rect = {itemLeft, itemTop, itemRight, itemBottom};
        outLayout.visibleGridSlots.push_back(gs);
    }
}

void DrawerRenderer::RenderDrawer(
    OffscreenSurface& surface,
    const DesktopStore& store,
    const std::vector<const ShortcutItem*>& filteredItems,
    const DrawerRenderState& state,
    const DrawerLayout& layout) {
    if (!surface.IsValid()) {
        return;
    }

    surface.Clear();
    Gdiplus::Bitmap canvas(
        surface.Width(),
        surface.Height(),
        surface.Width() * 4,
        PixelFormat32bppPARGB,
        surface.Bits());
    Gdiplus::Graphics g(&canvas);
    g.SetSmoothingMode(Gdiplus::SmoothingModeNone);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

    const UINT dpi = layout.dpi;
    const ThemePalette pal = GetThemePalette(state.darkMode);
    const std::unique_ptr<Gdiplus::FontFamily> fontFamily = CreateUiFontFamily();

    // Base panel fill (opaque Fluent base when desktop opacity/solid mode is active,
    // or translucent tint over Win11/10 DWM Acrylic blur) + optional custom background.
    {
        if (state.useOpaquePanelBase) {
            Gdiplus::Color baseCol = state.darkMode
                                         ? Gdiplus::Color(255, 24, 28, 38)
                                         : Gdiplus::Color(255, 245, 248, 253);
            g.Clear(baseCol);
        }

        bool drewBg = false;
        if (state.backgroundImage && !state.backgroundImage->pixels.empty() &&
            state.backgroundImage->width > 0 && state.backgroundImage->height > 0) {
            Gdiplus::Bitmap bgBmp(
                state.backgroundImage->width,
                state.backgroundImage->height,
                state.backgroundImage->width * 4,
                PixelFormat32bppPARGB,
                const_cast<uint8_t*>(state.backgroundImage->pixels.data()));

            double srcAspect = static_cast<double>(state.backgroundImage->width) /
                               static_cast<double>(state.backgroundImage->height);
            double dstAspect = static_cast<double>(layout.width) /
                               static_cast<double>((std::max)(1, layout.height));
            Gdiplus::REAL cropX = 0.0f;
            Gdiplus::REAL cropY = 0.0f;
            Gdiplus::REAL cropW = static_cast<Gdiplus::REAL>(state.backgroundImage->width);
            Gdiplus::REAL cropH = static_cast<Gdiplus::REAL>(state.backgroundImage->height);
            if (srcAspect > dstAspect) {
                cropW = static_cast<Gdiplus::REAL>(state.backgroundImage->height * dstAspect);
                cropX = (static_cast<Gdiplus::REAL>(state.backgroundImage->width) - cropW) * 0.5f;
            } else if (srcAspect < dstAspect) {
                cropH = static_cast<Gdiplus::REAL>(state.backgroundImage->width / dstAspect);
                cropY = (static_cast<Gdiplus::REAL>(state.backgroundImage->height) - cropH) * 0.5f;
            }

            g.DrawImage(
                &bgBmp,
                Gdiplus::RectF(
                    0.0f,
                    0.0f,
                    static_cast<Gdiplus::REAL>(layout.width),
                    static_cast<Gdiplus::REAL>(layout.height)),
                cropX, cropY, cropW, cropH,
                Gdiplus::UnitPixel);
            drewBg = true;
        }

        if (drewBg) {
            Gdiplus::Color sideCol = state.darkMode
                                         ? Gdiplus::Color(135, 16, 20, 28)
                                         : Gdiplus::Color(138, 240, 244, 250);
            Gdiplus::Color contentCol = state.darkMode
                                            ? Gdiplus::Color(72, 18, 22, 30)
                                            : Gdiplus::Color(76, 246, 249, 253);
            Gdiplus::SolidBrush sidebarBrush(sideCol);
            g.FillRectangle(&sidebarBrush, ToRectF(layout.sidebarRect));

            Gdiplus::SolidBrush contentBrush(contentCol);
            g.FillRectangle(&contentBrush, ToRectF(layout.contentRect));
        } else if (state.useOpaquePanelBase) {
            Gdiplus::Color sideCol = state.darkMode
                                         ? Gdiplus::Color(255, 18, 22, 30)
                                         : Gdiplus::Color(255, 232, 238, 248);
            Gdiplus::SolidBrush sidebarBrush(sideCol);
            g.FillRectangle(&sidebarBrush, ToRectF(layout.sidebarRect));
        } else {
            Gdiplus::SolidBrush sidebarBrush(pal.sidebarBg);
            g.FillRectangle(&sidebarBrush, ToRectF(layout.sidebarRect));

            Gdiplus::SolidBrush contentBrush(pal.contentTint);
            g.FillRectangle(&contentBrush, ToRectF(layout.contentRect));
        }

        Gdiplus::Pen divPen(pal.divider, 1.0f);
        g.DrawLine(
            &divPen,
            static_cast<Gdiplus::REAL>(layout.sidebarRect.right),
            static_cast<Gdiplus::REAL>(ScalePx(10, dpi)),
            static_cast<Gdiplus::REAL>(layout.sidebarRect.right),
            static_cast<Gdiplus::REAL>(layout.height - ScalePx(10, dpi)));

        // Restore anti-aliasing for rounded UI shapes (sidebar pill, buttons, cards).
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

        // Subtle drag handle pill near top of sidebar
        Gdiplus::SolidBrush pillBrush(pal.divider);
        Gdiplus::REAL pillW = static_cast<Gdiplus::REAL>(ScalePx(26, dpi));
        Gdiplus::REAL pillH = static_cast<Gdiplus::REAL>(ScalePx(3, dpi));
        Gdiplus::RectF pillRect(
            (static_cast<Gdiplus::REAL>(layout.sidebarRect.right) - pillW) * 0.5f,
            static_cast<Gdiplus::REAL>(ScalePx(4, dpi)),
            pillW,
            pillH);
        FillRoundedRect(g, pillRect, pillH * 0.5f, pillBrush);
    }

    // Sidebar title
    {
        Gdiplus::Font titleFont(fontFamily.get(), static_cast<Gdiplus::REAL>(ScalePx(15, dpi)),
                                Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font subFont(fontFamily.get(), static_cast<Gdiplus::REAL>(ScalePx(11, dpi)),
                              Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush titleBrush(pal.textPrimary);
        Gdiplus::SolidBrush subBrush(pal.textSecondary);
        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentNear);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        g.DrawString(
            L"DeskDrawer", -1, &titleFont,
            Gdiplus::RectF(
                static_cast<Gdiplus::REAL>(ScalePx(16, dpi)),
                static_cast<Gdiplus::REAL>(ScalePx(10, dpi)),
                static_cast<Gdiplus::REAL>(layout.sidebarRect.right - ScalePx(20, dpi)),
                static_cast<Gdiplus::REAL>(ScalePx(22, dpi))),
            &sf, &titleBrush);

        g.DrawString(
            L"桌面快捷抽屉", -1, &subFont,
            Gdiplus::RectF(
                static_cast<Gdiplus::REAL>(ScalePx(16, dpi)),
                static_cast<Gdiplus::REAL>(ScalePx(30, dpi)),
                static_cast<Gdiplus::REAL>(layout.sidebarRect.right - ScalePx(20, dpi)),
                static_cast<Gdiplus::REAL>(ScalePx(16, dpi))),
            &sf, &subBrush);
    }

    // Sidebar categories
    {
        Gdiplus::Font catFont(fontFamily.get(), static_cast<Gdiplus::REAL>(ScalePx(13, dpi)),
                              Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font countFont(fontFamily.get(), static_cast<Gdiplus::REAL>(ScalePx(11, dpi)),
                                Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush primaryBrush(pal.textPrimary);
        Gdiplus::SolidBrush secondaryBrush(pal.textSecondary);
        Gdiplus::StringFormat leftSf;
        leftSf.SetAlignment(Gdiplus::StringAlignmentNear);
        leftSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        leftSf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        leftSf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat rightSf;
        rightSf.SetAlignment(Gdiplus::StringAlignmentFar);
        rightSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        Gdiplus::GraphicsState catSaved = g.Save();
        g.SetClip(ToRectF(layout.categoryViewportRect));
        bool activeSlotVisible = false;
        Gdiplus::RectF activeSlotRect;
        for (const auto& slot : layout.categorySlots) {
            const Category* cat = store.FindCategory(slot.id);
            if (!cat) {
                continue;
            }
            bool isActive = (slot.id == state.activeCategoryId);
            float catHoverT = LookupAnim(state.catHoverAnim, slot.id);
            if (catHoverT <= 0.0f && slot.id == state.hoverCategoryId) {
                catHoverT = 1.0f;
            }
            bool isDragTarget = state.isDraggingItem && (slot.id == state.dragTargetCategoryId);

            Gdiplus::RectF r = ToRectF(slot.rect);
            if (isDragTarget) {
                Gdiplus::SolidBrush bg(pal.categoryActive);
                FillRoundedRect(g, r, static_cast<Gdiplus::REAL>(ScalePx(8, dpi)), bg);
                Gdiplus::Pen border(pal.accent, 1.5f);
                DrawRoundedRect(g, r, static_cast<Gdiplus::REAL>(ScalePx(8, dpi)), border);
            } else if (isActive) {
                activeSlotVisible = true;
                activeSlotRect = r;
                Gdiplus::SolidBrush bg(pal.categoryActive);
                FillRoundedRect(g, r, static_cast<Gdiplus::REAL>(ScalePx(8, dpi)), bg);
            } else if (catHoverT > 0.004f) {
                Gdiplus::SolidBrush bg(ScaleAlpha(pal.categoryHover, catHoverT));
                FillRoundedRect(g, r, static_cast<Gdiplus::REAL>(ScalePx(8, dpi)), bg);
            }

            Gdiplus::RectF textR(
                r.X + static_cast<Gdiplus::REAL>(ScalePx(12, dpi)),
                r.Y,
                r.Width - static_cast<Gdiplus::REAL>(ScalePx(42, dpi)),
                r.Height);
            g.DrawString(cat->name.c_str(), -1, &catFont, textR, &leftSf, &primaryBrush);

            wchar_t countBuf[16];
            std::swprintf(countBuf, 16, L"%d", store.CountItemsInCategory(cat->id));
            Gdiplus::RectF cntR(
                r.X + r.Width - static_cast<Gdiplus::REAL>(ScalePx(36, dpi)),
                r.Y,
                static_cast<Gdiplus::REAL>(ScalePx(28, dpi)),
                r.Height);
            g.DrawString(countBuf, -1, &countFont, cntR, &rightSf, &secondaryBrush);
        }
        if (activeSlotVisible) {
            Gdiplus::REAL barY = (state.activeCatIndicatorY >= 0.0f)
                                     ? state.activeCatIndicatorY
                                     : activeSlotRect.Y;
            Gdiplus::SolidBrush barBrush(pal.accent);
            Gdiplus::RectF bar(
                activeSlotRect.X + static_cast<Gdiplus::REAL>(ScalePx(3, dpi)),
                barY + static_cast<Gdiplus::REAL>(ScalePx(8, dpi)),
                static_cast<Gdiplus::REAL>(ScalePx(3, dpi)),
                activeSlotRect.Height - static_cast<Gdiplus::REAL>(ScalePx(16, dpi)));
            FillRoundedRect(g, bar, 1.5f, barBrush);
        }
        g.Restore(catSaved);

        if (layout.maxCategoryScrollOffset > 0 &&
            layout.catScrollbarThumbRect.bottom > layout.catScrollbarThumbRect.top) {
            Gdiplus::SolidBrush catThumbBrush(pal.scrollbarThumb);
            FillRoundedRect(
                g,
                ToRectF(layout.catScrollbarThumbRect),
                static_cast<Gdiplus::REAL>(ScalePx(2, dpi)),
                catThumbBrush);
        }

        // "+ 新建分类" button
        Gdiplus::RectF addR = ToRectF(layout.addCategoryRect);
        float addT = (state.addCatHoverAnim > 0.0f)
                         ? state.addCatHoverAnim
                         : (state.hoverAddCategory ? 1.0f : 0.0f);
        if (addT > 0.004f) {
            Gdiplus::SolidBrush bg(ScaleAlpha(pal.categoryHover, addT));
            FillRoundedRect(g, addR, static_cast<Gdiplus::REAL>(ScalePx(8, dpi)), bg);
        }
        Gdiplus::Pen dashPen(pal.divider, 1.0f);
        DrawRoundedRect(g, addR, static_cast<Gdiplus::REAL>(ScalePx(8, dpi)), dashPen);

        Gdiplus::StringFormat centerSf;
        centerSf.SetAlignment(Gdiplus::StringAlignmentCenter);
        centerSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        g.DrawString(L"+ 新建分类", -1, &countFont, addR, &centerSf, &secondaryBrush);
    }

    // Bottom RAM & shortcut hint in sidebar
    {
        Gdiplus::Font footFont(fontFamily.get(), static_cast<Gdiplus::REAL>(ScalePx(10, dpi)),
                               Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush footBrush(pal.textSecondary);
        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentNear);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        wchar_t stats[64];
        std::swprintf(
            stats, 64, L"内存 %.1f MB · %zu 项",
            state.privateRamMB > 0.0 ? state.privateRamMB : state.workingSetMB,
            store.Items().size());
        Gdiplus::RectF footR(
            static_cast<Gdiplus::REAL>(ScalePx(12, dpi)),
            static_cast<Gdiplus::REAL>(layout.height - ScalePx(30, dpi)),
            static_cast<Gdiplus::REAL>(layout.sidebarRect.right - ScalePx(20, dpi)),
            static_cast<Gdiplus::REAL>(ScalePx(22, dpi)));
        g.DrawString(stats, -1, &footFont, footR, &sf, &footBrush);
    }

    // Header: Search box + icon buttons
    {
        Gdiplus::RectF sr = ToRectF(layout.searchRect);
        Gdiplus::SolidBrush sBg(pal.searchBg);
        FillRoundedRect(g, sr, static_cast<Gdiplus::REAL>(ScalePx(8, dpi)), sBg);
        Gdiplus::Pen sBorder(state.searchFocused ? pal.accent : pal.searchBorder, state.searchFocused ? 1.4f : 1.0f);
        DrawRoundedRect(g, sr, static_cast<Gdiplus::REAL>(ScalePx(8, dpi)), sBorder);

        // Magnifier icon
        Gdiplus::Pen magPen(pal.textSecondary, 1.4f);
        Gdiplus::REAL mx = sr.X + static_cast<Gdiplus::REAL>(ScalePx(11, dpi));
        Gdiplus::REAL my = sr.Y + sr.Height * 0.5f - static_cast<Gdiplus::REAL>(ScalePx(1, dpi));
        Gdiplus::REAL mr = static_cast<Gdiplus::REAL>(ScalePx(5, dpi));
        g.DrawEllipse(&magPen, mx, my - mr, mr * 2.0f, mr * 2.0f);
        g.DrawLine(&magPen, mx + mr * 1.65f, my + mr * 0.65f, mx + mr * 2.35f, my + mr * 1.35f);

        Gdiplus::Font searchFont(fontFamily.get(), static_cast<Gdiplus::REAL>(ScalePx(12, dpi)),
                                 Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentNear);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::RectF textR(
            sr.X + static_cast<Gdiplus::REAL>(ScalePx(30, dpi)),
            sr.Y,
            sr.Width - static_cast<Gdiplus::REAL>(ScalePx(38, dpi)),
            sr.Height);

        if (state.searchQuery.empty()) {
            Gdiplus::SolidBrush hintBrush(pal.textSecondary);
            g.DrawString(L"直接输入以搜索快捷方式 (Alt+Space)", -1, &searchFont, textR, &sf, &hintBrush);
        } else {
            Gdiplus::SolidBrush textBrush(pal.textPrimary);
            std::wstring display = state.searchQuery + L"|";
            g.DrawString(display.c_str(), -1, &searchFont, textR, &sf, &textBrush);
        }

        // Header buttons
        for (int i = 0; i < kHeaderButtonCount; ++i) {
            HeaderButton btn = static_cast<HeaderButton>(i);
            Gdiplus::RectF br = ToRectF(layout.headerButtons[i]);
            float btnT = (state.headerBtnHoverAnim[i] > 0.0f)
                             ? state.headerBtnHoverAnim[i]
                             : ((state.hoverHeaderButton == btn) ? 1.0f : 0.0f);
            bool activeBtn = (btn == HeaderButton::Pin && state.pinned) ||
                             (btn == HeaderButton::Background && state.hasCustomBackground);
            if (activeBtn) {
                Gdiplus::SolidBrush bg(pal.categoryActive);
                FillRoundedRect(g, br, static_cast<Gdiplus::REAL>(ScalePx(7, dpi)), bg);
            } else if (btnT > 0.004f) {
                Gdiplus::SolidBrush bg(ScaleAlpha(pal.buttonHover, btnT));
                FillRoundedRect(g, br, static_cast<Gdiplus::REAL>(ScalePx(7, dpi)), bg);
            }
            Gdiplus::Color glyphColor = activeBtn
                                            ? pal.accent
                                            : LerpColor(pal.textPrimary, pal.accent, btnT * 0.35f);
            Gdiplus::RectF glyphRect = br;
            if (btnT > 0.004f) {
                Gdiplus::REAL grow = br.Width * 0.045f * btnT;
                glyphRect = Gdiplus::RectF(br.X - grow, br.Y - grow, br.Width + grow * 2.0f, br.Height + grow * 2.0f);
            }
            DrawHeaderGlyph(g, btn, glyphRect, glyphColor, state.pinned, state.hideMode, state.dockSide, dpi);
        }
    }

    // Quick drive bar (C/D/E/F...) with remaining space
    if (!layout.driveChipSlots.empty()) {
        const auto& drives = store.DriveItems();
        Gdiplus::Font driveFont(fontFamily.get(), static_cast<Gdiplus::REAL>(ScalePx(11, dpi)),
                                Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font driveSubFont(fontFamily.get(), static_cast<Gdiplus::REAL>(ScalePx(10, dpi)),
                                   Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush driveTextBrush(pal.textPrimary);
        Gdiplus::StringFormat dsf;
        dsf.SetAlignment(Gdiplus::StringAlignmentNear);
        dsf.SetLineAlignment(Gdiplus::StringAlignmentNear);
        dsf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        dsf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        const Gdiplus::REAL chipRadius = static_cast<Gdiplus::REAL>(ScalePx(8, dpi));
        const Gdiplus::REAL chipIconSize = static_cast<Gdiplus::REAL>(ScalePx(22, dpi));

        for (const auto& chip : layout.driveChipSlots) {
            if (chip.driveIndex < 0 || chip.driveIndex >= static_cast<int>(drives.size())) {
                continue;
            }
            const ShortcutItem& drive = drives[chip.driveIndex];
            Gdiplus::RectF dr = ToRectF(chip.rect);
            float t = LookupAnim(state.driveHoverAnim, chip.driveIndex);
            if (t <= 0.0f && state.hoverDriveIndex == chip.driveIndex) {
                t = 1.0f;
            }

            Gdiplus::SolidBrush chipBg(LerpColor(pal.searchBg, pal.cardHover, t));
            FillRoundedRect(g, dr, chipRadius, chipBg);
            Gdiplus::Pen chipBorder(LerpColor(pal.searchBorder, pal.accent, t * 0.78f), 1.0f + 0.35f * t);
            DrawRoundedRect(g, dr, chipRadius, chipBorder);

            Gdiplus::REAL iconScale = 1.0f + 0.10f * t;
            Gdiplus::REAL drawIconSz = chipIconSize * iconScale;
            Gdiplus::REAL baseIconX = dr.X + static_cast<Gdiplus::REAL>(ScalePx(7, dpi));
            Gdiplus::REAL baseIconY = dr.Y + (dr.Height - chipIconSize) * 0.5f - static_cast<Gdiplus::REAL>(ScalePx(1, dpi));
            Gdiplus::REAL iconX = baseIconX - (drawIconSz - chipIconSize) * 0.5f;
            Gdiplus::REAL iconY = baseIconY - (drawIconSz - chipIconSize) * 0.5f - static_cast<Gdiplus::REAL>(ScalePx(15, dpi)) * 0.1f * t;
            DrawIconBitmap(g, drive.icon, iconX, iconY, drawIconSz);

            Gdiplus::REAL textLeft = baseIconX + chipIconSize + static_cast<Gdiplus::REAL>(ScalePx(6, dpi));
            Gdiplus::REAL textW = (std::max)(8.0f, dr.GetRight() - textLeft - static_cast<Gdiplus::REAL>(ScalePx(6, dpi)));

            Gdiplus::RectF nameR(
                textLeft,
                dr.Y + static_cast<Gdiplus::REAL>(ScalePx(4, dpi)),
                textW,
                static_cast<Gdiplus::REAL>(ScalePx(15, dpi)));
            g.DrawString(drive.name.c_str(), -1, &driveFont, nameR, &dsf, &driveTextBrush);

            Gdiplus::SolidBrush subBrush(LerpColor(pal.textSecondary, pal.textPrimary, t * 0.55f));
            Gdiplus::RectF freeR(
                textLeft,
                dr.Y + static_cast<Gdiplus::REAL>(ScalePx(19, dpi)),
                textW,
                static_cast<Gdiplus::REAL>(ScalePx(14, dpi)));
            g.DrawString(drive.subtitle.c_str(), -1, &driveSubFont, freeR, &dsf, &subBrush);

            if (drive.usagePercent >= 0) {
                Gdiplus::REAL barPad = static_cast<Gdiplus::REAL>(ScalePx(7, dpi));
                Gdiplus::REAL barH = static_cast<Gdiplus::REAL>(ScalePx(25, dpi)) * 0.1f +
                                     static_cast<Gdiplus::REAL>(ScalePx(8, dpi)) * 0.1f * t;
                Gdiplus::RectF trackR(
                    dr.X + barPad,
                    dr.GetBottom() - barH - static_cast<Gdiplus::REAL>(ScalePx(2, dpi)),
                    (std::max)(4.0f, dr.Width - barPad * 2.0f),
                    barH);
                Gdiplus::SolidBrush trackBrush(pal.divider);
                FillRoundedRect(g, trackR, barH * 0.5f, trackBrush);

                Gdiplus::Color barCol = pal.accent;
                if (drive.usagePercent >= 92) {
                    barCol = Gdiplus::Color(235, 232, 85, 85);
                } else if (drive.usagePercent >= 80) {
                    barCol = Gdiplus::Color(235, 240, 160, 48);
                }
                Gdiplus::REAL fillW = trackR.Width * static_cast<Gdiplus::REAL>(drive.usagePercent) / 100.0f;
                if (fillW > 1.0f) {
                    Gdiplus::SolidBrush fillBrush(barCol);
                    FillRoundedRect(g, Gdiplus::RectF(trackR.X, trackR.Y, fillW, trackR.Height), barH * 0.5f, fillBrush);
                }
            }
        }
    }

    // Right grid items (clipped cleanly to viewport)
    {
        Gdiplus::GraphicsState saved = g.Save();
        g.SetClip(ToRectF(layout.gridViewportRect));

        if (filteredItems.empty()) {
            Gdiplus::Font emptyFont(fontFamily.get(), static_cast<Gdiplus::REAL>(ScalePx(13, dpi)),
                                    Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush emptyBrush(pal.textSecondary);
            Gdiplus::StringFormat sf;
            sf.SetAlignment(Gdiplus::StringAlignmentCenter);
            sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            g.DrawString(
                L"当前分类下暂无项目\n支持从桌面或资源管理器直接拖入文件",
                -1, &emptyFont, ToRectF(layout.gridViewportRect), &sf, &emptyBrush);
        } else {
            Gdiplus::Font labelFont(fontFamily.get(), static_cast<Gdiplus::REAL>(ScalePx(12, dpi)),
                                    Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font subLabelFont(fontFamily.get(), static_cast<Gdiplus::REAL>(ScalePx(10, dpi)),
                                       Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush labelBrush(pal.textPrimary);
            Gdiplus::SolidBrush subLabelBrush(pal.textSecondary);
            Gdiplus::StringFormat labelSf;
            labelSf.SetAlignment(Gdiplus::StringAlignmentCenter);
            labelSf.SetLineAlignment(Gdiplus::StringAlignmentNear);
            labelSf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

            Gdiplus::StringFormat singleLineSf;
            singleLineSf.SetAlignment(Gdiplus::StringAlignmentCenter);
            singleLineSf.SetLineAlignment(Gdiplus::StringAlignmentNear);
            singleLineSf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            singleLineSf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

            Gdiplus::StringFormat pathSf;
            pathSf.SetAlignment(Gdiplus::StringAlignmentCenter);
            pathSf.SetLineAlignment(Gdiplus::StringAlignmentNear);
            pathSf.SetTrimming(Gdiplus::StringTrimmingEllipsisPath);
            pathSf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

            const Gdiplus::REAL iconDrawSize = static_cast<Gdiplus::REAL>(ScalePx(44, dpi));
            const Gdiplus::REAL cardRadius = static_cast<Gdiplus::REAL>(ScalePx(10, dpi));

            auto drawAnimatedIcon = [&](const IconBitmap& icon,
                                        Gdiplus::REAL baseX,
                                        Gdiplus::REAL baseY,
                                        Gdiplus::REAL baseSize,
                                        float hoverT,
                                        float springVal) {
                Gdiplus::REAL sp = (springVal > -0.2f) ? springVal : 0.0f;
                Gdiplus::REAL scale = 1.0f + 0.13f * sp;
                Gdiplus::REAL drawSz = baseSize * scale;
                Gdiplus::REAL lift = static_cast<Gdiplus::REAL>(ScalePx(36, dpi)) * 0.1f * sp;
                Gdiplus::REAL drawX = baseX - (drawSz - baseSize) * 0.5f;
                Gdiplus::REAL drawY = baseY - (drawSz - baseSize) * 0.5f - lift;

                if (hoverT > 0.02f) {
                    Gdiplus::REAL shW = baseSize * (0.72f + 0.10f * Clamp01(sp));
                    Gdiplus::REAL shH = static_cast<Gdiplus::REAL>(ScalePx(6, dpi));
                    Gdiplus::REAL shX = baseX + (baseSize - shW) * 0.5f;
                    Gdiplus::REAL shY = baseY + baseSize - shH * 0.45f;
                    Gdiplus::SolidBrush shadowBrush(Gdiplus::Color(static_cast<BYTE>(48.0f * Clamp01(hoverT)), 0, 0, 0));
                    g.FillEllipse(&shadowBrush, shX, shY, shW, shH);
                }

                if (!icon.pixels.empty()) {
                    DrawIconBitmap(g, icon, drawX, drawY, drawSz);
                } else {
                    Gdiplus::SolidBrush fallbackBrush(pal.categoryActive);
                    FillRoundedRect(
                        g,
                        Gdiplus::RectF(drawX, drawY, drawSz, drawSz),
                        static_cast<Gdiplus::REAL>(ScalePx(10, dpi)),
                        fallbackBrush);
                }
            };

            for (const auto& slot : layout.visibleGridSlots) {
                if (slot.itemIndex < 0 || slot.itemIndex >= static_cast<int>(filteredItems.size())) {
                    continue;
                }
                const ShortcutItem* item = filteredItems[slot.itemIndex];
                Gdiplus::RectF cr = ToRectF(slot.rect);

                float t = LookupAnim(state.itemHoverAnim, slot.itemIndex);
                float sp = LookupAnim(state.itemHoverSpring, slot.itemIndex);
                if (t <= 0.0f && slot.itemIndex == state.hoverItemIndex) {
                    t = 1.0f;
                    sp = 1.0f;
                }

                if (t > 0.004f) {
                    Gdiplus::SolidBrush hoverBrush(ScaleAlpha(pal.cardHover, t));
                    FillRoundedRect(g, cr, cardRadius, hoverBrush);

                    Gdiplus::Color borderCol = LerpColor(pal.searchBorder, pal.accent, 0.35f * t);
                    Gdiplus::Pen borderPen(ScaleAlpha(borderCol, t), 1.0f + 0.25f * t);
                    DrawRoundedRect(g, cr, cardRadius, borderPen);
                }

                if (item->usagePercent >= 0) {
                    const Gdiplus::REAL dIconSz = static_cast<Gdiplus::REAL>(ScalePx(34, dpi));
                    Gdiplus::REAL iconX = cr.X + (cr.Width - dIconSz) * 0.5f;
                    Gdiplus::REAL iconY = cr.Y + static_cast<Gdiplus::REAL>(ScalePx(6, dpi));
                    drawAnimatedIcon(item->icon, iconX, iconY, dIconSz, t, sp);

                    Gdiplus::REAL nameTop = iconY + dIconSz + static_cast<Gdiplus::REAL>(ScalePx(4, dpi));
                    Gdiplus::RectF nameR(
                        cr.X + static_cast<Gdiplus::REAL>(ScalePx(4, dpi)),
                        nameTop,
                        cr.Width - static_cast<Gdiplus::REAL>(ScalePx(8, dpi)),
                        static_cast<Gdiplus::REAL>(ScalePx(17, dpi)));
                    g.DrawString(item->name.c_str(), -1, &labelFont, nameR, &singleLineSf, &labelBrush);

                    Gdiplus::REAL barPad = static_cast<Gdiplus::REAL>(ScalePx(10, dpi));
                    Gdiplus::REAL barH = static_cast<Gdiplus::REAL>(ScalePx(4, dpi));
                    Gdiplus::REAL barY = nameTop + static_cast<Gdiplus::REAL>(ScalePx(18, dpi));
                    Gdiplus::RectF trackR(cr.X + barPad, barY, (std::max)(8.0f, cr.Width - barPad * 2.0f), barH);
                    Gdiplus::SolidBrush trackBrush(pal.divider);
                    FillRoundedRect(g, trackR, barH * 0.5f, trackBrush);

                    Gdiplus::Color barCol = pal.accent;
                    if (item->usagePercent >= 92) {
                        barCol = Gdiplus::Color(235, 232, 85, 85);
                    } else if (item->usagePercent >= 80) {
                        barCol = Gdiplus::Color(235, 240, 160, 48);
                    }
                    Gdiplus::REAL fillW = trackR.Width * static_cast<Gdiplus::REAL>(item->usagePercent) / 100.0f;
                    if (fillW > 1.0f) {
                        Gdiplus::SolidBrush fillBrush(barCol);
                        FillRoundedRect(g, Gdiplus::RectF(trackR.X, trackR.Y, fillW, trackR.Height), barH * 0.5f, fillBrush);
                    }

                    Gdiplus::REAL subTop = barY + barH + static_cast<Gdiplus::REAL>(ScalePx(4, dpi));
                    Gdiplus::SolidBrush freeBrush(LerpColor(pal.textSecondary, pal.textPrimary, t * 0.55f));
                    Gdiplus::RectF subR(
                        cr.X + static_cast<Gdiplus::REAL>(ScalePx(4, dpi)),
                        subTop,
                        cr.Width - static_cast<Gdiplus::REAL>(ScalePx(8, dpi)),
                        static_cast<Gdiplus::REAL>(ScalePx(15, dpi)));
                    g.DrawString(item->subtitle.c_str(), -1, &subLabelFont, subR, &singleLineSf, &freeBrush);
                    continue;
                }

                if (!item->subtitle.empty()) {
                    const Gdiplus::REAL fIconSz = static_cast<Gdiplus::REAL>(ScalePx(40, dpi));
                    Gdiplus::REAL iconX = cr.X + (cr.Width - fIconSz) * 0.5f;
                    Gdiplus::REAL iconY = cr.Y + static_cast<Gdiplus::REAL>(ScalePx(8, dpi));
                    drawAnimatedIcon(item->icon, iconX, iconY, fIconSz, t, sp);

                    Gdiplus::REAL nameTop = iconY + fIconSz + static_cast<Gdiplus::REAL>(ScalePx(4, dpi));
                    Gdiplus::RectF nameR(
                        cr.X + static_cast<Gdiplus::REAL>(ScalePx(4, dpi)),
                        nameTop,
                        cr.Width - static_cast<Gdiplus::REAL>(ScalePx(8, dpi)),
                        static_cast<Gdiplus::REAL>(ScalePx(17, dpi)));
                    g.DrawString(item->name.c_str(), -1, &labelFont, nameR, &singleLineSf, &labelBrush);

                    Gdiplus::REAL subTop = nameTop + static_cast<Gdiplus::REAL>(ScalePx(17, dpi));
                    Gdiplus::RectF subR(
                        cr.X + static_cast<Gdiplus::REAL>(ScalePx(4, dpi)),
                        subTop,
                        cr.Width - static_cast<Gdiplus::REAL>(ScalePx(8, dpi)),
                        static_cast<Gdiplus::REAL>(ScalePx(15, dpi)));
                    g.DrawString(item->subtitle.c_str(), -1, &subLabelFont, subR, &pathSf, &subLabelBrush);
                    continue;
                }

                Gdiplus::REAL iconX = cr.X + (cr.Width - iconDrawSize) * 0.5f;
                Gdiplus::REAL iconY = cr.Y + static_cast<Gdiplus::REAL>(ScalePx(9, dpi));
                drawAnimatedIcon(item->icon, iconX, iconY, iconDrawSize, t, sp);

                Gdiplus::REAL textTop = iconY + iconDrawSize + static_cast<Gdiplus::REAL>(ScalePx(5, dpi));
                Gdiplus::RectF textR(
                    cr.X + static_cast<Gdiplus::REAL>(ScalePx(4, dpi)),
                    textTop,
                    cr.Width - static_cast<Gdiplus::REAL>(ScalePx(8, dpi)),
                    (std::max)(16.0f, cr.GetBottom() - textTop - static_cast<Gdiplus::REAL>(ScalePx(4, dpi))));
                g.DrawString(item->name.c_str(), -1, &labelFont, textR, &labelSf, &labelBrush);
            }
        }
        g.Restore(saved);
    }

    // Custom scrollbar thumb
    if (layout.maxScrollOffset > 0 &&
        layout.scrollbarThumbRect.bottom > layout.scrollbarThumbRect.top) {
        Gdiplus::SolidBrush thumbBrush(pal.scrollbarThumb);
        FillRoundedRect(
            g,
            ToRectF(layout.scrollbarThumbRect),
            static_cast<Gdiplus::REAL>(ScalePx(3, dpi)),
            thumbBrush);
    }

    // Internal drag ghost badge
    if (state.isDraggingItem && state.dragItem) {
        Gdiplus::REAL ghostSize = static_cast<Gdiplus::REAL>(ScalePx(40, dpi));
        Gdiplus::RectF ghostR(
            static_cast<Gdiplus::REAL>(state.dragCursorClient.x) - ghostSize * 0.5f,
            static_cast<Gdiplus::REAL>(state.dragCursorClient.y) - ghostSize * 0.5f,
            ghostSize,
            ghostSize);
        Gdiplus::SolidBrush ghostBg(pal.cardSelected);
        FillRoundedRect(g, ghostR, static_cast<Gdiplus::REAL>(ScalePx(10, dpi)), ghostBg);
        DrawIconBitmap(
            g, state.dragItem->icon,
            ghostR.X + static_cast<Gdiplus::REAL>(ScalePx(4, dpi)),
            ghostR.Y + static_cast<Gdiplus::REAL>(ScalePx(4, dpi)),
            ghostSize - static_cast<Gdiplus::REAL>(ScalePx(8, dpi)));
    }

    // Subtle bottom-right resize grip indicator & crisp outer border
    {
        Gdiplus::Color gripCol(
            static_cast<BYTE>(pal.textSecondary.GetAlpha() * 55 / 100),
            pal.textSecondary.GetR(),
            pal.textSecondary.GetG(),
            pal.textSecondary.GetB());
        Gdiplus::Pen gripPen(gripCol, 1.2f);
        gripPen.SetStartCap(Gdiplus::LineCapRound);
        gripPen.SetEndCap(Gdiplus::LineCapRound);
        Gdiplus::REAL r = static_cast<Gdiplus::REAL>(layout.width);
        Gdiplus::REAL b = static_cast<Gdiplus::REAL>(layout.height);
        for (int i = 0; i < 3; ++i) {
            Gdiplus::REAL offset = static_cast<Gdiplus::REAL>(ScalePx(5 + i * 4, dpi));
            g.DrawLine(&gripPen, r - offset, b - static_cast<Gdiplus::REAL>(ScalePx(3, dpi)),
                       r - static_cast<Gdiplus::REAL>(ScalePx(3, dpi)), b - offset);
        }

        Gdiplus::Pen borderPen(pal.outerBorder, 1.0f);
        g.DrawRectangle(
            &borderPen,
            0.5f,
            0.5f,
            static_cast<Gdiplus::REAL>(layout.width) - 1.0f,
            static_cast<Gdiplus::REAL>(layout.height) - 1.0f);
    }
}

void DrawerRenderer::RenderFloatingBall(
    OffscreenSurface& surface,
    int size,
    UINT dpi,
    float hoverAnim,
    bool darkMode) {
    if (!surface.EnsureSize(size, size)) {
        return;
    }
    surface.Clear();

    Gdiplus::Bitmap canvas(size, size, size * 4, PixelFormat32bppPARGB, surface.Bits());
    Gdiplus::Graphics g(&canvas);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    const float t = Clamp01(hoverAnim);
    const ThemePalette pal = GetThemePalette(darkMode);
    Gdiplus::REAL pad = static_cast<Gdiplus::REAL>(ScalePx(4, dpi));
    Gdiplus::REAL d = static_cast<Gdiplus::REAL>(size) - pad * 2.0f;

    // Soft ambient shadow ring
    BYTE shadowAlpha = static_cast<BYTE>(50.0f + 28.0f * t);
    Gdiplus::SolidBrush shadowBrush(Gdiplus::Color(shadowAlpha, 0, 0, 0));
    g.FillEllipse(&shadowBrush, pad - 1.5f, pad + 1.0f, d + 3.0f, d + 3.0f);

    // Main frosted sphere
    Gdiplus::SolidBrush bgBrush(pal.ballBg);
    g.FillEllipse(&bgBrush, pad, pad, d, d);

    // Outer highlight ring
    Gdiplus::Pen ringPen(LerpColor(pal.ballRing, pal.accent, t), 1.3f + 0.8f * t);
    g.DrawEllipse(&ringPen, pad + 0.5f, pad + 0.5f, d - 1.0f, d - 1.0f);

    // Center 2x2 launcher grid glyph
    Gdiplus::REAL cx = static_cast<Gdiplus::REAL>(size) * 0.5f;
    Gdiplus::REAL cy = static_cast<Gdiplus::REAL>(size) * 0.5f;
    Gdiplus::REAL sq = static_cast<Gdiplus::REAL>(ScalePx(6, dpi)) * (1.0f + 0.12f * t);
    Gdiplus::REAL gap = static_cast<Gdiplus::REAL>(ScalePx(3, dpi));
    Gdiplus::REAL total = sq * 2.0f + gap;
    Gdiplus::REAL x0 = cx - total * 0.5f;
    Gdiplus::REAL y0 = cy - total * 0.5f;

    Gdiplus::SolidBrush tileBrush(pal.textPrimary);
    Gdiplus::SolidBrush accentBrush(pal.accent);
    FillRoundedRect(g, Gdiplus::RectF(x0, y0, sq, sq), 1.6f, accentBrush);
    FillRoundedRect(g, Gdiplus::RectF(x0 + sq + gap, y0, sq, sq), 1.6f, tileBrush);
    FillRoundedRect(g, Gdiplus::RectF(x0, y0 + sq + gap, sq, sq), 1.6f, tileBrush);
    FillRoundedRect(g, Gdiplus::RectF(x0 + sq + gap, y0 + sq + gap, sq, sq), 1.6f, tileBrush);
}

void DrawerRenderer::RenderEdgePill(
    OffscreenSurface& surface,
    int width,
    int height,
    UINT dpi,
    float hoverAnim,
    bool darkMode,
    DockSide side) {
    if (!surface.EnsureSize(width, height)) {
        return;
    }
    surface.Clear();

    Gdiplus::Bitmap canvas(width, height, width * 4, PixelFormat32bppPARGB, surface.Bits());
    Gdiplus::Graphics g(&canvas);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    const float t = Clamp01(hoverAnim);
    const ThemePalette pal = GetThemePalette(darkMode);
    Gdiplus::REAL w = static_cast<Gdiplus::REAL>(width);
    Gdiplus::REAL h = static_cast<Gdiplus::REAL>(height);

    // Subtle glass pill anchored flush against screen edge
    Gdiplus::Color pillCol = ScaleAlpha(pal.edgePillBg, 0.65f + 0.35f * t);
    Gdiplus::SolidBrush pillBrush(pillCol);
    Gdiplus::RectF pillRect(
        side == DockSide::Left ? -6.0f : 2.0f,
        2.0f,
        w + 4.0f,
        h - 4.0f);
    FillRoundedRect(g, pillRect, static_cast<Gdiplus::REAL>(ScalePx(7, dpi)), pillBrush);

    // Glowing vertical pull indicator bar
    Gdiplus::REAL barW = static_cast<Gdiplus::REAL>(ScalePx(30, dpi)) * 0.1f +
                         static_cast<Gdiplus::REAL>(ScalePx(10, dpi)) * 0.1f * t;
    Gdiplus::REAL barH = h * (0.40f + 0.14f * t);
    Gdiplus::REAL barX = (side == DockSide::Left)
                             ? static_cast<Gdiplus::REAL>(ScalePx(3, dpi))
                             : (w - barW - static_cast<Gdiplus::REAL>(ScalePx(3, dpi)));
    Gdiplus::REAL barY = (h - barH) * 0.5f;
    Gdiplus::SolidBrush barBrush(LerpColor(pal.edgePillBar, pal.accent, t));
    FillRoundedRect(g, Gdiplus::RectF(barX, barY, barW, barH), barW * 0.5f, barBrush);
}

} // namespace deskdrawer
