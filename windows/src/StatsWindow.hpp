#pragma once
// The Statistics window of the Windows app: one GDI-painted surface, redrawn once a second
// while it is open. It shows the counters of StatsTracker.hpp for one chosen period.
#include <windows.h>
#include <windowsx.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <functional>
#include <string>
#include <vector>
#include "StatsTracker.hpp"

namespace kuro_stats_window {

using kuro_stats::kPeriodCount;

enum Row { RowKeys, RowChars, RowClicks, RowWheel, RowTravel, RowActive, RowAverage, RowPeak, RowCount };

/// Everything the window says, in one of the UI languages (0 = \u7B80\u4F53\u4E2D\u6587, 1 = English, 2 = \u0420\u0443\u0441\u0441\u043A\u0438\u0439).
struct Strings {
    std::wstring title, speedNow, charsPerMinute, chartTitle, chartEmpty, note, reset, resetConfirm;
    std::wstring hour, minute, second, km, metre, clickL, clickR, clickM;
    std::wstring period[kPeriodCount];
    std::wstring row[RowCount];
};

inline Strings strings(int lang) {
    Strings s;
    const bool en = lang == 1;
    const bool ru = lang == 2;
    s.title = ru ? L"\u0421\u0442\u0430\u0442\u0438\u0441\u0442\u0438\u043A\u0430 KuroCat" : en ? L"KuroCat Statistics" : L"KuroCat \u7EDF\u8BA1";
    s.speedNow = ru ? L"\u0421\u0435\u0439\u0447\u0430\u0441" : en ? L"Now" : L"\u5F53\u524D";
    s.charsPerMinute = ru ? L"\u0437\u043D/\u043C\u0438\u043D" : en ? L"chars/min" : L"\u5B57\u7B26/\u5206";
    s.period[0] = ru ? L"\u041C\u0438\u043D\u0443\u0442\u0430" : en ? L"Minute" : L"1 \u5206\u949F";
    s.period[1] = ru ? L"\u0427\u0430\u0441" : en ? L"Hour" : L"1 \u5C0F\u65F6";
    s.period[2] = ru ? L"\u0421\u0435\u0433\u043E\u0434\u043D\u044F" : en ? L"Today" : L"\u4ECA\u5929";
    s.period[3] = ru ? L"7 \u0434\u043D\u0435\u0439" : en ? L"7 days" : L"7 \u5929";
    s.period[4] = ru ? L"\u041C\u0435\u0441\u044F\u0446" : en ? L"Month" : L"\u672C\u6708";
    s.period[5] = ru ? L"\u0413\u043E\u0434" : en ? L"Year" : L"\u4ECA\u5E74";
    s.period[6] = ru ? L"\u0412\u0441\u0451 \u0432\u0440\u0435\u043C\u044F" : en ? L"All time" : L"\u603B\u8BA1";
    s.row[RowKeys] = ru ? L"\u041D\u0430\u0436\u0430\u0442\u0438\u044F \u043A\u043B\u0430\u0432\u0438\u0448" : en ? L"Key presses" : L"\u6309\u952E\u6B21\u6570";
    s.row[RowChars] = ru ? L"\u0421\u0438\u043C\u0432\u043E\u043B\u044B" : en ? L"Characters" : L"\u5B57\u7B26";
    s.row[RowClicks] = ru ? L"\u041A\u043B\u0438\u043A\u0438 \u043C\u044B\u0448\u0438" : en ? L"Mouse clicks" : L"\u9F20\u6807\u70B9\u51FB";
    s.row[RowWheel] = ru ? L"\u041F\u0440\u043E\u043A\u0440\u0443\u0442\u043A\u0430 \u043A\u043E\u043B\u0451\u0441\u0438\u043A\u043E\u043C" : en ? L"Scrolls" : L"\u6EDA\u8F6E";
    s.row[RowTravel] = ru ? L"\u041F\u0443\u0442\u044C \u043C\u044B\u0448\u0438" : en ? L"Mouse distance" : L"\u9F20\u6807\u79FB\u52A8\u8DDD\u79BB";
    s.row[RowActive] = ru ? L"\u0412\u0440\u0435\u043C\u044F \u0430\u043A\u0442\u0438\u0432\u043D\u043E\u0441\u0442\u0438" : en ? L"Active time" : L"\u6D3B\u8DC3\u65F6\u95F4";
    s.row[RowAverage] = ru ? L"\u0421\u0440\u0435\u0434\u043D\u044F\u044F \u0441\u043A\u043E\u0440\u043E\u0441\u0442\u044C" : en ? L"Average speed" : L"\u5E73\u5747\u901F\u5EA6";
    s.row[RowPeak] = ru ? L"\u041F\u0438\u043A\u043E\u0432\u0430\u044F \u0441\u043A\u043E\u0440\u043E\u0441\u0442\u044C" : en ? L"Peak speed" : L"\u5CF0\u503C\u901F\u5EA6";
    s.clickL = ru ? L"\u043B\u0435\u0432\u044B\u0435" : en ? L"left" : L"\u5DE6";
    s.clickR = ru ? L"\u043F\u0440\u0430\u0432\u044B\u0435" : en ? L"right" : L"\u53F3";
    s.clickM = ru ? L"\u0441\u0440\u0435\u0434\u043D\u0438\u0435" : en ? L"middle" : L"\u4E2D";
    s.hour = ru ? L"\u0447" : en ? L"h" : L"\u5C0F\u65F6";
    s.minute = ru ? L"\u043C\u0438\u043D" : en ? L"min" : L"\u5206";
    s.second = ru ? L"\u0441" : en ? L"s" : L"\u79D2";
    s.km = ru ? L"\u043A\u043C" : en ? L"km" : L"\u5343\u7C73";
    s.metre = ru ? L"\u043C" : en ? L"m" : L"\u7C73";
    s.chartTitle = ru ? L"\u0421\u0438\u043C\u0432\u043E\u043B\u044B \u0437\u0430 \u043F\u043E\u0441\u043B\u0435\u0434\u043D\u0438\u0435 14 \u0434\u043D\u0435\u0439" : en ? L"Characters typed, last 14 days" : L"\u6700\u8FD1 14 \u5929\u8F93\u5165\u7684\u5B57\u7B26";
    s.chartEmpty = ru ? L"\u041F\u043E\u043A\u0430 \u043D\u0435\u0442 \u0434\u0430\u043D\u043D\u044B\u0445" : en ? L"Nothing yet" : L"\u8FD8\u6CA1\u6709\u6570\u636E";
    s.note = ru ? L"\u0425\u0440\u0430\u043D\u044F\u0442\u0441\u044F \u0442\u043E\u043B\u044C\u043A\u043E \u0447\u0438\u0441\u043B\u0430: \u0441\u0430\u043C\u0438 \u043A\u043B\u0430\u0432\u0438\u0448\u0438 \u0438 \u0442\u0435\u043A\u0441\u0442 \u043D\u0435 \u0437\u0430\u043F\u0438\u0441\u044B\u0432\u0430\u044E\u0442\u0441\u044F."
                : en ? L"Only counts are kept \u2014 never which keys were pressed."
                     : L"\u53EA\u4FDD\u5B58\u6570\u91CF\uFF0C\u4E0D\u8BB0\u5F55\u5177\u4F53\u6309\u4E86\u54EA\u4E9B\u952E\u3002";
    s.reset = ru ? L"\u0421\u0431\u0440\u043E\u0441\u0438\u0442\u044C \u0441\u0442\u0430\u0442\u0438\u0441\u0442\u0438\u043A\u0443\u2026" : en ? L"Reset statistics..." : L"\u6E05\u7A7A\u7EDF\u8BA1\u2026";
    s.resetConfirm = ru ? L"\u0423\u0434\u0430\u043B\u0438\u0442\u044C \u0432\u0441\u044E \u0441\u0442\u0430\u0442\u0438\u0441\u0442\u0438\u043A\u0443 \u0437\u0430 \u0432\u0441\u0451 \u0432\u0440\u0435\u043C\u044F?"
                        : en ? L"Delete all statistics collected so far?"
                             : L"\u8981\u5220\u9664\u5230\u76EE\u524D\u4E3A\u6B62\u7684\u5168\u90E8\u7EDF\u8BA1\u5417\uFF1F";
    return s;
}

namespace detail {

constexpr wchar_t kClass[] = L"KuroCatStatsWindowClass";
constexpr int kW = 640;             // design pixels at 96 dpi
constexpr int kH = 572;
constexpr int kMargin = 24;
constexpr int kChartDays = 14;
constexpr UINT_PTR kTimer = 1;
constexpr double kMetresPerPixel = 0.000264583; // 96 dpi: an estimate, shown with "\u2248"

/// KuroCat's monochrome palette (the same values as kuro_ui in main.cpp).
struct Palette {
    COLORREF bg, chip, border, ink, secondary, accent, onAccent, bar;
};
inline Palette palette(bool dark) {
    return dark ? Palette{RGB(24, 24, 26), RGB(42, 42, 46), RGB(54, 54, 60), RGB(245, 245, 247), RGB(152, 152, 159),
                           RGB(240, 240, 243), RGB(19, 19, 22), RGB(96, 96, 104)}
                 : Palette{RGB(255, 255, 255), RGB(244, 244, 246), RGB(230, 230, 235), RGB(19, 19, 22), RGB(110, 110, 115),
                           RGB(24, 24, 27), RGB(255, 255, 255), RGB(200, 200, 206)};
}

inline double nowEpoch() { return static_cast<double>(std::time(nullptr)); }

/// 1234567 -> "1 234 567" with no-break spaces.
inline std::wstring grouped(uint64_t n) {
    std::wstring digits = std::to_wstring(n);
    for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3)
        digits.insert(static_cast<size_t>(i), 1, L'\u00A0');
    return digits;
}

inline std::wstring fixed(double value, int decimals, wchar_t separator) {
    wchar_t buf[64];
    swprintf(buf, 64, L"%.*f", decimals, value);
    std::wstring out(buf);
    const size_t dot = out.find(L'.');
    if (dot != std::wstring::npos) out[dot] = separator;
    return out;
}

inline std::wstring withUnit(const std::wstring& value, const std::wstring& unit) {
    return value + L" " + unit;
}

/// The number of characters per minute, or "\u2014" when there was too little activity to tell.
inline std::wstring speed(uint64_t chars, uint32_t seconds, const Strings& s) {
    if (seconds < 30) return L"\u2014";
    return withUnit(grouped(chars * 60ull / seconds), s.charsPerMinute);
}

inline std::wstring duration(uint32_t seconds, const Strings& s) {
    wchar_t buf[96];
    if (seconds >= 3600)
        swprintf(buf, 96, L"%u\u00A0%ls %u\u00A0%ls", seconds / 3600, s.hour.c_str(), (seconds % 3600) / 60, s.minute.c_str());
    else if (seconds >= 60)
        swprintf(buf, 96, L"%u\u00A0%ls", seconds / 60, s.minute.c_str());
    else
        swprintf(buf, 96, L"%u\u00A0%ls", seconds, s.second.c_str());
    return buf;
}

inline std::wstring distance(uint64_t px, const Strings& s, bool ru) {
    const double metres = static_cast<double>(px) * kMetresPerPixel;
    const wchar_t separator = ru ? L',' : L'.';
    if (!px) return L"0 " + s.metre;
    if (metres >= 1000.0) return L"\u2248 " + withUnit(fixed(metres / 1000.0, metres >= 10000.0 ? 0 : 1, separator), s.km);
    if (metres >= 1.0) return L"\u2248 " + withUnit(fixed(metres, 0, separator), s.metre);
    return L"< 1 " + s.metre;
}

inline void text(HDC dc, const std::wstring& s, RECT rc, UINT flags, COLORREF color, HFONT font) {
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    const HGDIOBJ old = SelectObject(dc, font);
    DrawTextW(dc, s.c_str(), -1, &rc, flags | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
}

inline SIZE measure(HDC dc, const std::wstring& s, HFONT font) {
    const HGDIOBJ old = SelectObject(dc, font);
    SIZE size = {};
    GetTextExtentPoint32W(dc, s.c_str(), static_cast<int>(s.size()), &size);
    SelectObject(dc, old);
    return size;
}

inline void fill(HDC dc, RECT rc, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rc, brush);
    DeleteObject(brush);
}

inline void roundRect(HDC dc, RECT rc, int radius, COLORREF fillColor, COLORREF strokeColor) {
    HPEN pen = CreatePen(PS_SOLID, 1, strokeColor);
    HBRUSH brush = CreateSolidBrush(fillColor);
    const HGDIOBJ oldPen = SelectObject(dc, pen);
    const HGDIOBJ oldBrush = SelectObject(dc, brush);
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

} // namespace detail

struct View {
    HWND hwnd = nullptr;
    kuro_stats::Tracker* tracker = nullptr;
    int period = static_cast<int>(kuro_stats::Period::Today);
    bool dark = false;
    bool russian = false;
    float scale = 1.0f;
    Strings strings;
    HFONT titleFont = nullptr, font = nullptr, boldFont = nullptr, smallFont = nullptr;
    std::vector<RECT> chips;   // client coordinates, device pixels; valid after the first paint
    RECT resetLink = {};
    int hoverChip = -1;
    bool hoverReset = false;
    std::function<void()> onReset; // called after the counters were cleared, so the app saves the file
};

namespace detail {

inline int px(const View& v, float design) { return static_cast<int>(design * v.scale + 0.5f); }
inline RECT rect(int left, int top, int right, int bottom) { return RECT{left, top, right, bottom}; }

inline int chipAt(const View& v, int x, int y) {
    for (size_t i = 0; i < v.chips.size(); ++i)
        if (PtInRect(&v.chips[i], POINT{x, y})) return static_cast<int>(i);
    return -1;
}

inline void paint(View& v) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(v.hwnd, &ps);
    RECT client = {};
    GetClientRect(v.hwnd, &client);
    const int width = client.right, height = client.bottom;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, width, height);
    const HGDIOBJ oldBitmap = SelectObject(mem, bitmap);
    const Palette pal = palette(v.dark);
    const Strings& s = v.strings;
    kuro_stats::Tracker& tracker = *v.tracker;
    const double now = nowEpoch();
    fill(mem, client, pal.bg);

