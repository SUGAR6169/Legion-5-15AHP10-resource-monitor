#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include "sensors.h"
#include <windowsx.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>

// ---------------------------------------------------------------------------
// Layout. All sizes are in DIPs, so they scale with the display.
// ---------------------------------------------------------------------------

enum Mode { Expanded, Compact, Slim, ModeCount };

static const D2D1_SIZE_F kModeSize[ModeCount] = {{320.0f, 240.0f}, {320.0f, 110.0f}, {790.0f, 40.0f}};
static const wchar_t* const kModeName[ModeCount] = {L"expanded", L"compact", L"slim"};

static const float kPad = 16.0f;
static const float kButton = 22.0f;
static const int kHotTemp = 80;
static const int kLowBattery = 20;
static const DWORD kAnimationMs = 160;

static const UINT WM_APP_SENSORS = WM_APP + 1;
static const UINT_PTR kAnimationTimer = 1;
static const wchar_t kClassName[] = L"ResourceMonitorWidget";
static const wchar_t kSettingsKey[] = L"Software\\ResourceMonitorWidget";

static D2D1_COLOR_F Rgb(UINT32 rgb, float a = 1.0f) { return D2D1::ColorF(rgb, a); }
static const D2D1_COLOR_F kSurface = Rgb(0x15171B, 0.95f);
static const D2D1_COLOR_F kText = Rgb(0xF4F6F9);
static const D2D1_COLOR_F kLabel = Rgb(0xD5DAE2);
static const D2D1_COLOR_F kMuted = Rgb(0x9AA1AD);
static const D2D1_COLOR_F kLine = Rgb(0x2C3038);
static const D2D1_COLOR_F kAccent = Rgb(0x4C9BE8);
static const D2D1_COLOR_F kHot = Rgb(0xFF8A65);
static const D2D1_COLOR_F kOnHot = Rgb(0x1A0D0A);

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

static RECT g_animFrom, g_animTo;
static ULONGLONG g_animStart = 0;
static bool g_animating = false;
static bool g_anchorRight = true, g_anchorBottom = false;

static ID2D1Factory* g_pD2DFactory = NULL;
static ID2D1HwndRenderTarget* g_rt = NULL;
static ID2D1SolidColorBrush* g_brush = NULL;
static ID2D1StrokeStyle* g_round = NULL;
static ID2D1PathGeometry* g_fanBlade = NULL;
static IDWriteFactory* g_pDWriteFactory = NULL;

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

static ID2D1SolidColorBrush* Ink(const D2D1_COLOR_F& color) {
    g_brush->SetColor(color);
    return g_brush;
}

enum Align { Left, Right };

// Draws one line, vertically centred on cy. Only the Small font shortens long text with "…";
// numbers are never cut.
static void Text(const wchar_t* s, Font font, float x, float cy, float width, const D2D1_COLOR_F& color, Align align = Left) {
    g_fonts[font]->SetTextAlignment(align == Left ? DWRITE_TEXT_ALIGNMENT_LEADING : DWRITE_TEXT_ALIGNMENT_TRAILING);
    float left = align == Left ? x : x - width;
    g_rt->DrawText(s, (UINT32)wcslen(s), g_fonts[font], D2D1::RectF(left, cy - 24.0f, left + width, cy + 24.0f), Ink(color));
}

static float TextWidth(const wchar_t* s, Font font) {
    IDWriteTextLayout* layout = NULL;
    DWRITE_TEXT_METRICS m = {};
    if (SUCCEEDED(g_pDWriteFactory->CreateTextLayout(s, (UINT32)wcslen(s), g_fonts[font], 1000.0f, 48.0f, &layout))) {
        layout->GetMetrics(&m);
        layout->Release();
    }
    return m.widthIncludingTrailingWhitespace;
}

static void Line(float x1, float y1, float x2, float y2, const D2D1_COLOR_F& color, float width) {
    g_rt->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), Ink(color), width, g_round);
}

