#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include "sensors.h"
#include <windowsx.h>
#include <objidl.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>

// ---------------------------------------------------------------------------
// Layout. All sizes are in DIPs, so they scale with the display.
//
// The layout button sits at the same distance from the same corner in every layout, and that
// corner never moves when the layout changes. So the button stays under the mouse and the
// widget changes shape around it.
// ---------------------------------------------------------------------------

enum Mode { Expanded, Compact, Slim, ModeCount };

struct Size { float width, height; };
struct Rect { float left, top, right, bottom; };

static const Size kModeSize[ModeCount] = {{320.0f, 234.0f}, {320.0f, 104.0f}, {688.0f, 40.0f}};
static const wchar_t* const kModeName[ModeCount] = {L"expanded", L"compact", L"slim"};

static const float kPad = 16.0f;
static const float kSlimPad = 12.0f;
static const float kButton = 22.0f;
static const float kButtonMargin = 9.0f; // from the widget's edge to the outer button
static const float kButtonsWidth = kButtonMargin + 2 * kButton;
static const float kStripCentre = 20.0f; // from the widget's edge to the middle of the button row
static const float kStripHeight = 38.0f;
static const int kHotTemp = 80;
static const int kLowBattery = 20;

static const UINT WM_APP_SENSORS = WM_APP + 1;
static const wchar_t kClassName[] = L"ResourceMonitorWidget";
static const wchar_t kSettingsKey[] = L"Software\\ResourceMonitorWidget";

typedef DWORD Colour; // 0xRRGGBB
static const BYTE kOpacity = 242; // of the whole widget, 95%
static const Colour kSurface = 0x15171B;
static const Colour kText = 0xF4F6F9;
static const Colour kLabel = 0xD5DAE2;
static const Colour kMuted = 0x9AA1AD;
static const Colour kFaint = 0x6B7280;
static const Colour kLine = 0x2C3038;
static const Colour kAccent = 0x4C9BE8;
static const Colour kHot = 0xFF8A65;
static const Colour kOnHot = 0x1A0D0A;

// ---------------------------------------------------------------------------
// State. Everything here belongs to the UI thread.
// ---------------------------------------------------------------------------

enum Hover { HoverNone, HoverMode, HoverClose, HoverNetwork, HoverBattery, HoverElsewhere };

static HWND g_hwnd = NULL;
static float g_dpiScale = 1.0f;
static Mode g_mode = Expanded;
static Hover g_hover = HoverNone;
static bool g_exiting = false;
static Snapshot g_data;
static std::wstring g_drawnKey; // what is on screen now, to skip needless redraws

// Which corner stays put: normally the top right. Near the left or bottom edge of the screen,
// where the larger layouts would not fit, the button row moves to the other side.
static bool g_buttonsLeft = false;
static bool g_stripBottom = false;

// Plain CPU drawing: GDI+ for shapes, DirectWrite for text. Direct2D would load a full 3D
// graphics driver into the process, which is a lot of memory for one small redraw a second.
static IDWriteFactory* g_pDWriteFactory = NULL;
static IDWriteBitmapRenderTarget* g_canvas = NULL;
static IDWriteRenderingParams* g_textParams = NULL;
static Gdiplus::Graphics* g_shapes = NULL;

enum Font { Small, SmallBold, LabelBold, TempBold, CompactBold, Percent, Big, FontCount };
static IDWriteTextFormat* g_fonts[FontCount] = {};

template <class T> static void SafeRelease(T** p) {
    if (*p) {
        (*p)->Release();
        *p = NULL;
    }
}

// ---------------------------------------------------------------------------
// Drawing helpers
// ---------------------------------------------------------------------------

static Gdiplus::Color Ink(Colour c, BYTE alpha = 255) { return Gdiplus::Color(alpha, (BYTE)(c >> 16), (BYTE)(c >> 8), (BYTE)c); }

// Lets a DirectWrite text layout draw onto the canvas.
class TextRenderer : public IDWriteTextRenderer {
public:
    COLORREF color = 0;

    STDMETHODIMP DrawGlyphRun(void*, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE mode, const DWRITE_GLYPH_RUN* run, const DWRITE_GLYPH_RUN_DESCRIPTION*, IUnknown*) override {
        return g_canvas->DrawGlyphRun(x, y, mode, run, g_textParams, color, NULL);
    }
    STDMETHODIMP DrawInlineObject(void* context, FLOAT x, FLOAT y, IDWriteInlineObject* object, BOOL sideways, BOOL rtl, IUnknown* effect) override {
        return object->Draw(context, this, x, y, sideways, rtl, effect);
    }
    STDMETHODIMP DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override { return S_OK; }
    STDMETHODIMP DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override { return S_OK; }
    STDMETHODIMP IsPixelSnappingDisabled(void*, BOOL* disabled) override { *disabled = FALSE; return S_OK; }
    STDMETHODIMP GetCurrentTransform(void*, DWRITE_MATRIX* m) override { *m = {1, 0, 0, 1, 0, 0}; return S_OK; }
    STDMETHODIMP GetPixelsPerDip(void*, FLOAT* scale) override { *scale = 1.0f; return S_OK; }

