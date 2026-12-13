#pragma once
// Native GDI+ plugin overlay renderer for Windows (logical 360x320 coordinate space).
// Drawn on top of the cat only when PluginRuntime::overlay().hasAnyOverlay is true.
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <string>
#include "../../shared/PluginRuntime.hpp"

namespace kuro_win_plugin_ui {

inline std::wstring toW(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)std::max(0, n), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

inline void addRoundedRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = std::min({ r * 2.0f, w, h });
    if (d <= 0.1f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

inline void fillRoundedPill(Gdiplus::Graphics& g, float x, float y, float w, float h, float r,
                            Gdiplus::Color fill, Gdiplus::Color stroke, float strokeW = 1.2f) {
    Gdiplus::GraphicsPath p;
    addRoundedRect(p, x, y, w, h, r);
    Gdiplus::SolidBrush sb(fill);
    g.FillPath(&sb, &p);
    if (stroke.GetA() > 0 && strokeW > 0.0f) {
        Gdiplus::Pen pen(stroke, strokeW);
        g.DrawPath(&pen, &p);
    }
}

inline void drawOverlays(Gdiplus::Graphics& g, const kuro_plugin::OverlaySnapshot& ov) {
    if (!ov.hasAnyOverlay) return;
    using namespace Gdiplus;

    GraphicsState st = g.Save();
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

    FontFamily ff(L"Segoe UI");
    Font fontBold(&ff, 10.5f, FontStyleBold, UnitPixel);
    Font fontSmall(&ff, 8.5f, FontStyleBold, UnitPixel);
    Font fontLarge(&ff, 13.0f, FontStyleBold, UnitPixel);
    StringFormat fmtCenter;
    fmtCenter.SetAlignment(StringAlignmentCenter);
    fmtCenter.SetLineAlignment(StringAlignmentCenter);
    StringFormat fmtLeft;
    fmtLeft.SetAlignment(StringAlignmentNear);
    fmtLeft.SetLineAlignment(StringAlignmentCenter);

    // 1. Typing combo particles
    for (const auto& sp : ov.particles) {
        float lifeT = std::clamp(1.0f - sp.age / std::max(0.05f, sp.life), 0.0f, 1.0f);
        BYTE a = (BYTE)std::round(lifeT * 235.0f);
        if (a < 6) continue;
        float r = sp.size * (0.65f + 0.35f * lifeT);
        PointF star[8] = {
            { sp.x, sp.y - r }, { sp.x + r * 0.28f, sp.y - r * 0.28f },
            { sp.x + r, sp.y }, { sp.x + r * 0.28f, sp.y + r * 0.28f },
            { sp.x, sp.y + r }, { sp.x - r * 0.28f, sp.y + r * 0.28f },
            { sp.x - r, sp.y }, { sp.x - r * 0.28f, sp.y - r * 0.28f }
        };
        SolidBrush sb(Color(a, sp.color.r, sp.color.g, sp.color.b));
        g.FillPolygon(&sb, star, 8);
    }

    // 2. Skin-swap theater curtain & bubble
    if (ov.showTheaterBubble && ov.theaterAlpha > 0.02f) {
        if (ov.theaterCurtainProgress > 0.02f) {
            float cw = 180.0f * ov.theaterCurtainProgress;
            BYTE ca = (BYTE)std::round(210.0f * ov.theaterCurtainProgress);
            SolidBrush cb(Color(ca, 120, 24, 34));
            g.FillRectangle(&cb, 0.0f, 0.0f, cw, 320.0f);
            g.FillRectangle(&cb, 360.0f - cw, 0.0f, cw, 320.0f);
        }
        BYTE a = (BYTE)std::round(240.0f * ov.theaterAlpha);
        Color bg = (ov.theaterTheme == "dark") ? Color(a, 24, 26, 34)
                 : (ov.theaterTheme == "candy") ? Color(a, 255, 241, 246)
                 : Color(a, 255, 251, 238);
        Color fg = (ov.theaterTheme == "dark") ? Color(a, 248, 250, 252) : Color(a, 35, 26, 20);
        Color bd = (ov.theaterTheme == "candy") ? Color(a, 244, 114, 182) : Color(a, 217, 119, 6);
        float bw = 186.0f, bh = 26.0f, bx = (360.0f - bw) * 0.5f, by = 14.0f;
        fillRoundedPill(g, bx, by, bw, bh, 12.0f, bg, bd, 1.4f);
        SolidBrush tb(fg);
        std::wstring wt = toW(ov.theaterText);
        g.DrawString(wt.c_str(), -1, &fontBold, RectF(bx + 6, by, bw - 12, bh), &fmtCenter, &tb);
    }

    // 3. Hover-transparent indicator pill
    if (ov.showHoverPill) {
        float w = 52.0f, h = 20.0f, x = 10.0f, y = 10.0f;
        fillRoundedPill(g, x, y, w, h, 10.0f, Color(214, 23, 25, 30), Color(140, 253, 230, 138), 1.0f);
        std::wstring txt = std::to_wstring(ov.hoverOpacityPct) + L"%";
        SolidBrush tb(Color(255, 253, 230, 138));
        g.DrawString(txt.c_str(), -1, &fontSmall, RectF(x, y, w, h), &fmtCenter, &tb);
    }

    // 4. Privacy shield badge
    if (ov.showPrivacyBadge) {
        float w = 96.0f, h = 22.0f;
        float x = (ov.privacyPosition == "top-left") ? 10.0f
                : (ov.privacyPosition == "top-right") ? (360.0f - w - 10.0f)
                : (360.0f - w) * 0.5f;
        float y = (ov.privacyPosition == "bottom-center") ? (320.0f - h - 10.0f) : 10.0f;
        BYTE bgA = ov.privacyActive ? 236 : 165;
        Color accent(bgA, ov.privacyColor.r, ov.privacyColor.g, ov.privacyColor.b);
        if (ov.privacyRipple) {
            fillRoundedPill(g, x - 3.0f, y - 3.0f, w + 6.0f, h + 6.0f, 13.0f, Color(42, ov.privacyColor.r, ov.privacyColor.g, ov.privacyColor.b), Color(0, 0, 0, 0), 0.0f);
        }
        fillRoundedPill(g, x, y, w, h, 11.0f, Color(bgA, 255, 253, 249), accent, 1.3f);
        SolidBrush dot(accent);
        g.FillEllipse(&dot, x + 8.0f, y + 7.5f, 7.0f, 7.0f);
        SolidBrush tb(Color(bgA, 23, 25, 30));
        const wchar_t* label = ov.privacyActive
            ? kuro_i18n::tr(L"隐私保护中", L"PRIVACY ON", L"ЗАЩИТА")
            : kuro_i18n::tr(L"隐私守护待命", L"SHIELD IDLE", L"ОЖИДАНИЕ");
        g.DrawString(label, -1, &fontSmall, RectF(x + 18.0f, y, w - 22.0f, h), &fmtLeft, &tb);
    }

    // 5. CapsLock badge
    if (ov.showCapsBadge) {
        float s = std::clamp(ov.capsScale, 0.8f, 1.4f);
        float w = 68.0f * s, h = 22.0f * s;
        float x = (ov.capsPosition == "top-right" || ov.capsPosition == "bottom-right") ? (360.0f - w - 10.0f) : 10.0f;
        float y = (ov.capsPosition == "top-left" || ov.capsPosition == "top-right") ? 10.0f : (320.0f - h - 10.0f);
        Color bg = ov.capsActive ? Color(242, 255, 247, 237) : Color(172, 28, 30, 36);
        Color bd = ov.capsActive ? Color(245, ov.capsColor.r, ov.capsColor.g, ov.capsColor.b) : Color(120, 148, 163, 184);
        Color fg = ov.capsActive ? Color(255, 23, 25, 30) : Color(200, 203, 213, 225);
        fillRoundedPill(g, x, y, w, h, 9.0f * s, bg, bd, ov.capsActive ? 1.5f : 1.0f);
        SolidBrush led(ov.capsActive ? Color(255, ov.capsColor.r, ov.capsColor.g, ov.capsColor.b) : Color(130, 148, 163, 184));
        g.FillEllipse(&led, x + 7.0f * s, y + (h - 6.0f * s) * 0.5f, 6.0f * s, 6.0f * s);
        SolidBrush tb(fg);
        g.DrawString(ov.capsActive ? L"CAPS" : L"caps", -1, &fontSmall, RectF(x + 15.0f * s, y, w - 18.0f * s, h), &fmtCenter, &tb);
    }

    // 6. Typing combo pill
    if (ov.showComboPill) {
        float w = 96.0f, h = 24.0f, x = 10.0f, y = ov.showHoverPill ? 34.0f : 10.0f;
        fillRoundedPill(g, x, y, w, h, 10.0f, Color(224, 23, 25, 30), Color(190, 251, 191, 36), 1.2f);
        std::wstring text;
        if (ov.showComboNumber && ov.comboCount > 0) text += std::to_wstring(ov.comboCount) + L"x";
        if (ov.showKpm && ov.kpm > 0) {
            if (!text.empty()) text += L" · ";
            text += std::to_wstring(ov.kpm) + L" KPM";
        }
        SolidBrush tb(Color(255, 253, 224, 71));
        g.DrawString(text.c_str(), -1, &fontSmall, RectF(x + 4, y, w - 8, h), &fmtCenter, &tb);
    }

    // 7. Pomodoro interactive floating widget
    if (ov.showPomodoro) {
        const auto& b = ov.pomodoroBounds;
        float pulseExpand = ov.pomodoroPulse * 1.4f;
        Color accent(255, ov.pomodoroColor.r, ov.pomodoroColor.g, ov.pomodoroColor.b);
        fillRoundedPill(g, b.x - pulseExpand * 0.5f, b.y - pulseExpand * 0.5f,
                        b.w + pulseExpand, b.h + pulseExpand, 10.0f,
                        Color(242, 255, 253, 249), Color(145, ov.pomodoroColor.r, ov.pomodoroColor.g, ov.pomodoroColor.b), 1.3f);
        // Progress ring
        float rr = ov.pomodoroCompact ? 9.0f : 11.5f;
        float rx = b.x + 16.0f, ry = b.y + b.h * 0.5f;
        Pen trackPen(Color(42, 23, 25, 30), 2.5f);
        g.DrawEllipse(&trackPen, rx - rr, ry - rr, rr * 2.0f, rr * 2.0f);
        Pen progPen(accent, 2.5f);
        progPen.SetStartCap(LineCapRound);
        progPen.SetEndCap(LineCapRound);
        float sweep = std::clamp(ov.pomodoroProgress, 0.02f, 1.0f) * 360.0f;
        g.DrawArc(&progPen, rx - rr, ry - rr, rr * 2.0f, rr * 2.0f, -90.0f, sweep);

        SolidBrush timeBr(Color(255, 23, 25, 30));
        std::wstring wt = toW(ov.pomodoroTimeText);
        g.DrawString(wt.c_str(), -1, ov.pomodoroCompact ? &fontBold : &fontLarge,
                     RectF(b.x + 31.0f, b.y + 3.0f, b.w - 50.0f, b.h * 0.55f), &fmtLeft, &timeBr);

        SolidBrush phaseBr(accent);
        std::wstring wp = toW(ov.pomodoroPhaseText) + (ov.pomodoroRunning ? L" ⏸" : L" ▶");
        g.DrawString(wp.c_str(), -1, &fontSmall,
                     RectF(b.x + 31.0f, b.y + b.h * 0.50f, b.w - 50.0f, b.h * 0.44f), &fmtLeft, &phaseBr);

        // Compact reset button on right side
        SolidBrush resetBr(Color(180, 100, 116, 139));
        g.DrawString(L"↺", -1, &fontBold, RectF(ov.pomodoroResetBtn.x, ov.pomodoroResetBtn.y, ov.pomodoroResetBtn.w, ov.pomodoroResetBtn.h), &fmtCenter, &resetBr);
    }

    // 8. App-focus-mood transient pill
    if (ov.showAppFocusPill && ov.appFocusAlpha > 0.02f) {
        BYTE a = (BYTE)std::round(220.0f * ov.appFocusAlpha);
        float w = 112.0f, h = 21.0f, x = 10.0f, y = 320.0f - h - 10.0f;
        if (ov.showCapsBadge && (ov.capsPosition == "bottom-left")) y -= 28.0f;
        fillRoundedPill(g, x, y, w, h, 10.0f, Color(a, 23, 25, 30), Color((BYTE)(a * 0.6f), 56, 189, 248), 1.0f);
        SolidBrush tb(Color(a, 248, 250, 252));
        std::wstring wl = toW(ov.appFocusLabel);
        g.DrawString(wl.c_str(), -1, &fontSmall, RectF(x + 6, y, w - 12, h), &fmtCenter, &tb);
    }

    g.Restore(st);
}

} // namespace kuro_win_plugin_ui