static void Divider(float y, float right) { Line(kPad, y, right, y, kLine, 1.0f); }

static void Bar(float x, float y, float width, float height, const D2D1_COLOR_F& color) {
    D2D1_ROUNDED_RECT r = {D2D1::RectF(x, y, x + width, y + height), height / 2.0f, height / 2.0f};
    g_rt->FillRoundedRectangle(&r, Ink(color));
}

// ---------------------------------------------------------------------------
// Icons, centred on (cx, cy)
// ---------------------------------------------------------------------------

static void FanIcon(float cx, float cy) {
    const float scale = 0.6f;
    for (int i = 0; i < 3; ++i) {
        g_rt->SetTransform(D2D1::Matrix3x2F::Rotation(120.0f * i) * D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(cx, cy));
        g_rt->FillGeometry(g_fanBlade, Ink(kMuted));
    }
    g_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    D2D1_ELLIPSE hub = {D2D1::Point2F(cx, cy), 2.0f * scale, 2.0f * scale};
    g_rt->FillEllipse(&hub, Ink(kMuted));
}

static void ArrowIcon(float cx, float cy, bool down) {
    float tip = down ? cy + 4.0f : cy - 4.0f;
    float back = down ? tip - 3.5f : tip + 3.5f;
    Line(cx, cy - 4.0f, cx, cy + 4.0f, kMuted, 1.4f);
    Line(cx - 3.5f, back, cx, tip, kMuted, 1.4f);
    Line(cx + 3.5f, back, cx, tip, kMuted, 1.4f);
}

static void WarningIcon(float cx, float cy) {
    Line(cx, cy - 4.5f, cx + 5.0f, cy + 4.0f, kOnHot, 1.4f);
    Line(cx + 5.0f, cy + 4.0f, cx - 5.0f, cy + 4.0f, kOnHot, 1.4f);
    Line(cx - 5.0f, cy + 4.0f, cx, cy - 4.5f, kOnHot, 1.4f);
    Line(cx, cy - 1.2f, cx, cy + 0.8f, kOnHot, 1.3f);
    Line(cx, cy + 2.4f, cx, cy + 2.5f, kOnHot, 1.3f);
}

static void BatteryIcon(float cx, float cy, const D2D1_COLOR_F& color) {
    D2D1_ROUNDED_RECT shell = {D2D1::RectF(cx - 8.0f, cy - 4.5f, cx + 6.0f, cy + 4.5f), 2.0f, 2.0f};
    g_rt->DrawRoundedRectangle(&shell, Ink(color), 1.3f);
    Line(cx + 8.0f, cy - 1.3f, cx + 8.0f, cy + 1.3f, color, 1.3f);
    if (g_data.power == Power::OnBattery) {
        float width = std::max(1.0f, 10.0f * g_data.batteryPercent / 100.0f);
        g_rt->FillRectangle(D2D1::RectF(cx - 6.0f, cy - 2.5f, cx - 6.0f + width, cy + 2.5f), Ink(color));
    } else { // a bolt means mains power
        Line(cx + 0.2f, cy - 2.6f, cx - 2.6f, cy + 0.4f, color, 1.2f);
        Line(cx - 2.6f, cy + 0.4f, cx + 0.8f, cy - 0.2f, color, 1.2f);
        Line(cx + 0.8f, cy - 0.2f, cx - 1.8f, cy + 2.6f, color, 1.2f);
    }
}

// Shows the shape of the layout the button switches to.
static void ModeIcon(float cx, float cy, Mode next, const D2D1_COLOR_F& color) {
    float w = next == Slim ? 14.0f : 11.0f;
    float h = next == Expanded ? 12.0f : next == Compact ? 7.0f : 4.0f;
    D2D1_ROUNDED_RECT r = {D2D1::RectF(cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2), 1.5f, 1.5f};
    g_rt->DrawRoundedRectangle(&r, Ink(color), 1.4f);
}