    // Lives for the whole program, so it is not reference counted.
    STDMETHODIMP_(ULONG) AddRef() override { return 1; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) || riid == __uuidof(IDWriteTextRenderer)) {
            *out = this;
            return S_OK;
        }
        *out = NULL;
        return E_NOINTERFACE;
    }
};
static TextRenderer g_textRenderer;

enum Align { Left, Right };

// Draws one line, vertically centred on cy. Only the Small font shortens long text with "\u2026";
// numbers are never cut.
static void Text(const wchar_t* s, Font font, float x, float cy, float width, Colour color, Align align = Left) {
    const float k = g_dpiScale;
    IDWriteTextLayout* layout = NULL;
    if (FAILED(g_pDWriteFactory->CreateTextLayout(s, (UINT32)wcslen(s), g_fonts[font], width * k, 48.0f * k, &layout))) return;
    layout->SetTextAlignment(align == Left ? DWRITE_TEXT_ALIGNMENT_LEADING : DWRITE_TEXT_ALIGNMENT_TRAILING);
    g_shapes->Flush(Gdiplus::FlushIntentionSync); // shapes drawn so far go underneath
    g_textRenderer.color = RGB(color >> 16 & 255, color >> 8 & 255, color & 255);
    layout->Draw(NULL, &g_textRenderer, (align == Left ? x : x - width) * k, (cy - 24.0f) * k);
    layout->Release();
}

static float TextWidth(const wchar_t* s, Font font) {
    IDWriteTextLayout* layout = NULL;
    DWRITE_TEXT_METRICS m = {};
    if (SUCCEEDED(g_pDWriteFactory->CreateTextLayout(s, (UINT32)wcslen(s), g_fonts[font], 1000.0f, 48.0f, &layout))) {
        layout->GetMetrics(&m);
        layout->Release();
    }
    return m.widthIncludingTrailingWhitespace / g_dpiScale;
}

static void Line(float x1, float y1, float x2, float y2, Colour color, float width) {
    Gdiplus::Pen pen(Ink(color), width);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    g_shapes->DrawLine(&pen, x1, y1, x2, y2);
}

static void Lines(const Gdiplus::PointF* points, int count, Colour color, float width) {
    Gdiplus::Pen pen(Ink(color), width);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    g_shapes->DrawLines(&pen, points, count);
}

static void AddRounded(Gdiplus::GraphicsPath* path, const Rect& r, float radius) {
    float d = radius * 2.0f;
    path->AddArc(r.left, r.top, d, d, 180.0f, 90.0f);
    path->AddArc(r.right - d, r.top, d, d, 270.0f, 90.0f);
    path->AddArc(r.right - d, r.bottom - d, d, d, 0.0f, 90.0f);
    path->AddArc(r.left, r.bottom - d, d, d, 90.0f, 90.0f);
    path->CloseFigure();
}

static void FillRounded(const Rect& r, float radius, Colour color) {
    Gdiplus::GraphicsPath path;
    AddRounded(&path, r, radius);
    Gdiplus::SolidBrush brush(Ink(color));
    g_shapes->FillPath(&brush, &path);
}

static void DrawRounded(const Rect& r, float radius, Colour color, float width) {
    Gdiplus::GraphicsPath path;
    AddRounded(&path, r, radius);
    Gdiplus::Pen pen(Ink(color), width);
    g_shapes->DrawPath(&pen, &path);
}