    const int left = px(v, kMargin);
    const int right = width - px(v, kMargin);

    // Header: title on the left, the speed of the last minute on the right.
    const int titleTop = px(v, 18), titleHeight = px(v, 26);
    text(mem, s.title, rect(left, titleTop, left + px(v, 380), titleTop + titleHeight), DT_LEFT | DT_VCENTER, pal.ink, v.titleFont);
    const std::wstring speedValue = withUnit(grouped(tracker.range(kuro_stats::Period::Minute, now).chars), s.charsPerMinute);
    const SIZE speedSize = measure(mem, speedValue, v.boldFont);
    text(mem, speedValue, rect(left, titleTop, right, titleTop + titleHeight), DT_RIGHT | DT_VCENTER, pal.ink, v.boldFont);
    text(mem, s.speedNow, rect(left, titleTop, right - speedSize.cx - px(v, 8), titleTop + titleHeight), DT_RIGHT | DT_VCENTER,
         pal.secondary, v.smallFont);

    // Period chips.
    const int chipTop = px(v, 54), chipHeight = px(v, 28), chipPad = px(v, 12), chipGap = px(v, 6);
    int x = left;
    v.chips.clear();
    for (int i = 0; i < kPeriodCount; ++i) {
        const HFONT font = i == v.period ? v.boldFont : v.font;
        const int textWidth = measure(mem, s.period[i], font).cx;
        const RECT chip = rect(x, chipTop, x + textWidth + 2 * chipPad, chipTop + chipHeight);
        const bool selected = i == v.period;
        const bool hover = i == v.hoverChip;
        const int radius = chipHeight;
        roundRect(mem, chip, radius, selected ? pal.accent : hover ? RGB(v.dark ? 58 : 234, v.dark ? 58 : 234, v.dark ? 63 : 239) : pal.chip,
                  selected ? pal.accent : hover ? pal.secondary : pal.border);
        text(mem, s.period[i], chip, DT_CENTER | DT_VCENTER, selected ? pal.onAccent : pal.ink, font);
        v.chips.push_back(chip);
        x = chip.right + chipGap;
    }
    fill(mem, rect(left, chipTop + chipHeight + px(v, 14), right, chipTop + chipHeight + px(v, 15)), pal.border);