// ---------------------------------------------------------------------------
// Widget parts
// ---------------------------------------------------------------------------

static Mode NextMode() { return (Mode)((g_mode + 1) % ModeCount); }

// Centre line of the row that holds the buttons, network and battery.
static float FooterY() { return g_mode == Slim ? 20.0f : kModeSize[g_mode].height - 23.0f; }

static D2D1_RECT_F ButtonRect(int fromRight) {
    float right = kModeSize[g_mode].width - 9.0f - fromRight * kButton;
    return D2D1::RectF(right - kButton, FooterY() - kButton / 2, right, FooterY() + kButton / 2);
}
static D2D1_RECT_F CloseRect() { return ButtonRect(0); }
static D2D1_RECT_F ModeRect() { return ButtonRect(1); }

static float BatteryRight() { return ModeRect().left - 6.0f; }
static D2D1_RECT_F BatteryRect() { return D2D1::RectF(BatteryRight() - 58.0f, FooterY() - 11.0f, BatteryRight(), FooterY() + 11.0f); }

// The space at the start of the footer. It shows the network (memory in compact mode),
// or a short explanation of whatever the mouse is over.
static D2D1_RECT_F InfoRect() {
    float left = g_mode == Slim ? 518.0f : kPad;
    return D2D1::RectF(left, FooterY() - 11.0f, left + 146.0f, FooterY() + 11.0f);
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
    if (temp < kHotTemp) {
        Text(s, TempBold, right, cy, 60.0f, kText, Right);
        return;
    }
    float width = TextWidth(s, TempBold) + 26.0f;
    D2D1_ROUNDED_RECT pill = {D2D1::RectF(right - width + 5.0f, cy - 9.5f, right + 5.0f, cy + 9.5f), 5.0f, 5.0f};
    g_rt->FillRoundedRectangle(&pill, Ink(kHot));
    WarningIcon(pill.rect.left + 11.0f, cy);
    Text(s, TempBold, right, cy, 60.0f, kOnHot, Right);
}

static void Fan(int rpm, float right, float cy) {
    wchar_t s[16];
    FormatRpm(s, rpm);
    FanIcon(right - 43.0f, cy);
    Text(s, SmallBold, right, cy, 36.0f, kText, Right);
}

static void Graph(const float (&history)[kHistoryLen], float x, float y, float width, float height) {
    Line(x, y + height, x + width, y + height, kLine, 1.0f);
    ID2D1PathGeometry* fill = NULL;
    ID2D1PathGeometry* line = NULL;
    ID2D1GeometrySink* fillSink = NULL;
    ID2D1GeometrySink* lineSink = NULL;
    if (SUCCEEDED(g_pD2DFactory->CreatePathGeometry(&fill)) && SUCCEEDED(g_pD2DFactory->CreatePathGeometry(&line)) &&
        SUCCEEDED(fill->Open(&fillSink)) && SUCCEEDED(line->Open(&lineSink))) {
        D2D1_POINT_2F points[kHistoryLen];
        for (int i = 0; i < kHistoryLen; ++i) {
            float v = std::min(100.0f, std::max(0.0f, history[i]));
            points[i] = D2D1::Point2F(x + (width - 3.0f) * i / (kHistoryLen - 1), y + height - 1.0f - (height - 3.0f) * v / 100.0f);
        }
        fillSink->BeginFigure(D2D1::Point2F(x, y + height), D2D1_FIGURE_BEGIN_FILLED);
        fillSink->AddLines(points, kHistoryLen);
        fillSink->AddLine(D2D1::Point2F(points[kHistoryLen - 1].x, y + height));
        fillSink->EndFigure(D2D1_FIGURE_END_CLOSED);
        fillSink->Close();
        lineSink->BeginFigure(points[0], D2D1_FIGURE_BEGIN_HOLLOW);
        lineSink->AddLines(points + 1, kHistoryLen - 1);
        lineSink->EndFigure(D2D1_FIGURE_END_OPEN);
        lineSink->Close();

        D2D1_COLOR_F tint = kAccent;
        tint.a = 0.14f;
        g_rt->FillGeometry(fill, Ink(tint));
        g_rt->DrawGeometry(line, Ink(kAccent), 1.6f);
        D2D1_ELLIPSE now = {points[kHistoryLen - 1], 2.3f, 2.3f};
        g_rt->FillEllipse(&now, Ink(kAccent));
    }
    SafeRelease(&fillSink);
    SafeRelease(&lineSink);
    SafeRelease(&fill);
    SafeRelease(&line);
}

