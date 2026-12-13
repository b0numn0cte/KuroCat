#pragma once
// Native Cairo plugin overlay renderer for Linux (logical 360x320 coordinate space).
// Drawn on top of the cat only when PluginRuntime::overlay().hasAnyOverlay is true.
#include <cairo.h>
#include <algorithm>
#include <cmath>
#include <string>
#include "../../shared/PluginRuntime.hpp"

namespace kuro_linux_plugin_ui {

inline void roundedRectPath(cairo_t* cr, double x, double y, double w, double h, double r) {
    double rad = std::min({ r, w * 0.5, h * 0.5 });
    constexpr double pi = 3.14159265358979323846;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - rad, y + rad, rad, -pi * 0.5, 0.0);
    cairo_arc(cr, x + w - rad, y + h - rad, rad, 0.0, pi * 0.5);
    cairo_arc(cr, x + rad, y + h - rad, rad, pi * 0.5, pi);
    cairo_arc(cr, x + rad, y + rad, rad, pi, pi * 1.5);
    cairo_close_path(cr);
}

inline void drawPill(cairo_t* cr, double x, double y, double w, double h, double r,
                     double fr, double fg, double fb, double fa,
                     double sr, double sg, double sb, double sa, double sw = 1.2) {
    roundedRectPath(cr, x, y, w, h, r);
    cairo_set_source_rgba(cr, fr, fg, fb, fa);
    cairo_fill_preserve(cr);
    if (sa > 0.0 && sw > 0.0) {
        cairo_set_source_rgba(cr, sr, sg, sb, sa);
        cairo_set_line_width(cr, sw);
        cairo_stroke(cr);
    } else {
        cairo_new_path(cr);
    }
}

inline void drawTextCentered(cairo_t* cr, const std::string& text, double cx, double cy,
                             double fontSize, double r, double g, double b, double a) {
    if (text.empty()) return;
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, fontSize);
    cairo_text_extents_t ext{};
    cairo_text_extents(cr, text.c_str(), &ext);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_move_to(cr, cx - ext.width * 0.5 - ext.x_bearing, cy - ext.height * 0.5 - ext.y_bearing);
    cairo_show_text(cr, text.c_str());
}

inline void drawTextLeft(cairo_t* cr, const std::string& text, double x, double cy,
                         double fontSize, double r, double g, double b, double a) {
    if (text.empty()) return;
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, fontSize);
    cairo_text_extents_t ext{};
    cairo_text_extents(cr, text.c_str(), &ext);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_move_to(cr, x, cy - ext.height * 0.5 - ext.y_bearing);
    cairo_show_text(cr, text.c_str());
}

