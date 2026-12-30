// Compact Korean pose panel for DAZ Studio (Win32 + GDI/GDI+, header-only).
// Build: MSVC /std:c++17 /utf-8 with UNICODE and NOMINMAX.
//
// The host owns the message loop. sendCommand runs on the panel's UI thread and
// must return promptly. PosePanelStatus / PosePanelSetPose accept any thread.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <dwmapi.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <vector>
namespace Gdiplus { using std::min; using std::max; } // gdiplus.h needs these under NOMINMAX
#include <gdiplus.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")

namespace PosePanelImpl {

constexpr int kSliders = 12;
constexpr UINT kMsgStatus = WM_APP + 1;
constexpr UINT kMsgPose = WM_APP + 2;
constexpr UINT_PTR kFlushTimer = 1;
constexpr UINT kSendIntervalMs = 33;    // about 30 updates per second while dragging
constexpr ULONGLONG kEchoHoldMs = 300;  // ignore late host echoes right after an edit
constexpr float kWidth = 340.0f;
constexpr float kPad = 16.0f;
constexpr float kTitleH = 40.0f;

constexpr COLORREF cBg = RGB(20, 26, 33);
constexpr COLORREF cTitle = RGB(25, 32, 41);
constexpr COLORREF cButton = RGB(33, 43, 54);
constexpr COLORREF cHover = RGB(44, 57, 71);
constexpr COLORREF cPressed = RGB(27, 36, 45);
constexpr COLORREF cLine = RGB(50, 63, 77);
constexpr COLORREF cTrack = RGB(61, 76, 92);
constexpr COLORREF cZero = RGB(128, 145, 162);
constexpr COLORREF cText = RGB(230, 237, 243);
constexpr COLORREF cMuted = RGB(154, 168, 182);
constexpr COLORREF cDisabled = RGB(88, 102, 117);
constexpr COLORREF cAccent = RGB(104, 205, 194);
constexpr COLORREF cClose = RGB(176, 58, 66);

struct SliderDef { const wchar_t* label; int lo, hi; };
inline constexpr SliderDef kDefs[kSliders] = {
    {L"좌우 회전", -65, 65},    {L"위아래", -35, 35},
    {L"비틀기", -40, 40},       {L"기울이기", -30, 40},
    {L"왼팔 들기", 0, 150},     {L"오른팔 들기", 0, 150},
    {L"왼 팔꿈치", 0, 135},     {L"오른 팔꿈치", 0, 135},
    {L"왼 허벅지", -20, 95},    {L"오른 허벅지", -20, 95},
    {L"왼 무릎", 0, 125},       {L"오른 무릎", 0, 125},
};

struct GroupDef { const wchar_t* label; int first, count; };
inline constexpr GroupDef kGroups[4] = {
    {L"머리", 0, 2}, {L"몸통", 2, 2}, {L"팔 · 캐릭터 기준", 4, 4}, {L"다리 · 캐릭터 기준", 8, 4},
};

struct ButtonDef { const wchar_t* label; const char* command; };
inline constexpr ButtonDef kPresets[4] = {
    {L"중립", "preset rest"}, {L"편안", "preset relax"},
    {L"인사", "preset hello"}, {L"시선", "preset look"},
};
inline constexpr ButtonDef kActions[6] = {
    {L"되돌리기", "undo"}, {L"저장", "save"}, {L"불러오기", "load"},
    {L"전신 보기", "frame"}, {L"얼굴 보기", "face"}, {L"DAZ 패널", "toggleui"},
};

enum class Kind { Close, Button, GroupReset, Slider };

struct Control {
    Kind kind;
    RECT rc;                 // full hit area
    int index;               // slider or group index
    const wchar_t* label;
    const char* command;
};

struct Fonts { HFONT title = nullptr, body = nullptr, strong = nullptr, small_ = nullptr, number = nullptr; };

struct State {
    HWND hwnd = nullptr;
    void (*send)(const char*) = nullptr;
    ULONG_PTR gdiplus = 0;
    float scale = 1.0f;
    float density = 1.0f;    // 0 = tightest rows, 1 = comfortable
    Fonts fonts;
    std::vector<Control> controls;
    RECT groupRc[4]{};
    int dividerY = 0;
    RECT statusRc{};
    int value[kSliders]{};
    ULONGLONG touched[kSliders]{};
    unsigned pending = 0;
    bool timerOn = false;
    ULONGLONG lastSend = 0;
    int hot = -1, pressed = -1, focus = -1;
    bool focusVisible = false, tracking = false;
    int dragOffset = 0, dragStart = 0;
    bool dragging = false;
    int wheel = 0;
    std::wstring status = L"준비";
};
inline State g;

inline int S(float v) { return static_cast<int>(v * g.scale + 0.5f); }
inline Gdiplus::Color Gp(COLORREF c) { return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c)); }
inline void Redraw() { if (g.hwnd) InvalidateRect(g.hwnd, nullptr, FALSE); }