static void Network(float x, float cy) {
    wchar_t down[16], up[16];
    auto format = [](wchar_t (&out)[16], double mbps) { swprintf(out, 16, mbps < 999.95 ? L"%.1f" : L"%.0f", mbps); };
    format(down, g_data.netDownMbps);
    format(up, g_data.netUpMbps);
    ArrowIcon(x + 5.0f, cy, true);
    Text(down, SmallBold, x + 14.0f, cy, 38.0f, kText);
    ArrowIcon(x + 61.0f, cy, false);
    Text(up, SmallBold, x + 70.0f, cy, 38.0f, kText);
    Text(L"Mbps", Small, x + 112.0f, cy, 40.0f, kMuted);
}

static void Footer() {
    float cy = FooterY();
    D2D1_RECT_F info = InfoRect();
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
        BatteryIcon(BatteryRight() - 46.0f, cy, low ? kHot : kMuted);
        Text(text, SmallBold, BatteryRight(), cy, 38.0f, low ? kHot : kText, Right);
    }

    auto button = [](const D2D1_RECT_F& r, bool hovered) {
        if (hovered) {
            D2D1_ROUNDED_RECT bg = {r, 5.0f, 5.0f};
            g_rt->FillRoundedRectangle(&bg, Ink(kLine));
        }
        return hovered ? kText : kMuted;
    };
    D2D1_RECT_F mode = ModeRect();
    D2D1_COLOR_F color = button(mode, g_hover == HoverMode);
    ModeIcon((mode.left + mode.right) / 2, cy, NextMode(), color);
    if (g_hover != HoverNone) { // the close button only shows while the mouse is over the widget
        D2D1_RECT_F close = CloseRect();
        float cx = (close.left + close.right) / 2;
        color = button(close, g_hover == HoverClose);
        Line(cx - 3.5f, cy - 3.5f, cx + 3.5f, cy + 3.5f, color, 1.4f);
        Line(cx - 3.5f, cy + 3.5f, cx + 3.5f, cy - 3.5f, color, 1.4f);
    }
}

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
    const float right = kModeSize[Expanded].width - kPad;
    ProcessorBlock(12.0f, L"CPU", g_data.cpuName, g_data.cpuUsage, g_data.cpuTemp, g_data.cpuFan, g_data.cpuHistory);
    ProcessorBlock(84.0f, L"GPU", g_data.gpuName, g_data.gpuUsage, g_data.gpuTemp, g_data.gpuFan, g_data.gpuHistory);

    wchar_t s[48];
    Text(L"Memory", LabelBold, kPad, 165.0f, 80.0f, kLabel);
    swprintf(s, 48, L"%d%%", g_data.ramUsage);
    Text(s, SmallBold, right, 165.0f, 40.0f, kText, Right);
    swprintf(s, 48, L"%.1f of %.1f GB", g_data.ramUsedGB, g_data.ramTotalGB);
    Text(s, Small, right - 40.0f, 165.0f, 120.0f, kMuted, Right);
    Bar(kPad, 180.0f, right - kPad, 4.0f, kLine);
    Bar(kPad, 180.0f, std::max(4.0f, (right - kPad) * g_data.ramUsage / 100.0f), 4.0f, kAccent);
    Divider(198.0f, right);
}

