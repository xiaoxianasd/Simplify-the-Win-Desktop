#pragma once

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

namespace deskdrawer {

struct ThemePalette {
    Gdiplus::Color sidebarBg;
    Gdiplus::Color contentTint;
    Gdiplus::Color divider;
    Gdiplus::Color outerBorder;
    Gdiplus::Color cardHover;
    Gdiplus::Color cardSelected;
    Gdiplus::Color categoryHover;
    Gdiplus::Color categoryActive;
    Gdiplus::Color accent;
    Gdiplus::Color textPrimary;
    Gdiplus::Color textSecondary;
    Gdiplus::Color searchBg;
    Gdiplus::Color searchBorder;
    Gdiplus::Color buttonHover;
    Gdiplus::Color scrollbarThumb;
    Gdiplus::Color ballBg;
    Gdiplus::Color ballRing;
    Gdiplus::Color edgePillBg;
    Gdiplus::Color edgePillBar;
};

inline ThemePalette GetThemePalette(bool darkMode) {
    ThemePalette p{};
    if (darkMode) {
        p.sidebarBg      = Gdiplus::Color(118, 18, 22, 30);
        p.contentTint    = Gdiplus::Color(62, 22, 26, 36);
        p.divider        = Gdiplus::Color(48, 255, 255, 255);
        p.outerBorder    = Gdiplus::Color(60, 255, 255, 255);
        p.cardHover      = Gdiplus::Color(55, 255, 255, 255);
        p.cardSelected   = Gdiplus::Color(85, 96, 175, 255);
        p.categoryHover  = Gdiplus::Color(38, 255, 255, 255);
        p.categoryActive = Gdiplus::Color(70, 96, 175, 255);
        p.accent         = Gdiplus::Color(255, 96, 182, 255);
        p.textPrimary    = Gdiplus::Color(245, 245, 248, 252);
        p.textSecondary  = Gdiplus::Color(180, 196, 206, 222);
        p.searchBg       = Gdiplus::Color(85, 16, 20, 28);
        p.searchBorder   = Gdiplus::Color(68, 255, 255, 255);
        p.buttonHover    = Gdiplus::Color(52, 255, 255, 255);
        p.scrollbarThumb = Gdiplus::Color(115, 220, 230, 245);
        p.ballBg         = Gdiplus::Color(215, 26, 32, 44);
        p.ballRing       = Gdiplus::Color(140, 120, 190, 255);
        p.edgePillBg     = Gdiplus::Color(175, 28, 34, 46);
        p.edgePillBar    = Gdiplus::Color(225, 110, 188, 255);
    } else {
        p.sidebarBg      = Gdiplus::Color(122, 236, 241, 249);
        p.contentTint    = Gdiplus::Color(72, 248, 250, 253);
        p.divider        = Gdiplus::Color(42, 0, 0, 0);
        p.outerBorder    = Gdiplus::Color(46, 0, 0, 0);
        p.cardHover      = Gdiplus::Color(42, 0, 60, 140);
        p.cardSelected   = Gdiplus::Color(64, 0, 110, 210);
        p.categoryHover  = Gdiplus::Color(30, 0, 0, 0);
        p.categoryActive = Gdiplus::Color(52, 0, 112, 214);
        p.accent         = Gdiplus::Color(255, 0, 102, 204);
        p.textPrimary    = Gdiplus::Color(245, 22, 26, 34);
        p.textSecondary  = Gdiplus::Color(185, 86, 96, 112);
        p.searchBg       = Gdiplus::Color(150, 255, 255, 255);
        p.searchBorder   = Gdiplus::Color(54, 0, 0, 0);
        p.buttonHover    = Gdiplus::Color(34, 0, 0, 0);
        p.scrollbarThumb = Gdiplus::Color(110, 80, 92, 110);
        p.ballBg         = Gdiplus::Color(228, 244, 248, 254);
        p.ballRing       = Gdiplus::Color(165, 0, 108, 212);
        p.edgePillBg     = Gdiplus::Color(195, 240, 245, 252);
        p.edgePillBar    = Gdiplus::Color(225, 0, 108, 212);
    }
    return p;
}

inline int ScalePx(int px, UINT dpi) {
    return MulDiv(px, static_cast<int>(dpi), 96);
}

} // namespace deskdrawer