inline void drawOverlays(cairo_t* cr, const kuro_plugin::OverlaySnapshot& ov) {
    if (!ov.hasAnyOverlay) return;
    constexpr double pi = 3.14159265358979323846;

    cairo_save(cr);

    // 1. Typing combo particles
    for (const auto& sp : ov.particles) {
        double lifeT = std::clamp(1.0 - (double)sp.age / std::max(0.05, (double)sp.life), 0.0, 1.0);
        if (lifeT < 0.03) continue;
        double r = sp.size * (0.65 + 0.35 * lifeT);
        cairo_set_source_rgba(cr, sp.color.r / 255.0, sp.color.g / 255.0, sp.color.b / 255.0, lifeT * 0.92);
        cairo_new_path(cr);
        cairo_move_to(cr, sp.x, sp.y - r);
        cairo_line_to(cr, sp.x + r * 0.28, sp.y - r * 0.28);
        cairo_line_to(cr, sp.x + r, sp.y);
        cairo_line_to(cr, sp.x + r * 0.28, sp.y + r * 0.28);
        cairo_line_to(cr, sp.x, sp.y + r);
        cairo_line_to(cr, sp.x - r * 0.28, sp.y + r * 0.28);
        cairo_line_to(cr, sp.x - r, sp.y);
        cairo_line_to(cr, sp.x - r * 0.28, sp.y - r * 0.28);
        cairo_close_path(cr);
        cairo_fill(cr);
    }

    // 2. Skin-swap theater curtain & bubble
    if (ov.showTheaterBubble && ov.theaterAlpha > 0.02f) {
        if (ov.theaterCurtainProgress > 0.02f) {
            double cw = 180.0 * ov.theaterCurtainProgress;
            cairo_set_source_rgba(cr, 0.47, 0.09, 0.13, 0.82 * ov.theaterCurtainProgress);
            cairo_rectangle(cr, 0.0, 0.0, cw, 320.0);
            cairo_rectangle(cr, 360.0 - cw, 0.0, cw, 320.0);
            cairo_fill(cr);
        }
        double a = 0.94 * ov.theaterAlpha;
        double bw = 186.0, bh = 26.0, bx = (360.0 - bw) * 0.5, by = 14.0;
        if (ov.theaterTheme == "dark") {
            drawPill(cr, bx, by, bw, bh, 12.0, 0.09, 0.10, 0.13, a, 0.85, 0.47, 0.02, a, 1.4);
            drawTextCentered(cr, ov.theaterText, bx + bw * 0.5, by + bh * 0.5, 10.5, 0.97, 0.98, 0.99, a);
        } else if (ov.theaterTheme == "candy") {
            drawPill(cr, bx, by, bw, bh, 12.0, 1.0, 0.95, 0.96, a, 0.96, 0.45, 0.71, a, 1.4);
            drawTextCentered(cr, ov.theaterText, bx + bw * 0.5, by + bh * 0.5, 10.5, 0.14, 0.10, 0.08, a);
        } else {
            drawPill(cr, bx, by, bw, bh, 12.0, 1.0, 0.98, 0.93, a, 0.85, 0.47, 0.02, a, 1.4);
            drawTextCentered(cr, ov.theaterText, bx + bw * 0.5, by + bh * 0.5, 10.5, 0.14, 0.10, 0.08, a);
        }
    }

    // 3. Hover-transparent indicator pill
    if (ov.showHoverPill) {
        drawPill(cr, 10.0, 10.0, 52.0, 20.0, 10.0, 0.09, 0.10, 0.12, 0.84, 0.99, 0.90, 0.54, 0.55, 1.0);
        drawTextCentered(cr, std::to_string(ov.hoverOpacityPct) + "%", 36.0, 20.0, 9.0, 0.99, 0.90, 0.54, 1.0);
    }

    // 4. Privacy shield badge
    if (ov.showPrivacyBadge) {
        double w = 96.0, h = 22.0;
        double x = (ov.privacyPosition == "top-left") ? 10.0
                 : (ov.privacyPosition == "top-right") ? (360.0 - w - 10.0)
                 : (360.0 - w) * 0.5;
        double y = (ov.privacyPosition == "bottom-center") ? (320.0 - h - 10.0) : 10.0;
        double a = ov.privacyActive ? 0.93 : 0.65;
        double crR = ov.privacyColor.r / 255.0, crG = ov.privacyColor.g / 255.0, crB = ov.privacyColor.b / 255.0;
        if (ov.privacyRipple) {
            drawPill(cr, x - 3.0, y - 3.0, w + 6.0, h + 6.0, 13.0, crR, crG, crB, 0.18, 0, 0, 0, 0, 0);
        }
        drawPill(cr, x, y, w, h, 11.0, 1.0, 0.99, 0.97, a, crR, crG, crB, a, 1.3);
        cairo_set_source_rgba(cr, crR, crG, crB, a);
        cairo_arc(cr, x + 11.5, y + h * 0.5, 3.5, 0.0, pi * 2.0);
        cairo_fill(cr);
        const char* label = ov.privacyActive
            ? kuro_i18n::tr("隐私保护中", "PRIVACY ON", "ЗАЩИТА")
            : kuro_i18n::tr("隐私守护待命", "SHIELD IDLE", "ОЖИДАНИЕ");
        drawTextLeft(cr, label, x + 19.0, y + h * 0.5, 8.5, 0.09, 0.10, 0.12, a);
    }

    // 5. CapsLock badge
    if (ov.showCapsBadge) {
        double s = std::clamp((double)ov.capsScale, 0.8, 1.4);
        double w = 68.0 * s, h = 22.0 * s;
        double x = (ov.capsPosition == "top-right" || ov.capsPosition == "bottom-right") ? (360.0 - w - 10.0) : 10.0;
        double y = (ov.capsPosition == "top-left" || ov.capsPosition == "top-right") ? 10.0 : (320.0 - h - 10.0);
        double crR = ov.capsColor.r / 255.0, crG = ov.capsColor.g / 255.0, crB = ov.capsColor.b / 255.0;
        if (ov.capsActive) {
            drawPill(cr, x, y, w, h, 9.0 * s, 1.0, 0.97, 0.93, 0.95, crR, crG, crB, 0.96, 1.5);
            cairo_set_source_rgba(cr, crR, crG, crB, 1.0);
            cairo_arc(cr, x + 10.0 * s, y + h * 0.5, 3.0 * s, 0.0, pi * 2.0);
            cairo_fill(cr);
            drawTextCentered(cr, "CAPS", x + 15.0 * s + (w - 18.0 * s) * 0.5, y + h * 0.5, 9.0 * s, 0.09, 0.10, 0.12, 1.0);
        } else {
            drawPill(cr, x, y, w, h, 9.0 * s, 0.11, 0.12, 0.14, 0.68, 0.58, 0.64, 0.72, 0.48, 1.0);
            cairo_set_source_rgba(cr, 0.58, 0.64, 0.72, 0.55);
            cairo_arc(cr, x + 10.0 * s, y + h * 0.5, 3.0 * s, 0.0, pi * 2.0);
            cairo_fill(cr);
            drawTextCentered(cr, "caps", x + 15.0 * s + (w - 18.0 * s) * 0.5, y + h * 0.5, 9.0 * s, 0.80, 0.84, 0.88, 0.80);
        }
    }

    // 6. Typing combo pill
    if (ov.showComboPill) {
        double w = 96.0, h = 24.0, x = 10.0, y = ov.showHoverPill ? 34.0 : 10.0;
        drawPill(cr, x, y, w, h, 10.0, 0.09, 0.10, 0.12, 0.88, 0.98, 0.75, 0.14, 0.75, 1.2);
        std::string text;
        if (ov.showComboNumber && ov.comboCount > 0) text += std::to_string(ov.comboCount) + "x";
        if (ov.showKpm && ov.kpm > 0) {
            if (!text.empty()) text += " · ";
            text += std::to_string(ov.kpm) + " KPM";
        }
        drawTextCentered(cr, text, x + w * 0.5, y + h * 0.5, 9.0, 0.99, 0.88, 0.28, 1.0);
    }

    // 7. Pomodoro interactive floating widget
    if (ov.showPomodoro) {
        const auto& b = ov.pomodoroBounds;
        double pulse = ov.pomodoroPulse * 1.4;
        double crR = ov.pomodoroColor.r / 255.0, crG = ov.pomodoroColor.g / 255.0, crB = ov.pomodoroColor.b / 255.0;
        drawPill(cr, b.x - pulse * 0.5, b.y - pulse * 0.5, b.w + pulse, b.h + pulse, 10.0,
                 1.0, 0.99, 0.97, 0.95, crR, crG, crB, 0.58, 1.3);
        double rr = ov.pomodoroCompact ? 9.0 : 11.5;
        double rx = b.x + 16.0, ry = b.y + b.h * 0.5;
        cairo_set_line_width(cr, 2.5);
        cairo_set_source_rgba(cr, 0.09, 0.10, 0.12, 0.16);
        cairo_arc(cr, rx, ry, rr, 0.0, pi * 2.0);
        cairo_stroke(cr);
        cairo_set_source_rgba(cr, crR, crG, crB, 1.0);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        double sweep = std::clamp((double)ov.pomodoroProgress, 0.02, 1.0) * pi * 2.0;
        cairo_arc(cr, rx, ry, rr, -pi * 0.5, -pi * 0.5 + sweep);
        cairo_stroke(cr);

        drawTextLeft(cr, ov.pomodoroTimeText, b.x + 31.0, b.y + b.h * 0.34,
                     ov.pomodoroCompact ? 10.5 : 12.5, 0.09, 0.10, 0.12, 1.0);
        std::string phaseLabel = ov.pomodoroPhaseText + (ov.pomodoroRunning ? " ||" : " >");
        drawTextLeft(cr, phaseLabel, b.x + 31.0, b.y + b.h * 0.72, 8.2, crR, crG, crB, 1.0);
        drawTextCentered(cr, "R", ov.pomodoroResetBtn.x + ov.pomodoroResetBtn.w * 0.5,
                         ov.pomodoroResetBtn.y + ov.pomodoroResetBtn.h * 0.5, 9.5, 0.39, 0.45, 0.55, 0.85);
    }

    // 8. App-focus-mood transient pill
    if (ov.showAppFocusPill && ov.appFocusAlpha > 0.02f) {
        double a = 0.86 * ov.appFocusAlpha;
        double w = 112.0, h = 21.0, x = 10.0, y = 320.0 - h - 10.0;
        if (ov.showCapsBadge && ov.capsPosition == "bottom-left") y -= 28.0;
        drawPill(cr, x, y, w, h, 10.0, 0.09, 0.10, 0.12, a, 0.22, 0.74, 0.97, a * 0.6, 1.0);
        drawTextCentered(cr, ov.appFocusLabel, x + w * 0.5, y + h * 0.5, 8.5, 0.97, 0.98, 0.99, a);
    }

    cairo_restore(cr);
}

} // namespace kuro_linux_plugin_ui