static void DrawCompact() {
    const float right = kModeSize[Compact].width - kPad;
    auto row = [&](float cy, const wchar_t* label, int usage, int temp, int fan, const float (&history)[kHistoryLen]) {
        wchar_t s[16];
        swprintf(s, 16, L"%d%%", usage);
        Text(label, LabelBold, kPad, cy, 40.0f, kLabel);
        Text(s, CompactBold, kPad + 82.0f, cy, 48.0f, kText, Right);
        Graph(history, kPad + 92.0f, cy - 9.0f, 70.0f, 18.0f);
        Temperature(temp, right - 62.0f, cy);
        Fan(fan, right, cy);
    };
    row(24.0f, L"CPU", g_data.cpuUsage, g_data.cpuTemp, g_data.cpuFan, g_data.cpuHistory);
    row(51.0f, ShortGpuLabel(), g_data.gpuUsage, g_data.gpuTemp, g_data.gpuFan, g_data.gpuHistory);
    Divider(70.0f, right);
}

static void DrawSlim() {
    auto group = [](float x, float labelWidth, const wchar_t* label, int usage, int temp, int fan) {
        wchar_t s[16];
        swprintf(s, 16, L"%d%%", usage);
        Text(label, LabelBold, x, 20.0f, labelWidth, kLabel);
        x += labelWidth;
        Text(s, SmallBold, x + 36.0f, 20.0f, 40.0f, kText, Right);
        Temperature(temp, x + 100.0f, 20.0f);
        Fan(fan, x + 160.0f, 20.0f);
    };
    auto separator = [](float x) { Line(x, 12.0f, x, 28.0f, kLine, 1.0f); };
    group(kPad, 28.0f, L"CPU", g_data.cpuUsage, g_data.cpuTemp, g_data.cpuFan);
    separator(214.0f);
    group(224.0f, 32.0f, ShortGpuLabel(), g_data.gpuUsage, g_data.gpuTemp, g_data.gpuFan);
    separator(426.0f);
    wchar_t s[16];
    swprintf(s, 16, L"%d%%", g_data.ramUsage);
    Text(L"RAM", LabelBold, 436.0f, 20.0f, 32.0f, kLabel);
    Text(s, SmallBold, 498.0f, 20.0f, 36.0f, kText, Right);
    separator(508.0f);
    separator(668.0f);
}

// ---------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------

static HRESULT CreateDeviceResources() {
    if (g_rt) return S_OK;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    HRESULT hr = g_pD2DFactory->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)),
        D2D1::HwndRenderTargetProperties(g_hwnd, D2D1::SizeU(rc.right, rc.bottom)), &g_rt);
    if (SUCCEEDED(hr)) {
        g_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        hr = g_rt->CreateSolidColorBrush(kText, &g_brush);
    }
    return hr;
}

static void DiscardDeviceResources() {
    SafeRelease(&g_brush);
    SafeRelease(&g_rt);
}