// ---------------------------------------------------------------- layout

inline float Mix(float tight, float roomy) { return tight + (roomy - tight) * g.density; }

// Rebuilds control rectangles and returns the client height in logical units.
inline float Layout() {
    const float row = Mix(21, 28), btn = Mix(26, 31), head = Mix(20, 25), gap = Mix(4, 10);
    const float right = kWidth - kPad;
    auto rect = [](float l, float t, float r, float b) { return RECT{S(l), S(t), S(r), S(b)}; };
    g.controls.clear();

    float y = kTitleH + 8;
    auto buttonRow = [&](const ButtonDef* defs, int n) {
        const float space = 6, w = (right - kPad - space * (n - 1)) / n;
        for (int i = 0; i < n; ++i) {
            const float x = kPad + i * (w + space);
            g.controls.push_back({Kind::Button, rect(x, y, x + w, y + btn), i, defs[i].label, defs[i].command});
        }
        y += btn;
    };

    buttonRow(kPresets, 4);
    for (int i = 0; i < 4; ++i) {
        const GroupDef& group = kGroups[i];
        y += gap;
        g.groupRc[i] = rect(kPad, y, right - 60, y + head);
        g.controls.push_back({Kind::GroupReset, rect(right - 52, y, right + 6, y + head), i, L"초기화", nullptr});
        y += head;
        for (int s = group.first; s < group.first + group.count; ++s) {
            g.controls.push_back({Kind::Slider, rect(kPad - 6, y, right + 6, y + row), s, kDefs[s].label, nullptr});
            y += row;
        }
    }
    y += gap;
    g.dividerY = S(y);
    y += gap;
    buttonRow(kActions, 3);
    y += 6;
    buttonRow(kActions + 3, 3);
    y += gap / 2;
    g.statusRc = rect(kPad, y, right, y + 28);
    y += 30;
    // Last in tab order so that Tab starts on the pose controls.
    g.controls.push_back({Kind::Close, rect(kWidth - 44, 0, kWidth, kTitleH), 0, L"닫기", nullptr});
    return y;
}

inline void FreeFonts() {
    for (HFONT f : {g.fonts.title, g.fonts.body, g.fonts.strong, g.fonts.small_, g.fonts.number})
        if (f) DeleteObject(f);
    g.fonts = {};
}

inline HFONT MakeFont(float px, int weight, const wchar_t* face) {
    return CreateFontW(-std::max(8, S(px)), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, face);
}