    // Counters of the selected period.
    const kuro_stats::Counters c = tracker.range(static_cast<kuro_stats::Period>(v.period), now);
    const bool ru = v.russian;
    std::wstring value[RowCount];
    value[RowKeys] = grouped(c.keys);
    value[RowChars] = grouped(c.chars);
    value[RowClicks] = grouped(c.clicks());
    value[RowWheel] = grouped(c.wheel);
    value[RowTravel] = distance(c.travelPx, s, ru);
    value[RowActive] = duration(c.activeSeconds, s);
    value[RowAverage] = speed(c.chars, c.activeSeconds, s);
    value[RowPeak] = c.peakCpm ? withUnit(grouped(c.peakCpm), s.charsPerMinute) : L"\u2014";
    const std::wstring clickParts = s.clickL + L" " + grouped(c.clicksL) + L" \u00B7 " + s.clickR + L" " + grouped(c.clicksR) +
                                    L" \u00B7 " + s.clickM + L" " + grouped(c.clicksM);

    int y = chipTop + chipHeight + px(v, 28);
    const int rowHeight = px(v, 36);
    for (int i = 0; i < RowCount; ++i) {
        const int extra = i == RowClicks ? px(v, 17) : 0;
        text(mem, s.row[i], rect(left, y, left + px(v, 330), y + rowHeight), DT_LEFT | DT_VCENTER, pal.secondary, v.font);
        text(mem, value[i], rect(left, y, right, y + rowHeight), DT_RIGHT | DT_VCENTER, pal.ink, v.boldFont);
        if (extra) text(mem, clickParts, rect(left, y + rowHeight - px(v, 4), right, y + rowHeight + extra), DT_RIGHT | DT_VCENTER, pal.secondary, v.smallFont);
        y += rowHeight + extra;
    }