static void OnPaint() {
    if (FAILED(CreateDeviceResources())) {
        DiscardDeviceResources();
        return;
    }
    g_rt->BeginDraw();
    g_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    g_rt->Clear(D2D1::ColorF(kSurface.r * kSurface.a, kSurface.g * kSurface.a, kSurface.b * kSurface.a, kSurface.a));
    switch (g_mode) {
        case Expanded: DrawExpanded(); break;
        case Compact: DrawCompact(); break;
        default: DrawSlim(); break;
    }
    Footer();
    if (g_rt->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) {
        DiscardDeviceResources();
        InvalidateRect(g_hwnd, NULL, FALSE);
    }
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

// Moves a window rectangle fully onto the nearest screen.
static RECT KeepOnScreen(RECT r) {
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfo(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
    LONG dx = 0, dy = 0;
    if (r.right > mi.rcWork.right) dx = mi.rcWork.right - r.right;
    if (r.left + dx < mi.rcWork.left) dx = mi.rcWork.left - r.left;
    if (r.bottom > mi.rcWork.bottom) dy = mi.rcWork.bottom - r.bottom;
    if (r.top + dy < mi.rcWork.top) dy = mi.rcWork.top - r.top;
    OffsetRect(&r, dx, dy);
    return r;
}

static void SaveSettings(const RECT& r) {
    auto save = [](const wchar_t* name, LONG value) {
        RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, name, REG_DWORD, &value, sizeof(value));
    };
    save(L"Mode", g_mode);
    save(L"X", r.left);
    save(L"Y", r.top);
}

static bool LoadSetting(const wchar_t* name, LONG* value) {
    DWORD size = sizeof(*value);
    return RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, name, RRF_RT_REG_DWORD, NULL, value, &size) == ERROR_SUCCESS;
}

static RECT StartingRect() {
    LONG mode = Expanded, x = 0, y = 0;
    if (LoadSetting(L"Mode", &mode) && mode >= 0 && mode < ModeCount) g_mode = (Mode)mode;
    SIZE size = PixelSize(g_mode);
    if (!LoadSetting(L"X", &x) || !LoadSetting(L"Y", &y)) {
        x = GetSystemMetrics(SM_CXSCREEN) - size.cx - 20;
        y = 20;
    }
    return KeepOnScreen({x, y, x + size.cx, y + size.cy});
}