static void Dot(float cx, float cy, float radius, Colour color) {
    Gdiplus::SolidBrush brush(Ink(color));
    g_shapes->FillEllipse(&brush, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
}

static void Divider(float y) { Line(kPad, y, kModeSize[g_mode].width - kPad, y, kLine, 1.0f); }

static void Bar(float x, float y, float width, float height, Colour color) {
    FillRounded({x, y, x + width, y + height}, height / 2.0f, color);
}

// ---------------------------------------------------------------------------
// Icons, centred on (cx, cy)
// ---------------------------------------------------------------------------

static void FanIcon(float cx, float cy) {
    // One blade pointing up from the hub at (0, 0), drawn three times.
    static const Gdiplus::PointF blade[] = {{-1.6f, -2.6f}, {-5.6f, -5.0f}, {-5.0f, -11.0f}, {0.6f, -11.0f},
                                            {6.0f, -11.0f}, {6.6f, -6.4f}, {2.6f, -2.0f}};
    const float scale = 0.6f;
    Gdiplus::GraphicsPath path;
    path.AddBeziers(blade, 7);
    path.CloseFigure();
    Gdiplus::SolidBrush brush(Ink(kMuted));
    Gdiplus::GraphicsState saved = g_shapes->Save();
    g_shapes->TranslateTransform(cx, cy);
    g_shapes->ScaleTransform(scale, scale);
    for (int i = 0; i < 3; ++i) {
        g_shapes->FillPath(&brush, &path);
        g_shapes->RotateTransform(120.0f);
    }
    g_shapes->Restore(saved);
    Dot(cx, cy, 2.0f * scale, kMuted);
}

static void ArrowIcon(float cx, float cy, bool down) {
    float tip = down ? cy + 4.0f : cy - 4.0f;
    float back = down ? tip - 3.5f : tip + 3.5f;
    const Gdiplus::PointF head[] = {{cx - 3.5f, back}, {cx, tip}, {cx + 3.5f, back}};
    Line(cx, cy - 4.0f, cx, cy + 4.0f, kMuted, 1.4f);
    Lines(head, 3, kMuted, 1.4f);
}

static void WarningIcon(float cx, float cy) {
    Line(cx, cy - 4.5f, cx + 5.0f, cy + 4.0f, kOnHot, 1.4f);
    Line(cx + 5.0f, cy + 4.0f, cx - 5.0f, cy + 4.0f, kOnHot, 1.4f);
    Line(cx - 5.0f, cy + 4.0f, cx, cy - 4.5f, kOnHot, 1.4f);
    Line(cx, cy - 1.2f, cx, cy + 0.8f, kOnHot, 1.3f);
    Line(cx, cy + 2.4f, cx, cy + 2.5f, kOnHot, 1.3f);
}

static void BatteryIcon(float cx, float cy, Colour color) {
    DrawRounded({cx - 8.0f, cy - 4.5f, cx + 6.0f, cy + 4.5f}, 2.0f, color, 1.3f);
    Line(cx + 8.0f, cy - 1.3f, cx + 8.0f, cy + 1.3f, color, 1.3f);
    if (g_data.power == Power::OnBattery) {
        float width = std::max(1.0f, 10.0f * g_data.batteryPercent / 100.0f);
        Gdiplus::SolidBrush brush(Ink(color));
        g_shapes->FillRectangle(&brush, cx - 6.0f, cy - 2.5f, width, 5.0f);
    } else { // a bolt means mains power
        const Gdiplus::PointF bolt[] = {{cx + 0.2f, cy - 2.6f}, {cx - 2.6f, cy + 0.4f}, {cx + 0.8f, cy - 0.2f}, {cx - 1.8f, cy + 2.6f}};
        Lines(bolt, 4, color, 1.2f);
    }
}

// Shows the shape of the layout the button switches to.
static void ModeIcon(float cx, float cy, Mode next, Colour color) {
    float w = next == Slim ? 14.0f : 11.0f;
    float h = next == Expanded ? 12.0f : next == Compact ? 7.0f : 4.0f;
    DrawRounded({cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2}, 1.5f, color, 1.4f);
}

// ---------------------------------------------------------------------------
// Widget parts
// ---------------------------------------------------------------------------

static Mode NextMode() { return (Mode)((g_mode + 1) % ModeCount); }

// Middle of the row that holds the buttons, network and battery. In slim it is the only row.
static float StripY() { return g_stripBottom ? kModeSize[g_mode].height - kStripCentre : kStripCentre; }

// The close button is on the outside, the layout button next to it.
static Rect ButtonRect(int fromEdge) {
    float offset = kButtonMargin + fromEdge * kButton;
    float left = g_buttonsLeft ? offset : kModeSize[g_mode].width - offset - kButton;
    return {left, StripY() - kButton / 2, left + kButton, StripY() + kButton / 2};
}
static Rect CloseRect() { return ButtonRect(0); }
static Rect ModeRect() { return ButtonRect(1); }

static float SlimLeft() { return kSlimPad + (g_buttonsLeft ? kButtonsWidth - 4.0f : 0.0f); }

static float BatteryRight() {
    if (!g_buttonsLeft) return ModeRect().left - 6.0f;
    return kModeSize[g_mode].width - (g_mode == Slim ? kSlimPad : kPad);
}
static Rect BatteryRect() { return {BatteryRight() - 54.0f, StripY() - 11.0f, BatteryRight(), StripY() + 11.0f}; }

// Shows the network (memory in compact), or a short explanation of whatever the mouse is over.
static Rect InfoRect() {
    float left = g_mode == Slim ? SlimLeft() + 429.0f : g_buttonsLeft ? kButtonsWidth + 8.0f : kPad;
    return {left, StripY() - 11.0f, left + 120.0f, StripY() + 11.0f};
}

static void FormatReading(wchar_t (&out)[16], int value, const wchar_t* suffix) {
    if (value == kNoReading) wcscpy(out, L"--");
    else swprintf(out, 16, L"%d%ls", value, suffix);
}

static void FormatRpm(wchar_t (&out)[16], int rpm) {
    if (rpm >= 1000) swprintf(out, 16, L"%d,%03d", rpm / 1000, rpm % 1000);
    else FormatReading(out, rpm, L"");
}

static void Temperature(int temp, float right, float cy) {
    wchar_t s[16];
    FormatReading(s, temp, L"\u00B0");
    bool hot = temp >= kHotTemp;
    if (hot) {
        // Slim has no room for the icon. The filled label still stands out without relying on color.
        bool icon = g_mode != Slim;
        float left = right - TextWidth(s, TempBold) - (icon ? 21.0f : 4.0f);
        FillRounded({left, cy - 9.5f, right + 4.0f, cy + 9.5f}, 5.0f, kHot);
        if (icon) WarningIcon(left + 11.0f, cy);
    }
    Text(s, TempBold, right, cy, 60.0f, hot ? kOnHot : kText, Right);
}

static void Fan(int rpm, float right, float cy) {
    wchar_t s[16];
    FormatRpm(s, rpm);
    FanIcon(right - 41.0f, cy);
    Text(s, SmallBold, right, cy, 36.0f, kText, Right);
}

static void Graph(const float (&history)[kHistoryLen], float x, float y, float width, float height) {
    Line(x, y + height, x + width, y + height, kLine, 1.0f);
    Gdiplus::PointF points[kHistoryLen + 2];
    for (int i = 0; i < kHistoryLen; ++i) {
        float v = std::min(100.0f, std::max(0.0f, history[i]));
        points[i] = {x + (width - 3.0f) * i / (kHistoryLen - 1), y + height - 1.0f - (height - 3.0f) * v / 100.0f};
    }
    const Gdiplus::PointF now = points[kHistoryLen - 1];
    points[kHistoryLen] = {now.X, y + height};
    points[kHistoryLen + 1] = {x, y + height};
    Gdiplus::SolidBrush fill(Ink(kAccent, 36));
    g_shapes->FillPolygon(&fill, points, kHistoryLen + 2);
    Lines(points, kHistoryLen, kAccent, 1.6f);
    Dot(now.X, now.Y, 2.3f, kAccent);
}

static void Network(float x, float cy) {
    wchar_t down[16], up[16];
    // Three digits are enough to read at a glance, and keep the row short.
    auto format = [](wchar_t (&out)[16], double mbps) { swprintf(out, 16, mbps < 99.95 ? L"%.1f" : L"%.0f", mbps); };
    format(down, g_data.netDownMbps);
    format(up, g_data.netUpMbps);
    ArrowIcon(x + 5.0f, cy, true);
    Text(down, SmallBold, x + 13.0f, cy, 34.0f, kText);
    ArrowIcon(x + 52.0f, cy, false);
    Text(up, SmallBold, x + 60.0f, cy, 34.0f, kText);
    Text(L"Mbps", Small, x + 91.0f, cy, 34.0f, kMuted);
}

static void Strip() {
    float cy = StripY();
    Rect info = InfoRect();
    wchar_t text[96] = L"";
    if (g_hover == HoverMode) swprintf(text, 96, L"Switch to %ls", kModeName[NextMode()]);
    else if (g_hover == HoverClose) wcscpy(text, L"Close widget");
    else if (g_hover == HoverNetwork) wcscpy(text, g_data.wifiName);
    else if (g_hover == HoverBattery) {
        wcscpy(text, g_data.power == Power::Charging ? L"Charging"
                   : g_data.power == Power::SmartCharged ? L"Smart charged"
                   : g_data.power == Power::PluggedIn ? L"Plugged in" : L"On battery");
    }

    if (text[0]) {
        Text(text, Small, info.left, cy, info.right - info.left, kLabel);
    } else if (g_mode == Compact) {
        swprintf(text, 96, L"%d%%", g_data.ramUsage);
        Text(L"Memory", Small, info.left, cy, 60.0f, kMuted);
        Text(text, SmallBold, info.left + 50.0f, cy, 40.0f, kText);
    } else {
        Network(info.left, cy);
    }

    if (g_data.power != Power::NoBattery) {
        bool low = g_data.power == Power::OnBattery && g_data.batteryPercent <= kLowBattery;
        swprintf(text, 96, L"%d%%", g_data.batteryPercent);
        BatteryIcon(BatteryRight() - 44.0f, cy, low ? kHot : kMuted);
        Text(text, SmallBold, BatteryRight(), cy, 38.0f, low ? kHot : kText, Right);
    }

    auto button = [](const Rect& r, bool hovered, Colour resting) {
        if (hovered) FillRounded(r, 5.0f, kLine);
        return hovered ? kText : resting;
    };
    Rect mode = ModeRect(), close = CloseRect();
    Colour color = button(mode, g_hover == HoverMode, kMuted);
    ModeIcon((mode.left + mode.right) / 2, cy, NextMode(), color);
    color = button(close, g_hover == HoverClose, kFaint);
    float cx = (close.left + close.right) / 2;
    Line(cx - 3.5f, cy - 3.5f, cx + 3.5f, cy + 3.5f, color, 1.4f);
    Line(cx - 3.5f, cy + 3.5f, cx + 3.5f, cy - 3.5f, color, 1.4f);

    if (g_mode != Slim) Divider(g_stripBottom ? kModeSize[g_mode].height - kStripHeight : kStripHeight);
}

// Top of the readings in the expanded and compact layouts.
static float ContentTop() { return g_stripBottom ? 0.0f : kStripHeight - 4.0f; }

// The expanded layout names the GPU. The smaller ones have no room, so the label says which it is.
static const wchar_t* ShortGpuLabel() { return g_data.gpuIsIntegrated ? L"iGPU" : L"GPU"; }

static void ProcessorBlock(float y, const wchar_t* label, const wchar_t* name, int usage, int temp, int fan, const float (&history)[kHistoryLen]) {
    const float right = kModeSize[Expanded].width - kPad;
    Text(label, LabelBold, kPad, y + 9.0f, 40.0f, kLabel);
    Text(name, Small, kPad + 33.0f, y + 9.0f, 118.0f, kMuted);
    Temperature(temp, right - 62.0f, y + 9.0f);
    Fan(fan, right, y + 9.0f);

    wchar_t s[16];
    swprintf(s, 16, L"%d", usage);
    Text(s, Big, kPad - 1.0f, y + 40.0f, 64.0f, kText);
    Text(L"%", Percent, kPad + TextWidth(s, Big) + 1.0f, y + 46.5f, 20.0f, kMuted);
    Graph(history, 100.0f, y + 23.0f, right - 100.0f, 34.0f);
}

static void DrawExpanded() {
    const float right = kModeSize[Expanded].width - kPad, top = ContentTop();
    ProcessorBlock(top + 12.0f, L"CPU", g_data.cpuName, g_data.cpuUsage, g_data.cpuTemp, g_data.cpuFan, g_data.cpuHistory);
    ProcessorBlock(top + 84.0f, L"GPU", g_data.gpuName, g_data.gpuUsage, g_data.gpuTemp, g_data.gpuFan, g_data.gpuHistory);

    wchar_t s[48];
    Text(L"Memory", LabelBold, kPad, top + 165.0f, 80.0f, kLabel);
    swprintf(s, 48, L"%d%%", g_data.ramUsage);
    Text(s, SmallBold, right, top + 165.0f, 40.0f, kText, Right);
    swprintf(s, 48, L"%.1f of %.1f GB", g_data.ramUsedGB, g_data.ramTotalGB);
    Text(s, Small, right - 40.0f, top + 165.0f, 120.0f, kMuted, Right);
    Bar(kPad, top + 180.0f, right - kPad, 4.0f, kLine);
    Bar(kPad, top + 180.0f, std::max(4.0f, (right - kPad) * g_data.ramUsage / 100.0f), 4.0f, kAccent);
}

static void DrawCompact() {
    const float right = kModeSize[Compact].width - kPad, top = ContentTop();
    auto row = [&](float cy, const wchar_t* label, int usage, int temp, int fan, const float (&history)[kHistoryLen]) {
        wchar_t s[16];
        swprintf(s, 16, L"%d%%", usage);
        Text(label, LabelBold, kPad, cy, 40.0f, kLabel);
        Text(s, CompactBold, kPad + 82.0f, cy, 48.0f, kText, Right);
        Graph(history, kPad + 92.0f, cy - 9.0f, 70.0f, 18.0f);
        Temperature(temp, right - 62.0f, cy);
        Fan(fan, right, cy);
    };
    row(top + 22.0f, L"CPU", g_data.cpuUsage, g_data.cpuTemp, g_data.cpuFan, g_data.cpuHistory);
    row(top + 49.0f, ShortGpuLabel(), g_data.gpuUsage, g_data.gpuTemp, g_data.gpuFan, g_data.gpuHistory);
}

static void DrawSlim() {
    const float cy = StripY(), left = SlimLeft();
    auto group = [cy](float x, float labelWidth, const wchar_t* label, int usage, int temp, int fan) {
        wchar_t s[16];
        swprintf(s, 16, L"%d%%", usage);
        Text(label, LabelBold, x, cy, 40.0f, kLabel);
        x += labelWidth + 35.0f;
        Text(s, SmallBold, x, cy, 40.0f, kText, Right);
        Temperature(temp, x + 35.0f, cy);
        Fan(fan, x + 91.0f, cy);
    };
    auto separator = [cy](float x) { Line(x, cy - 8.0f, x, cy + 8.0f, kLine, 1.0f); };
    group(left, 25.0f, L"CPU", g_data.cpuUsage, g_data.cpuTemp, g_data.cpuFan);
    separator(left + 160.0f);
    group(left + 169.0f, 31.0f, ShortGpuLabel(), g_data.gpuUsage, g_data.gpuTemp, g_data.gpuFan);
    separator(left + 335.0f);
    wchar_t s[16];
    swprintf(s, 16, L"%d%%", g_data.ramUsage);
    Text(L"RAM", LabelBold, left + 344.0f, cy, 40.0f, kLabel);
    Text(s, SmallBold, left + 411.0f, cy, 40.0f, kText, Right);
    separator(left + 420.0f);
    separator(left + 557.0f);
}

// ---------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------

// Makes the canvas match the window size.
static bool PrepareCanvas(HDC hdc, int width, int height) {
    SIZE size = {};
    if (g_canvas && SUCCEEDED(g_canvas->GetSize(&size)) && size.cx == width && size.cy == height) return true;
    delete g_shapes;
    g_shapes = NULL;
    SafeRelease(&g_canvas);

    IDWriteGdiInterop* interop = NULL;
    if (FAILED(g_pDWriteFactory->GetGdiInterop(&interop))) return false;
    interop->CreateBitmapRenderTarget(hdc, width, height, &g_canvas);
    interop->Release();
    if (!g_canvas) return false;
    g_canvas->SetPixelsPerDip(1.0f); // text is laid out in real pixels

    g_shapes = new Gdiplus::Graphics(g_canvas->GetMemoryDC());
    g_shapes->SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g_shapes->SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g_shapes->SetPageUnit(Gdiplus::UnitPixel);
    g_shapes->ScaleTransform(g_dpiScale, g_dpiScale);
    return true;
}

static void OnPaint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    if (rc.right > 0 && rc.bottom > 0 && PrepareCanvas(hdc, rc.right, rc.bottom)) {
        g_shapes->Clear(Ink(kSurface));
        switch (g_mode) {
            case Expanded: DrawExpanded(); break;
            case Compact: DrawCompact(); break;
            default: DrawSlim(); break;
        }
        Strip();
        g_shapes->Flush(Gdiplus::FlushIntentionSync);
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, g_canvas->GetMemoryDC(), 0, 0, SRCCOPY);
    }
    EndPaint(hwnd, &ps);
}