    // Chart: characters of the last two weeks, one bar a day.
    const std::vector<uint64_t> days = tracker.charsOfLastDays(kChartDays, now);
    uint64_t top = 0;
    for (uint64_t d : days) top = std::max(top, d);
    text(mem, s.chartTitle, rect(left, y + px(v, 12), right, y + px(v, 28)), DT_LEFT | DT_VCENTER, pal.secondary, v.smallFont);
    const int barsTop = y + px(v, 34), barsBottom = y + px(v, 98);
    if (top) {
        const int slot = (right - left) / kChartDays;
        const int barWidth = std::max(px(v, 8), static_cast<int>(slot * 0.62f));
        for (int i = 0; i < kChartDays; ++i) {
            const int barHeight = days[static_cast<size_t>(i)]
                ? std::max(px(v, 2), static_cast<int>(static_cast<double>(barsBottom - barsTop) * days[static_cast<size_t>(i)] / top))
                : 0;
            const int barLeft = left + slot * i + (slot - barWidth) / 2;
            const bool today = i == kChartDays - 1;
            if (barHeight) fill(mem, rect(barLeft, barsBottom - barHeight, barLeft + barWidth, barsBottom), today ? pal.accent : pal.bar);
            int yy = 0, mm = 0, dd = 0;
            kuro_stats::civilFromDays(kuro_stats::localDay(now) - (kChartDays - 1 - i), yy, mm, dd);
            wchar_t label[16];
            swprintf(label, 16, L"%02d.%02d", dd, mm);
            text(mem, label, rect(left + slot * i, barsBottom + px(v, 4), left + slot * (i + 1), barsBottom + px(v, 20)),
                 DT_CENTER | DT_VCENTER, today ? pal.ink : pal.secondary, v.smallFont);
        }
        fill(mem, rect(left, barsBottom, right, barsBottom + 1), pal.border);
    } else {
        text(mem, s.chartEmpty, rect(left, barsTop, right, barsBottom + px(v, 16)), DT_CENTER | DT_VCENTER, pal.secondary, v.font);
    }