static void MoveTo(const RECT& r) {
    SetWindowPos(g_hwnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void SwitchMode() {
    RECT from;
    GetWindowRect(g_hwnd, &from);
    // Grow away from the nearest screen edge, so the widget stays in its corner.
    RECT base = g_animating ? g_animTo : from;
    if (!g_animating) {
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        GetMonitorInfo(MonitorFromRect(&base, MONITOR_DEFAULTTONEAREST), &mi);
        g_anchorRight = base.left + base.right > mi.rcWork.left + mi.rcWork.right;
        g_anchorBottom = base.top + base.bottom > mi.rcWork.top + mi.rcWork.bottom;
    }

    g_mode = NextMode();
    g_hover = HoverElsewhere;
    SIZE size = PixelSize(g_mode);
    RECT to;
    to.left = g_anchorRight ? base.right - size.cx : base.left;
    to.top = g_anchorBottom ? base.bottom - size.cy : base.top;
    to.right = to.left + size.cx;
    to.bottom = to.top + size.cy;
    to = KeepOnScreen(to);
    SaveSettings(to);

    BOOL animations = TRUE;
    SystemParametersInfo(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
    g_animFrom = from;
    g_animTo = to;
    if (animations) {
        g_animating = true;
        g_animStart = GetTickCount64();
        SetTimer(g_hwnd, kAnimationTimer, 10, NULL);
    } else {
        MoveTo(to);
    }
    InvalidateRect(g_hwnd, NULL, FALSE);
}

static void StepAnimation() {
    float t = (float)(GetTickCount64() - g_animStart) / kAnimationMs;
    if (t >= 1.0f) {
        g_animating = false;
        KillTimer(g_hwnd, kAnimationTimer);
        MoveTo(g_animTo);
    } else {
        float e = 1.0f - powf(1.0f - t, 3.0f);
        auto mix = [e](LONG a, LONG b) { return a + (LONG)lroundf((b - a) * e); };
        MoveTo({mix(g_animFrom.left, g_animTo.left), mix(g_animFrom.top, g_animTo.top), mix(g_animFrom.right, g_animTo.right), mix(g_animFrom.bottom, g_animTo.bottom)});
    }
    InvalidateRect(g_hwnd, NULL, FALSE);
}

// ---------------------------------------------------------------------------
// Window
// ---------------------------------------------------------------------------

static Hover HitTest(LPARAM lParam) {
    float x = GET_X_LPARAM(lParam) / g_dpiScale, y = GET_Y_LPARAM(lParam) / g_dpiScale;
    auto inside = [&](const D2D1_RECT_F& r) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; };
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
            if (!g_animating) SetHover(HitTest(lParam));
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
                    if (!g_animating) {
                        ReleaseCapture();
                        SendMessage(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                    }
            }
            return 0;

        case WM_EXITSIZEMOVE: {
            RECT r;
            GetWindowRect(hwnd, &r);
            SaveSettings(r);
            return 0;
        }

        case WM_TIMER:
            if (wParam == kAnimationTimer) StepAnimation();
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

        case WM_DISPLAYCHANGE: {
            RECT r;
            GetWindowRect(hwnd, &r);
            if (!g_animating) MoveTo(KeepOnScreen(r));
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
            OnPaint();
            ValidateRect(hwnd, NULL);
            return 0;

        case WM_SIZE:
            if (g_rt) g_rt->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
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
            DiscardDeviceResources();
            g_animating = false;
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
    g_hwnd = CreateWindowEx(WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClassName, L"Resource Monitor", WS_POPUP,
                            r.left, r.top, r.right - r.left, r.bottom - r.top, GetDesktopWindowHandle(), NULL, hInstance, NULL);
    if (!g_hwnd) return false;

    int corners = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(g_hwnd, 33, &corners, sizeof(corners)); // DWMWA_WINDOW_CORNER_PREFERENCE
    int dark = 1;
    DwmSetWindowAttribute(g_hwnd, 20, &dark, sizeof(dark)); // DWMWA_USE_IMMERSIVE_DARK_MODE
    int borderColor = 0xFFFFFFFE; // DWMWA_COLOR_NONE
    DwmSetWindowAttribute(g_hwnd, 34, &borderColor, sizeof(borderColor)); // DWMWA_BORDER_COLOR
    MARGINS margins = {-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(g_hwnd, &margins);

    RegisterPowerSettingNotification(g_hwnd, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);
    g_drawnKey.clear();
    SetWindowPos(g_hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
    ShowWindow(g_hwnd, SW_SHOWNA);
    return true;
}

static bool CreateDrawingResources() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_pD2DFactory))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&g_pDWriteFactory)))) return false;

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
        if (FAILED(g_pDWriteFactory->CreateTextFormat(L"Segoe UI", NULL, fonts[i].weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, fonts[i].size, L"en-us", &g_fonts[i]))) return false;
        g_fonts[i]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        g_fonts[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* ellipsis = NULL;
        if (i == Small && SUCCEEDED(g_pDWriteFactory->CreateEllipsisTrimmingSign(g_fonts[i], &ellipsis))) {
            DWRITE_TRIMMING trimming = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            g_fonts[i]->SetTrimming(&trimming, ellipsis);
            ellipsis->Release();
        }
    }

    D2D1_STROKE_STYLE_PROPERTIES round = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    if (FAILED(g_pD2DFactory->CreateStrokeStyle(&round, NULL, 0, &g_round))) return false;

    // One fan blade pointing up from the hub at (0, 0). The icon draws it three times.
    ID2D1GeometrySink* sink = NULL;
    if (FAILED(g_pD2DFactory->CreatePathGeometry(&g_fanBlade)) || FAILED(g_fanBlade->Open(&sink))) return false;
    auto pt = [](float x, float y) { return D2D1::Point2F(x, y); };
    sink->BeginFigure(pt(-1.6f, -2.6f), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddBezier(D2D1::BezierSegment(pt(-5.6f, -5.0f), pt(-5.0f, -11.0f), pt(0.6f, -11.0f)));
    sink->AddBezier(D2D1::BezierSegment(pt(6.0f, -11.0f), pt(6.6f, -6.4f), pt(2.6f, -2.0f)));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    sink->Release();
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
                DiscardDeviceResources();
                g_animating = false;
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
