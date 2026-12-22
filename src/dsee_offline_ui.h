#pragma once

#include <windows.h>
#include <gdiplus.h>
#include <algorithm>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace offline_ui {
inline constexpr int width = 704;
inline constexpr int height = 472;
inline constexpr int footer_height = 64;
inline constexpr auto background = RGB(246, 246, 248);
inline constexpr auto surface = RGB(255, 255, 255);
inline constexpr auto ink = RGB(29, 29, 33);
inline constexpr auto muted = RGB(81, 81, 90);
inline constexpr auto accent = RGB(0, 91, 202);
inline constexpr auto border = RGB(215, 215, 222);
inline constexpr auto drop_fill = surface;

enum class Tone { Ready, Busy, Success, Warning };

inline int scale(int value, UINT dpi) { return MulDiv(value, dpi, 96); }

inline Gdiplus::Color color(COLORREF value) {
    return {GetRValue(value), GetGValue(value), GetBValue(value)};
}

inline Gdiplus::RectF rect(int x, int y, int w, int h) {
    return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h)};
}

inline void rounded(Gdiplus::Graphics& g, Gdiplus::RectF r, float radius, COLORREF fill,
                    COLORREF outline, bool dashed = false) {
    Gdiplus::GraphicsPath path;
    const float d = radius * 2;
    path.AddArc(r.X, r.Y, d, d, 180, 90);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    path.CloseFigure();
    Gdiplus::SolidBrush brush(color(fill));
    g.FillPath(&brush, &path);
    Gdiplus::Pen pen(color(outline));
    if (dashed) pen.SetDashStyle(Gdiplus::DashStyleDash);
    g.DrawPath(&pen, &path);
}

inline COLORREF status_color(Tone tone) {
    switch (tone) {
    case Tone::Busy: return accent;
    case Tone::Success: return RGB(19, 122, 88);
    case Tone::Warning: return RGB(156, 82, 26);
    default: return muted;
    }
}

inline void paint(HWND window, UINT dpi, Tone tone) {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(window, &ps);
    {
        RECT area{};
        GetClientRect(window, &area);
        HBRUSH background_brush = CreateSolidBrush(background);
        FillRect(dc, &area, background_brush);
        DeleteObject(background_brush);

        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        const float zoom = static_cast<float>(dpi) / 96.0f;
        g.ScaleTransform(zoom, zoom);

        const int w = MulDiv(area.right, 96, dpi);
        const int footer = MulDiv(area.bottom, 96, dpi) - footer_height;
        rounded(g, rect(24, 68, w - 48, 108), 12, drop_fill, border, true);
        rounded(g, rect(42, 104, 34, 34), 8, background, background);
        Gdiplus::Pen icon(color(accent), 1.7f);
        icon.SetStartCap(Gdiplus::LineCapRound);
        icon.SetEndCap(Gdiplus::LineCapRound);
        const Gdiplus::PointF arrow[] = {{54, 117}, {59, 112}, {64, 117}};
        const Gdiplus::PointF tray[] = {{51, 120}, {51, 127}, {67, 127}, {67, 120}};
        g.DrawLines(&icon, arrow, 3);
        g.DrawLine(&icon, 59, 112, 59, 123);
        g.DrawLines(&icon, tray, 4);
        rounded(g, rect(90, 117, w - 266, 36), 7, surface, border);

        rounded(g, rect(24, 226, w - 48, 132), 12, surface, border);
        rounded(g, rect(42, 308, w - 220, 34), 7, surface, border);

        Gdiplus::SolidBrush footer_brush(color(surface));
        g.FillRectangle(&footer_brush, rect(0, footer, w, footer_height));
        Gdiplus::Pen divider(color(border));
        g.DrawLine(&divider, 0, footer, w, footer);
        Gdiplus::SolidBrush indicator(color(status_color(tone)));
        g.FillEllipse(&indicator, rect(24, footer + 27, 7, 7));
    }
    EndPaint(window, &ps);
}

inline void draw_button(const DRAWITEMSTRUCT& item, UINT dpi) {
    const bool primary = item.CtlID == 3;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) != 0;
    const COLORREF fill = disabled ? RGB(239, 239, 242)
        : primary ? (pressed ? RGB(0, 71, 162) : accent)
                  : (pressed ? RGB(232, 232, 239) : surface);
    HBRUSH backdrop = CreateSolidBrush(surface);
    FillRect(item.hDC, &item.rcItem, backdrop);
    DeleteObject(backdrop);
    {
        Gdiplus::Graphics g(item.hDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        const auto& r = item.rcItem;
        const COLORREF edge = primary && !disabled ? fill : focused ? accent : border;
        rounded(g, rect(r.left + 1, r.top + 1, r.right - r.left - 2, r.bottom - r.top - 2),
                static_cast<float>(scale(8, dpi)), fill, edge);
    }
    wchar_t label[80]{};
    GetWindowTextW(item.hwndItem, label, ARRAYSIZE(label));
    const int saved = SaveDC(item.hDC);
    SelectObject(item.hDC, reinterpret_cast<HFONT>(SendMessageW(item.hwndItem, WM_GETFONT, 0, 0)));
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, disabled ? RGB(102, 114, 138) : primary ? surface : ink);
    RECT text = item.rcItem;
    DrawTextW(item.hDC, label, -1, &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (focused && !(item.itemState & ODS_NOFOCUSRECT)) {
        InflateRect(&text, -scale(5, dpi), -scale(5, dpi));
        DrawFocusRect(item.hDC, &text);
    }
    RestoreDC(item.hDC, saved);
}
}