// Everything the current layout shows, as text. If it has not changed there is nothing to redraw.
static std::wstring DisplayKey() {
    wchar_t s[256];
    swprintf(s, 256, L"%d|%d %d %d|%d %d %d %d %ls|%d %.1f|%.1f %.1f|%d %d|%ls", (int)g_mode,
             g_data.cpuUsage, g_data.cpuTemp, g_data.cpuFan, g_data.gpuUsage, g_data.gpuTemp, g_data.gpuFan, (int)g_data.gpuIsIntegrated, g_data.gpuName,
             g_data.ramUsage, g_mode == Expanded ? g_data.ramUsedGB : 0.0,
             g_mode == Compact ? 0.0 : g_data.netDownMbps, g_mode == Compact ? 0.0 : g_data.netUpMbps,
             g_data.batteryPercent, (int)g_data.power, g_data.wifiName);
    std::wstring key = s;
    if (g_mode != Slim) {
        for (const auto& history : {g_data.cpuHistory, g_data.gpuHistory})
            for (int i = 0; i < kHistoryLen; ++i) key += (wchar_t)(L' ' + (int)history[i]);
    }
    return key;
}

// ---------------------------------------------------------------------------
// Position, size and settings
// ---------------------------------------------------------------------------

static SIZE PixelSize(Mode mode) {
    return {(LONG)lroundf(kModeSize[mode].width * g_dpiScale), (LONG)lroundf(kModeSize[mode].height * g_dpiScale)};
}