inline RECT WorkArea(HMONITOR monitor) {
    MONITORINFO info{sizeof(info)};
    if (monitor && GetMonitorInfoW(monitor, &info)) return info.rcWork;
    RECT rc{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    return rc;
}

// Tightens rows first, then scales the whole panel only if that is not enough.
inline SIZE Fit(UINT dpi, const RECT& work) {
    g.scale = std::max(96u, dpi) / 96.0f;
    const float available = (work.bottom - work.top) / g.scale - 16.0f;
    g.density = 0.0f;
    const float tight = Layout();
    g.density = 1.0f;
    const float roomy = Layout();
    g.density = std::clamp((available - tight) / (roomy - tight), 0.0f, 1.0f);
    if (available < tight) g.scale *= std::max(0.6f, available / tight);
    const float height = Layout();

    FreeFonts();
    g.fonts.title = MakeFont(14, FW_BOLD, L"Malgun Gothic");
    g.fonts.body = MakeFont(13, FW_NORMAL, L"Malgun Gothic");
    g.fonts.strong = MakeFont(13, FW_BOLD, L"Malgun Gothic");
    g.fonts.small_ = MakeFont(12, FW_NORMAL, L"Malgun Gothic");
    g.fonts.number = MakeFont(13, FW_SEMIBOLD, L"Segoe UI");
    return {S(kWidth), S(height)};
}

inline POINT ClampTo(const RECT& work, int x, int y, SIZE size) {
    x = std::max<int>(work.left, std::min<int>(x, work.right - size.cx));
    y = std::max<int>(work.top, std::min<int>(y, work.bottom - size.cy));
    return {x, y};
}

// ---------------------------------------------------------------- commands

inline void Flush() {
    if (g.timerOn) { KillTimer(g.hwnd, kFlushTimer); g.timerOn = false; }
    const unsigned mask = g.pending;
    g.pending = 0;
    if (!mask) return;
    for (int i = 0; i < kSliders; ++i) {
        if (!(mask & (1u << i)) || !g.send) continue;
        char text[32];
        std::snprintf(text, sizeof(text), "set %d %d", i, g.value[i]);
        g.send(text);
    }
    g.lastSend = GetTickCount64();
}

inline void SetValue(int i, int v) {
    v = std::clamp(v, kDefs[i].lo, kDefs[i].hi);
    if (v == g.value[i]) return;
    g.value[i] = v;
    g.touched[i] = GetTickCount64();
    g.pending |= 1u << i;
    Redraw();
    if (g.touched[i] - g.lastSend >= kSendIntervalMs) Flush();
    else if (!g.timerOn) g.timerOn = SetTimer(g.hwnd, kFlushTimer, kSendIntervalMs, nullptr) != 0;
}

inline bool GroupChanged(int group) {
    const GroupDef& d = kGroups[group];
    for (int i = d.first; i < d.first + d.count; ++i) if (g.value[i] != 0) return true;
    return false;
}

inline bool Enabled(const Control& c) { return c.kind != Kind::GroupReset || GroupChanged(c.index); }

inline void Activate(int id) {
    if (id < 0) return;
    const Control c = g.controls[id];
    if (!Enabled(c)) return;
    switch (c.kind) {
    case Kind::Close:
        Flush();
        DestroyWindow(g.hwnd);
        break;
    case Kind::Button:
        Flush(); // keep slider edits ahead of the command
        for (ULONGLONG& t : g.touched) t = 0; // accept the pose this command produces
        if (g.send) g.send(c.command);
        break;
    case Kind::GroupReset: {
        const GroupDef& d = kGroups[c.index];
        for (int i = d.first; i < d.first + d.count; ++i) SetValue(i, 0);
        Flush();
        break;
    }
    case Kind::Slider:
        break;
    }
}

// ---------------------------------------------------------------- sliders

struct Track { int x0, x1, cy, radius; };

inline Track TrackOf(const Control& c) {
    const int radius = std::max(4, S(7));
    return {S(kPad + 92) + radius, S(kWidth - kPad - 46) - radius, (c.rc.top + c.rc.bottom) / 2, radius};
}
inline int ValueToX(const Track& t, int slider, int v) {
    const SliderDef& d = kDefs[slider];
    return t.x0 + MulDiv(v - d.lo, t.x1 - t.x0, d.hi - d.lo);
}
inline int XToValue(const Track& t, int slider, int x) {
    const SliderDef& d = kDefs[slider];
    return d.lo + MulDiv(std::clamp(x, t.x0, t.x1) - t.x0, d.hi - d.lo, std::max(1, t.x1 - t.x0));
}

inline void EndPress() {
    const bool dragged = g.dragging;
    g.dragging = false;
    g.pressed = -1;
    if (GetCapture() == g.hwnd) ReleaseCapture();
    if (dragged) Flush();
    Redraw();
}

// ---------------------------------------------------------------- painting

inline void RoundPath(Gdiplus::GraphicsPath& path, const RECT& rc, float radius) {
    const float x = static_cast<float>(rc.left), y = static_cast<float>(rc.top);
    const float w = static_cast<float>(rc.right - rc.left) - 1, h = static_cast<float>(rc.bottom - rc.top) - 1;
    const float d = std::max(1.0f, std::min(radius * 2, std::min(w, h)));
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

inline void FillRound(Gdiplus::Graphics& gr, const RECT& rc, float radius, COLORREF fill) {
    Gdiplus::GraphicsPath path;
    RoundPath(path, rc, radius);
    Gdiplus::SolidBrush brush(Gp(fill));
    gr.FillPath(&brush, &path);
}

inline void StrokeRound(Gdiplus::Graphics& gr, const RECT& rc, float radius, COLORREF color, float width) {
    Gdiplus::GraphicsPath path;
    RoundPath(path, rc, radius);
    Gdiplus::Pen pen(Gp(color), width);
    gr.DrawPath(&pen, &path);
}

inline void Text(HDC dc, HFONT font, COLORREF color, RECT rc, const wchar_t* text, UINT align) {
    SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &rc, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

inline void DrawShapes(HDC dc, const RECT& client) {
    using namespace Gdiplus;
    Graphics gr(dc);
    gr.SetSmoothingMode(SmoothingModeAntiAlias);
    gr.SetPixelOffsetMode(PixelOffsetModeHalf);
    const float r = 6 * g.scale;

    for (int id = 0; id < static_cast<int>(g.controls.size()); ++id) {
        const Control& c = g.controls[id];
        const bool hot = g.hot == id && (g.pressed < 0 || g.pressed == id);
        const bool down = g.pressed == id && g.hot == id;

        if (c.kind == Kind::Close) {
            if (hot) {
                SolidBrush fill(Gp(cClose));
                gr.FillRectangle(&fill, static_cast<INT>(c.rc.left), static_cast<INT>(c.rc.top),
                                 static_cast<INT>(c.rc.right - c.rc.left), static_cast<INT>(c.rc.bottom - c.rc.top));
            }
            const float cx = (c.rc.left + c.rc.right) / 2.0f, cy = (c.rc.top + c.rc.bottom) / 2.0f, a = 4.5f * g.scale;
            Pen pen(Gp(hot ? cText : cMuted), 1.4f * g.scale);
            gr.DrawLine(&pen, cx - a, cy - a, cx + a, cy + a);
            gr.DrawLine(&pen, cx - a, cy + a, cx + a, cy - a);
        } else if (c.kind == Kind::Button) {
            FillRound(gr, c.rc, r, down ? cPressed : hot ? cHover : cButton);
            StrokeRound(gr, c.rc, r, cLine, std::max(1.0f, g.scale));
        } else if (c.kind == Kind::GroupReset) {
            if (hot && Enabled(c)) FillRound(gr, c.rc, r, down ? cPressed : cButton);
        } else {
            const bool active = hot || (g.dragging && g.pressed == id);
            if (active) FillRound(gr, c.rc, r, cTitle);
            const Track t = TrackOf(c);
            const int zero = ValueToX(t, c.index, 0), x = ValueToX(t, c.index, g.value[c.index]);
            const float half = 2 * g.scale, cy = static_cast<float>(t.cy);
            SolidBrush track(Gp(cTrack)), accent(Gp(cAccent)), tick(Gp(cZero)), knob(Gp(cText));
            gr.FillRectangle(&track, static_cast<float>(t.x0), cy - half, static_cast<float>(t.x1 - t.x0), half * 2);
            if (kDefs[c.index].lo < 0)
                gr.FillRectangle(&tick, zero - g.scale, cy - 5 * g.scale, 2 * g.scale, 10 * g.scale);
            if (x != zero)
                gr.FillRectangle(&accent, static_cast<float>(std::min(x, zero)), cy - half,
                                 static_cast<float>(std::abs(x - zero)), half * 2);
            const float outer = static_cast<float>(t.radius) - (active ? 0.0f : g.scale);
            const float inner = outer - 2 * g.scale;
            gr.FillEllipse(&accent, x - outer, cy - outer, outer * 2, outer * 2);
            if (!(g.dragging && g.pressed == id))
                gr.FillEllipse(&knob, x - inner, cy - inner, inner * 2, inner * 2);
        }

        if (g.focusVisible && g.focus == id && GetFocus() == g.hwnd) {
            RECT ring = c.rc;
            InflateRect(&ring, -1, -1);
            StrokeRound(gr, ring, r, cAccent, 2 * g.scale);
        }
    }

    Pen line(Gp(cLine), 1.0f);
    gr.DrawLine(&line, S(kPad), g.dividerY, S(kWidth - kPad), g.dividerY);
    gr.DrawRectangle(&line, 0, 0, static_cast<INT>(client.right - 1), static_cast<INT>(client.bottom - 1));
}

inline void DrawLabels(HDC dc) {
    SetBkMode(dc, TRANSPARENT);
    RECT title{S(kPad), 0, S(kWidth - 48), S(kTitleH)};
    Text(dc, g.fonts.title, cText, title, L"타샤 포즈", DT_LEFT);
    for (int i = 0; i < 4; ++i) Text(dc, g.fonts.strong, cAccent, g.groupRc[i], kGroups[i].label, DT_LEFT);

    for (const Control& c : g.controls) {
        if (c.kind == Kind::Button) {
            Text(dc, g.fonts.body, cText, c.rc, c.label, DT_CENTER);
        } else if (c.kind == Kind::GroupReset) {
            Text(dc, g.fonts.small_, Enabled(c) ? cMuted : cDisabled, c.rc, c.label, DT_CENTER);
        } else if (c.kind == Kind::Slider) {
            RECT label = c.rc, number = c.rc;
            label.left = S(kPad);
            label.right = S(kPad + 90);
            number.left = S(kWidth - kPad - 46);
            number.right = S(kWidth - kPad);
            wchar_t text[16];
            std::swprintf(text, 16, L"%d\u00B0", g.value[c.index]);
            Text(dc, g.fonts.body, cText, label, c.label, DT_LEFT);
            Text(dc, g.fonts.number, g.value[c.index] ? cText : cMuted, number, text, DT_RIGHT);
        }
    }
    Text(dc, g.fonts.small_, cMuted, g.statusRc, g.status.c_str(), DT_LEFT);
}

inline void Paint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC target = BeginPaint(hwnd, &ps);
    RECT client;
    GetClientRect(hwnd, &client);
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, std::max(1L, client.right), std::max(1L, client.bottom));
    if (dc && bitmap) {
        HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
        HGDIOBJ oldFont = GetCurrentObject(dc, OBJ_FONT);
        SetDCBrushColor(dc, cBg);
        FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        RECT title{0, 0, client.right, S(kTitleH)};
        SetDCBrushColor(dc, cTitle);
        FillRect(dc, &title, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        DrawShapes(dc, client);
        DrawLabels(dc);
        BitBlt(target, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, oldFont);
        SelectObject(dc, oldBitmap);
    }
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

// ---------------------------------------------------------------- input

inline int HitTest(POINT p) {
    for (int i = 0; i < static_cast<int>(g.controls.size()); ++i)
        if (PtInRect(&g.controls[i].rc, p)) return i;
    return -1;
}

inline void SetHot(int id) { if (g.hot != id) { g.hot = id; g.wheel = 0; Redraw(); } }

inline void MouseDown(HWND hwnd, POINT p, bool doubleClick) {
    SetFocus(hwnd);
    const int id = HitTest(p);
    g.focusVisible = false;
    if (id < 0) { Redraw(); return; }
    const Control& c = g.controls[id];
    g.focus = id;
    if (c.kind == Kind::Slider) {
        if (doubleClick) { SetValue(c.index, 0); Flush(); return; }
        const Track t = TrackOf(c);
        if (p.x < t.x0 - t.radius || p.x > t.x1 + t.radius) { Redraw(); return; }
        const int x = ValueToX(t, c.index, g.value[c.index]);
        const bool onKnob = std::abs(p.x - x) <= t.radius + S(2);
        g.dragStart = g.value[c.index];
        g.dragOffset = onKnob ? p.x - x : 0;
        g.dragging = true;
        g.pressed = id;
        SetCapture(hwnd);
        if (!onKnob) SetValue(c.index, XToValue(t, c.index, p.x));
    } else {
        g.pressed = id;
        SetCapture(hwnd);
    }
    Redraw();
}

inline void MouseMove(HWND hwnd, POINT p) {
    if (!g.tracking) {
        TRACKMOUSEEVENT e{sizeof(e), TME_LEAVE, hwnd, 0};
        g.tracking = TrackMouseEvent(&e) != FALSE;
    }
    if (g.dragging) {
        const Control& c = g.controls[g.pressed];
        SetValue(c.index, XToValue(TrackOf(c), c.index, p.x - g.dragOffset));
        return;
    }
    SetHot(HitTest(p));
}

inline void MoveFocus(bool back) {
    const int n = static_cast<int>(g.controls.size());
    int id = g.focus < 0 ? (back ? 0 : -1) : g.focus;
    for (int i = 0; i < n; ++i) {
        id = (id + (back ? n - 1 : 1)) % n;
        if (Enabled(g.controls[id])) break;
    }
    g.focus = id;
    g.focusVisible = true;
    Redraw();
}

inline bool KeyDown(WPARAM key, bool repeat) {
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    if (g.dragging) {
        if (key == VK_ESCAPE) { SetValue(g.controls[g.pressed].index, g.dragStart); EndPress(); }
        return true;
    }
    if (key == VK_TAB) { MoveFocus(shift); return true; }
    if (key == 'Z' && GetKeyState(VK_CONTROL) < 0) {
        for (int i = 0; i < static_cast<int>(g.controls.size()); ++i)
            if (g.controls[i].command == kActions[0].command) { Activate(i); break; }
        return true;
    }
    if (g.focus < 0) return false;
    const Control c = g.controls[g.focus];
    if (c.kind != Kind::Slider) {
        if (key != VK_SPACE && key != VK_RETURN) return false;
        g.focusVisible = true;
        if (!repeat) Activate(g.focus);
        Redraw();
        return true;
    }
    const int v = g.value[c.index], step = shift ? 5 : 1;
    int next;
    switch (key) {
    case VK_LEFT: case VK_DOWN: next = v - step; break;
    case VK_RIGHT: case VK_UP: next = v + step; break;
    case VK_NEXT: next = v - 10; break;
    case VK_PRIOR: next = v + 10; break;
    case VK_HOME: next = kDefs[c.index].lo; break;
    case VK_END: next = kDefs[c.index].hi; break;
    case VK_DELETE: case VK_BACK: case '0': case VK_NUMPAD0: next = 0; break;
    default: return false;
    }
    g.focusVisible = true;
    SetValue(c.index, next);
    Redraw();
    return true;
}

inline void ApplyPose(const int* values, int count) {
    const ULONGLONG now = GetTickCount64();
    for (int i = 0; i < std::min(count, kSliders); ++i) {
        const bool held = g.dragging && g.controls[g.pressed].index == i;
        if (held || (g.pending & (1u << i)) || now - g.touched[i] < kEchoHoldMs) continue;
        g.value[i] = std::clamp(values[i], kDefs[i].lo, kDefs[i].hi);
    }
    Redraw();
}

struct PosePacket { std::array<int, kSliders> values{}; int count = 0; };

inline LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT mouse{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    switch (msg) {
    case WM_NCCREATE:
        g.hwnd = hwnd;
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_NCHITTEST: {
        POINT p = mouse;
        ScreenToClient(hwnd, &p);
        return p.y >= 0 && p.y < S(kTitleH) && HitTest(p) < 0 ? HTCAPTION : HTCLIENT;
    }
    case WM_LBUTTONDOWN:
        MouseDown(hwnd, mouse, false);
        return 0;
    case WM_LBUTTONDBLCLK:
        MouseDown(hwnd, mouse, true);
        return 0;
    case WM_MOUSEMOVE:
        MouseMove(hwnd, mouse);
        return 0;
    case WM_LBUTTONUP: {
        const int id = g.pressed;
        const bool click = id >= 0 && !g.dragging && HitTest(mouse) == id;
        EndPress();
        if (click) Activate(id);
        return 0;
    }
    case WM_MOUSELEAVE:
        g.tracking = false;
        SetHot(-1);
        return 0;
    case WM_CAPTURECHANGED:
        if (g.pressed >= 0) EndPress();
        return 0;
    case WM_MOUSEWHEEL: {
        if (g.dragging || g.hot < 0 || g.controls[g.hot].kind != Kind::Slider) return 0;
        g.wheel += GET_WHEEL_DELTA_WPARAM(wp);
        const int notches = g.wheel / WHEEL_DELTA;
        g.wheel -= notches * WHEEL_DELTA;
        const int slider = g.controls[g.hot].index;
        if (notches) SetValue(slider, g.value[slider] + notches * ((GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) ? 5 : 1));
        return 0;
    }
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;
    case WM_KEYDOWN:
        if (KeyDown(wp, (lp & (1L << 30)) != 0)) return 0;
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        Redraw();
        return 0;
    case WM_TIMER:
        if (wp == kFlushTimer) { Flush(); return 0; }
        break;
    case WM_DPICHANGED: {
        const RECT* hint = reinterpret_cast<const RECT*>(lp);
        const SIZE size = Fit(HIWORD(wp), WorkArea(MonitorFromRect(hint, MONITOR_DEFAULTTONEAREST)));
        SetWindowPos(hwnd, nullptr, hint->left, hint->top, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
        Redraw();
        return 0;
    }
    case WM_DISPLAYCHANGE: {
        RECT rc;
        GetWindowRect(hwnd, &rc);
        const RECT work = WorkArea(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
        const SIZE size = Fit(GetDpiForWindow(hwnd), work);
        const POINT p = ClampTo(work, rc.left, rc.top, size);
        SetWindowPos(hwnd, nullptr, p.x, p.y, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
        Redraw();
        return 0;
    }
    case kMsgStatus: {
        std::wstring* text = reinterpret_cast<std::wstring*>(lp);
        g.status = std::move(*text);
        delete text;
        InvalidateRect(hwnd, &g.statusRc, FALSE);
        return 0;
    }
    case kMsgPose: {
        PosePacket* packet = reinterpret_cast<PosePacket*>(lp);
        ApplyPose(packet->values.data(), packet->count);
        delete packet;
        return 0;
    }
    case WM_CLOSE:
        Flush();
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY: // also reached when the owner window is destroyed
        KillTimer(hwnd, kFlushTimer);
#ifndef TASHA_HOSTED_IN_DAZ
        PostQuitMessage(0);
#endif
        return 0;
    case WM_NCDESTROY:
        FreeFonts();
        if (g.gdiplus) Gdiplus::GdiplusShutdown(g.gdiplus);
        g = State{};
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace PosePanelImpl

// Creates and shows the panel. Returns NULL on failure. Only a standalone panel posts WM_QUIT on close.
inline HWND CreatePosePanel(HWND owner, void (*sendCommand)(const char*)) {
    using namespace PosePanelImpl;
    if (g.hwnd) {
        g.send = sendCommand;
        ShowWindow(g.hwnd, SW_SHOW);
        return g.hwnd;
    }
    if (owner && !IsWindow(owner)) owner = nullptr;

    // The window keeps this DPI mode even if the host process is not DPI aware.
    const DPI_AWARENESS_CONTEXT oldDpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HWND hwnd = nullptr;
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok) {
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{sizeof(wc)};
        wc.style = CS_DBLCLKS | CS_DROPSHADOW;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
        wc.lpszClassName = L"TashaPosePanel";
        RegisterClassExW(&wc); // a repeat registration fails harmlessly

        const HMONITOR monitor = owner ? MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST)
                                       : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        const RECT work = WorkArea(monitor);
        // Created hidden on the target monitor so GetDpiForWindow reports its DPI.
        hwnd = CreateWindowExW(owner ? WS_EX_TOOLWINDOW : WS_EX_APPWINDOW, wc.lpszClassName, L"타샤 포즈",
                               WS_POPUP, work.left, work.top, 100, 100, owner, nullptr, instance, nullptr);
        if (hwnd) {
            g.send = sendCommand;
            g.gdiplus = token;
            const SIZE size = Fit(GetDpiForWindow(hwnd), work);
            const int margin = S(12);
            int x = work.right - size.cx - margin;
            int y = work.top + (work.bottom - work.top - size.cy) / 2;
            RECT rc;
            if (owner && !IsIconic(owner) && GetWindowRect(owner, &rc)) {
                const bool roomOutside = rc.right + margin + size.cx <= work.right;
                x = roomOutside ? rc.right + margin : rc.right - size.cx - margin;
                y = rc.top + (rc.bottom - rc.top - size.cy) / 2;
            }
            const POINT p = ClampTo(work, x, y, size);
            const DWORD rounded = 2; // DWMWCP_ROUND; ignored before Windows 11
            DwmSetWindowAttribute(hwnd, 33, &rounded, sizeof(rounded));
            SetWindowPos(hwnd, nullptr, p.x, p.y, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
            ShowWindow(hwnd, SW_SHOWNORMAL);
            UpdateWindow(hwnd);
        } else {
            Gdiplus::GdiplusShutdown(token);
        }
    }
    if (oldDpi) SetThreadDpiAwarenessContext(oldDpi);
    return hwnd;
}

// Shows one line at the bottom of the panel.
inline void PosePanelStatus(const wchar_t* text) {
    using namespace PosePanelImpl;
    const HWND hwnd = g.hwnd;
    if (!hwnd) return;
    std::wstring* copy = new std::wstring(text ? text : L"");
    if (!PostMessageW(hwnd, kMsgStatus, 0, reinterpret_cast<LPARAM>(copy))) delete copy;
}

// Updates sliders without sending commands. Sliders being edited keep their value.
inline void PosePanelSetPose(const int* values, int count) {
    using namespace PosePanelImpl;
    const HWND hwnd = g.hwnd;
    if (!hwnd || !values || count <= 0) return;
    PosePacket* packet = new PosePacket;
    packet->count = std::min(count, kSliders);
    std::copy_n(values, packet->count, packet->values.begin());
    if (!PostMessageW(hwnd, kMsgPose, 0, reinterpret_cast<LPARAM>(packet))) delete packet;
}