    // Footer: what is stored, and the way to start over.
    const int footerTop = height - px(v, 38), footerHeight = px(v, 22);
    const SIZE resetSize = measure(mem, s.reset, v.font);
    v.resetLink = rect(right - resetSize.cx - px(v, 6), footerTop, right, footerTop + footerHeight);
    text(mem, s.note, rect(left, footerTop, v.resetLink.left - px(v, 16), footerTop + footerHeight), DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS,
         pal.secondary, v.smallFont);
    text(mem, s.reset, v.resetLink, DT_RIGHT | DT_VCENTER, pal.ink, v.font);
    if (v.hoverReset)
        fill(mem, rect(v.resetLink.left + px(v, 6), footerTop + footerHeight - px(v, 3), right - px(v, 6), footerTop + footerHeight - px(v, 2)),
             pal.ink);

    BitBlt(dc, 0, 0, width, height, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(mem);
    EndPaint(v.hwnd, &ps);
}

inline void confirmReset(View& v) {
    if (MessageBoxW(v.hwnd, v.strings.resetConfirm.c_str(), v.strings.reset.c_str(),
                    MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    v.tracker->clear();
    v.tracker->setClean();
    if (v.onReset) v.onReset();
    InvalidateRect(v.hwnd, nullptr, FALSE);
}

inline LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    View* v = reinterpret_cast<View*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            const CREATESTRUCTW* cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
            v = static_cast<View*>(cs->lpCreateParams);
            v->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(v));
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        case WM_TIMER:
            if (v) InvalidateRect(hwnd, nullptr, FALSE); // live numbers
            return 0;
        case WM_ERASEBKGND:
            return 1; // the whole window is painted at once, into a memory bitmap
        case WM_PAINT:
            if (v && v->tracker) paint(*v);
            return 0;
        case WM_MOUSEMOVE: {
            if (!v) break;
            const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            const int chip = chipAt(*v, x, y);
            const bool overReset = PtInRect(&v->resetLink, POINT{x, y}) != 0;
            if (chip != v->hoverChip || overReset != v->hoverReset) {
                v->hoverChip = chip;
                v->hoverReset = overReset;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            TRACKMOUSEEVENT tracking = {sizeof(tracking), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tracking);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (v) {
                v->hoverChip = -1;
                v->hoverReset = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_SETCURSOR:
            if (v && LOWORD(lp) == HTCLIENT && (v->hoverChip >= 0 || v->hoverReset)) {
                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); // IDC_HAND
                return TRUE;
            }
            break;
        case WM_LBUTTONUP:
            if (v) {
                const int chip = chipAt(*v, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
                if (chip >= 0 && chip != v->period) {
                    v->period = chip;
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (PtInRect(&v->resetLink, POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)})) {
                    confirmReset(*v);
                }
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, kTimer);
            if (v) {
                for (HFONT* font : {&v->titleFont, &v->font, &v->boldFont, &v->smallFont}) {
                    if (*font) DeleteObject(*font);
                    *font = nullptr;
                }
                v->hwnd = nullptr;
                v->chips.clear();
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

inline void registerClass(HINSTANCE inst) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = windowProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)); // the application icon (resource.rc)
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc); // ERROR_CLASS_ALREADY_EXISTS is fine
}

inline HFONT makeFont(const View& v, int points, int weight) {
    return CreateFontW(-px(v, static_cast<float>(points)), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

} // namespace detail

/// Shows the window, or brings it to the front if it is already open.
inline bool open(View& v, HINSTANCE inst, kuro_stats::Tracker& tracker, int lang, bool dark) {
    if (IsWindow(v.hwnd)) {
        ShowWindow(v.hwnd, SW_RESTORE);
        SetForegroundWindow(v.hwnd);
        return true;
    }
    v.tracker = &tracker;
    v.dark = dark;
    v.russian = lang == 2;
    v.strings = strings(lang);
    v.hoverChip = -1;
    v.hoverReset = false;
    HDC screen = GetDC(nullptr);
    v.scale = GetDeviceCaps(screen, LOGPIXELSX) / 96.0f;
    ReleaseDC(nullptr, screen);
    v.titleFont = detail::makeFont(v, 17, FW_SEMIBOLD);
    v.font = detail::makeFont(v, 13, FW_NORMAL);
    v.boldFont = detail::makeFont(v, 13, FW_SEMIBOLD);
    v.smallFont = detail::makeFont(v, 11, FW_NORMAL);

    detail::registerClass(inst);
    const DWORD style = (WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX & ~WS_THICKFRAME) | WS_CLIPCHILDREN;
    RECT frame = {0, 0, detail::px(v, detail::kW), detail::px(v, detail::kH)};
    AdjustWindowRectEx(&frame, style, FALSE, 0);
    const int windowWidth = frame.right - frame.left, windowHeight = frame.bottom - frame.top;
    POINT cursor = {};
    GetCursorPos(&cursor);
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    RECT work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor)) work = monitor.rcWork;

    HWND hwnd = CreateWindowExW(0, detail::kClass, v.strings.title.c_str(), style,
                                work.left + (work.right - work.left - windowWidth) / 2,
                                work.top + (work.bottom - work.top - windowHeight) / 2, windowWidth, windowHeight,
                                nullptr, nullptr, inst, &v);
    if (!hwnd) return false;
    SetTimer(hwnd, detail::kTimer, 1000, nullptr);
    // Dark title bar on Windows 10 1809 and newer; older systems simply keep the light one.
    if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll")) {
        using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
        const BOOL useDark = dark;
        void* proc = reinterpret_cast<void*>(GetProcAddress(dwm, "DwmSetWindowAttribute"));
        if (const auto set = reinterpret_cast<SetAttr>(proc)) set(hwnd, 20, &useDark, sizeof(useDark));
        FreeLibrary(dwm);
    }
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    return true;
}

inline void close(View& v) {
    if (IsWindow(v.hwnd)) DestroyWindow(v.hwnd);
}

} // namespace kuro_stats_window