static RECT WorkArea(const RECT& r) {
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfo(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcWork;
}

// Moves a window rectangle fully onto the nearest screen.
static RECT KeepOnScreen(RECT r) {
    RECT work = WorkArea(r);
    LONG dx = 0, dy = 0;
    if (r.right > work.right) dx = work.right - r.right;
    if (r.left + dx < work.left) dx = work.left - r.left;
    if (r.bottom > work.bottom) dy = work.bottom - r.bottom;
    if (r.top + dy < work.top) dy = work.top - r.top;
    OffsetRect(&r, dx, dy);
    return r;
}

// Picks a corner from which every layout fits on the screen. Keeps the current one if it does.
static void ChooseCorner(const RECT& r) {
    RECT work = WorkArea(r);
    LONG widest = PixelSize(Slim).cx, tallest = PixelSize(Expanded).cy;
    bool leftFits = r.left + widest <= work.right, rightFits = r.right - widest >= work.left;
    bool topFits = r.top + tallest <= work.bottom, bottomFits = r.bottom - tallest >= work.top;
    if (g_buttonsLeft ? !leftFits && rightFits : !rightFits && leftFits) g_buttonsLeft = !g_buttonsLeft;
    if (g_stripBottom ? !bottomFits && topFits : !topFits && bottomFits) g_stripBottom = !g_stripBottom;
}

static void SaveSettings(const RECT& r) {
    auto save = [](const wchar_t* name, LONG value) {
        RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, name, REG_DWORD, &value, sizeof(value));
    };
    save(L"Mode", g_mode);
    save(L"X", r.left);
    save(L"Y", r.top);
    save(L"ButtonsLeft", g_buttonsLeft);
    save(L"StripBottom", g_stripBottom);
}

static bool LoadSetting(const wchar_t* name, LONG* value) {
    DWORD size = sizeof(*value);
    return RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, name, RRF_RT_REG_DWORD, NULL, value, &size) == ERROR_SUCCESS;
}

static RECT StartingRect() {
    LONG mode = Expanded, x = 0, y = 0, flag = 0;
    if (LoadSetting(L"Mode", &mode) && mode >= 0 && mode < ModeCount) g_mode = (Mode)mode;
    SIZE size = PixelSize(g_mode);
    if (!LoadSetting(L"X", &x) || !LoadSetting(L"Y", &y)) {
        x = GetSystemMetrics(SM_CXSCREEN) - size.cx - 20;
        y = 20;
    }
    if (LoadSetting(L"ButtonsLeft", &flag)) g_buttonsLeft = flag != 0;
    if (LoadSetting(L"StripBottom", &flag)) g_stripBottom = flag != 0;
    RECT r = KeepOnScreen({x, y, x + size.cx, y + size.cy});
    ChooseCorner(r);
    return r;
}

static void MoveTo(const RECT& r) {
    SetWindowPos(g_hwnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    RedrawWindow(g_hwnd, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
}

// After a drag or a screen change: stay on screen, and pick the corner to grow from.
static void Settle() {
    RECT r;
    GetWindowRect(g_hwnd, &r);
    r = KeepOnScreen(r);
    ChooseCorner(r);
    MoveTo(r);
    SaveSettings(r);
}

// Changes the size at once, without animating, so the button does not shake under the mouse.
static void SwitchMode() {
    RECT r;
    GetWindowRect(g_hwnd, &r);
    g_mode = NextMode();
    SIZE size = PixelSize(g_mode);
    if (g_buttonsLeft) r.right = r.left + size.cx;
    else r.left = r.right - size.cx;
    if (g_stripBottom) r.top = r.bottom - size.cy;
    else r.bottom = r.top + size.cy;
    r = KeepOnScreen(r);
    MoveTo(r);
    SaveSettings(r);
}

// ---------------------------------------------------------------------------
// Window
// ---------------------------------------------------------------------------

static Hover HitTest(LPARAM lParam) {
    float x = GET_X_LPARAM(lParam) / g_dpiScale, y = GET_Y_LPARAM(lParam) / g_dpiScale;
    auto inside = [&](const Rect& r) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; };
    if (inside(CloseRect())) return HoverClose;
    if (inside(ModeRect())) return HoverMode;
    if (g_data.power != Power::NoBattery && inside(BatteryRect())) return HoverBattery;
    if (g_mode != Compact && inside(InfoRect())) return HoverNetwork;
    return HoverElsewhere;
}

static void SetHover(Hover hover) {
    if (hover == g_hover) return;
    g_hover = hover;
    InvalidateRect(g_hwnd, NULL, FALSE);
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_NCHITTEST:
            return HTCLIENT;

        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            SetHover(HitTest(lParam));
            return 0;
        }

        case WM_MOUSELEAVE:
            SetHover(HoverNone);
            return 0;

        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: // so quick repeated clicks on the button all count
            switch (HitTest(lParam)) {
                case HoverClose:
                    g_exiting = true;
                    DestroyWindow(hwnd);
                    break;
                case HoverMode:
                    SwitchMode();
                    break;
                default: // drag from anywhere else
                    ReleaseCapture();
                    SendMessage(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
            return 0;

        case WM_EXITSIZEMOVE:
        case WM_DISPLAYCHANGE:
            Settle();
            return 0;

        case WM_APP_SENSORS: {
            g_data = GetSnapshot();
            std::wstring key = DisplayKey();
            if (key != g_drawnKey) {
                g_drawnKey.swap(key);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_POWERBROADCAST:
            if (wParam == PBT_POWERSETTINGCHANGE) {
                const POWERBROADCAST_SETTING* setting = (const POWERBROADCAST_SETTING*)lParam;
                if (IsEqualGUID(setting->PowerSetting, GUID_CONSOLE_DISPLAY_STATE)) SetSensorsPaused(setting->Data[0] == 0);
            } else if (wParam == PBT_APMRESUMEAUTOMATIC) {
                ReconnectSensors();
            }
            return TRUE;

        case WM_PAINT:
            OnPaint(hwnd);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_NCCALCSIZE:
            if (wParam == TRUE) return 0;
            break;

        case WM_CLOSE:
            g_exiting = true;
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            g_hwnd = NULL;
            if (g_exiting) PostQuitMessage(0);
            return 0;
    }
    return DefWindowProc(hwnd, uMsg, wParam, lParam);
}

static BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam) {
    HWND p = FindWindowEx(hwnd, NULL, L"SHELLDLL_DefView", NULL);
    if (p != NULL) {
        HWND* ret = (HWND*)lParam;
        *ret = FindWindowEx(NULL, hwnd, L"WorkerW", NULL);
    }
    return TRUE;
}

static HWND GetDesktopWindowHandle() {
    HWND progman = FindWindow(L"Progman", NULL);
    SendMessageTimeout(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, nullptr);
    HWND workerw = NULL;
    EnumWindows(EnumWindowsProc, (LPARAM)&workerw);
    return workerw ? workerw : progman;
}

static bool CreateWidgetWindow(HINSTANCE hInstance) {
    RECT r = StartingRect();
    g_hwnd = CreateWindowEx(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClassName, L"Resource Monitor", WS_POPUP,
                            r.left, r.top, r.right - r.left, r.bottom - r.top, GetDesktopWindowHandle(), NULL, hInstance, NULL);
    if (!g_hwnd) return false;

    SetLayeredWindowAttributes(g_hwnd, 0, kOpacity, LWA_ALPHA);
    int corners = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(g_hwnd, 33, &corners, sizeof(corners)); // DWMWA_WINDOW_CORNER_PREFERENCE
    int dark = 1;
    DwmSetWindowAttribute(g_hwnd, 20, &dark, sizeof(dark)); // DWMWA_USE_IMMERSIVE_DARK_MODE
    int borderColor = 0xFFFFFFFE; // DWMWA_COLOR_NONE
    DwmSetWindowAttribute(g_hwnd, 34, &borderColor, sizeof(borderColor)); // DWMWA_BORDER_COLOR

    RegisterPowerSettingNotification(g_hwnd, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);
    g_drawnKey.clear();
    SetWindowPos(g_hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
    ShowWindow(g_hwnd, SW_SHOWNA);
    return true;
}

static bool CreateDrawingResources() {
    ULONG_PTR token;
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&token, &input, NULL) != Gdiplus::Ok) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&g_pDWriteFactory)))) return false;
    // ClearType level 0 is plain greyscale smoothing, which suits a see-through window.
    if (FAILED(g_pDWriteFactory->CreateCustomRenderingParams(1.8f, 0.5f, 0.0f, DWRITE_PIXEL_GEOMETRY_FLAT, DWRITE_RENDERING_MODE_CLEARTYPE_NATURAL_SYMMETRIC, &g_textParams))) return false;

    const struct { float size; DWRITE_FONT_WEIGHT weight; } fonts[FontCount] = {
        {12.0f, DWRITE_FONT_WEIGHT_NORMAL},    // Small
        {12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD}, // SmallBold
        {13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD}, // LabelBold
        {14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD}, // TempBold
        {16.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD}, // CompactBold
        {15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD}, // Percent
        {30.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD}, // Big
    };
    for (int i = 0; i < FontCount; ++i) {
        if (FAILED(g_pDWriteFactory->CreateTextFormat(L"Segoe UI", NULL, fonts[i].weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, fonts[i].size * g_dpiScale, L"en-us", &g_fonts[i]))) return false;
        g_fonts[i]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        g_fonts[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* ellipsis = NULL;
        if (i == Small && SUCCEEDED(g_pDWriteFactory->CreateEllipsisTrimmingSign(g_fonts[i], &ellipsis))) {
            DWRITE_TRIMMING trimming = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            g_fonts[i]->SetTrimming(&trimming, ellipsis);
            ellipsis->Release();
        }
    }
    return true;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int) {
    CreateMutex(NULL, FALSE, L"Local\\ResourceMonitorWidget");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0; // already running

    SetProcessDPIAware();
    HDC screen = GetDC(NULL);
    g_dpiScale = GetDeviceCaps(screen, LOGPIXELSX) / 96.0f;
    ReleaseDC(NULL, screen);

    if (!CreateDrawingResources()) return 1;

    WNDCLASS wc = {};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kClassName;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    if (!RegisterClass(&wc) || !CreateWidgetWindow(hInstance)) return 1;
    StartSensors(g_hwnd, WM_APP_SENSORS);

    // The desktop owns the widget's window, so an Explorer restart takes the window with it.
    // This check puts it back once the desktop has returned.
    SetTimer(NULL, 0, 5000, NULL);

    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        if (msg.hwnd == NULL && msg.message == WM_TIMER) {
            if (!IsWindow(g_hwnd) && FindWindow(L"Progman", NULL)) {
                if (CreateWidgetWindow(hInstance)) SetSensorWindow(g_hwnd);
            }
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    StopSensors();
    return 0;
}
