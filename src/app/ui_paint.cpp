#include "app/ui_paint.h"

#include "app/ui_fonts.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#include <map>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace wm::paint {
namespace {

using Gdiplus::Color;
using Gdiplus::Graphics;
using Gdiplus::GraphicsPath;
using Gdiplus::PointF;
using Gdiplus::RectF;

constexpr float kPi = 3.14159265358979323846f;

std::mutex g_fontMetricsMutex;

struct FontMetrics {
    float ascentRatio = 0.87f;
    const Gdiplus::FontFamily* family = nullptr;
};

std::unordered_map<const Gdiplus::Font*, FontMetrics> g_fontAscentRatio;

struct GdiTextOp {
    std::wstring text;
    Gdiplus::Color color;
    float deviceX = 0.0f;
    float deviceBaseline = 0.0f;
    float logicalSize = 0.0f;
    bool bold = false;
    bool numberFamily = false;
    HAlign align = HAlign::Left;
};

struct GdiTextPass {
    HDC dc = nullptr;
    float scale = 1.0f;
    std::vector<GdiTextOp> ops;
    // HFONTs stay alive for the whole paint pass, so layout measurements and
    // the final draw use exactly the same font objects.
    std::map<std::tuple<std::wstring, int, int>, HFONT> fonts;
};

GdiTextPass* g_gdiText = nullptr;

HFONT GetGdiFont(GdiTextPass& pass, bool numberFamily, float logicalSize, bool bold) {
    const int px = std::max(1, static_cast<int>(std::lround(logicalSize * pass.scale)));
    const int weight = bold ? FW_BOLD : FW_NORMAL;
    const std::wstring face = numberFamily ? BrandNumberGdiFace() : BrandUiGdiFace();
    const auto key = std::make_tuple(face, px, weight);
    const auto found = pass.fonts.find(key);
    if (found != pass.fonts.end()) {
        return found->second;
    }
    HFONT font = CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, face.c_str());
    pass.fonts.emplace(key, font);
    return font;
}

bool LookupFontMetrics(const Gdiplus::Font& font, FontMetrics& metrics) {
    const std::lock_guard<std::mutex> lock(g_fontMetricsMutex);
    const auto found = g_fontAscentRatio.find(&font);
    if (found == g_fontAscentRatio.end() || found->second.family == nullptr) {
        return false;
    }
    metrics = found->second;
    return true;
}

float Clamp01(double value) {
    if (!std::isfinite(value)) {
        return 0.0f;
    }
    return static_cast<float>(std::clamp(value, 0.0, 1.0));
}

void AddPolyline(GraphicsPath& path, std::initializer_list<PointF> points) {
    bool first = true;
    PointF last{};
    for (const PointF& point : points) {
        if (first) {
            path.StartFigure();
            path.AddLine(point, point);
            last = point;
            first = false;
        } else {
            path.AddLine(last, point);
            last = point;
        }
    }
}

void BuildCurvedStroke(GraphicsPath& path, const std::vector<PointF>& points) {
    if (points.empty()) {
        return;
    }
    path.StartFigure();
    path.AddLine(points[0], points[0]);
    for (std::size_t i = 1; i < points.size(); ++i) {
        const PointF& a = points[i - 1];
        const PointF& b = points[i];
        const float m = (b.X - a.X) * 0.34f;
        path.AddBezier(a, PointF(a.X + m, a.Y), PointF(b.X - m, b.Y), b);
    }
}

void BuildCurvedFill(GraphicsPath& path, const std::vector<PointF>& points, float bottom) {
    if (points.size() < 2) {
        return;
    }
    path.StartFigure();
    for (std::size_t i = 1; i < points.size(); ++i) {
        const PointF& a = points[i - 1];
        const PointF& b = points[i];
        const float m = (b.X - a.X) * 0.34f;
        path.AddBezier(a, PointF(a.X + m, a.Y), PointF(b.X - m, b.Y), b);
    }
    path.AddLine(points.back(), PointF(points.back().X, bottom));
    path.AddLine(PointF(points.back().X, bottom), PointF(points[0].X, bottom));
    path.AddLine(PointF(points[0].X, bottom), points[0]);
    path.CloseFigure();
}

}  // namespace

void AddRoundedRectangle(GraphicsPath& path, float x, float y, float width, float height,
                         float radius) {
    radius = std::min(radius, std::min(width, height) / 2.0f);
    const float diameter = radius * 2.0f;
    if (diameter <= 0.01f) {
        path.AddRectangle(RectF(x, y, width, height));
        return;
    }
    path.AddArc(x, y, diameter, diameter, 180.0f, 90.0f);
    path.AddArc(x + width - diameter, y, diameter, diameter, 270.0f, 90.0f);
    path.AddArc(x + width - diameter, y + height - diameter, diameter, diameter, 0.0f, 90.0f);
    path.AddArc(x, y + height - diameter, diameter, diameter, 90.0f, 90.0f);
    path.CloseFigure();
}

void FillRoundedRect(Graphics& graphics, float x, float y, float width, float height, float radius,
                     const Color& color) {
    if (width <= 0.0f || height <= 0.0f) {
        return;
    }
    GraphicsPath path;
    AddRoundedRectangle(path, x, y, width, height, radius);
    Gdiplus::SolidBrush brush(color);
    graphics.FillPath(&brush, &path);
}

void DrawRoundedOutline(Graphics& graphics, float x, float y, float width, float height,
                        float radius, const Color& color, float thickness) {
    if (width <= 0.0f || height <= 0.0f) {
        return;
    }
    GraphicsPath path;
    AddRoundedRectangle(path, x, y, width, height, radius);
    Gdiplus::Pen pen(color, thickness);
    graphics.DrawPath(&pen, &path);
}

void DrawIcon(Graphics& graphics, Icon icon, float centerX, float centerY, float size,
              const Color& color, float stroke) {
    const float u = size / 24.0f;
    const float x0 = centerX - size / 2.0f;
    const float y0 = centerY - size / 2.0f;
    auto X = [x0, u](float value) { return x0 + value * u; };
    auto Y = [y0, u](float value) { return y0 + value * u; };

    GraphicsPath path;
    int fillDot = 0;
    switch (icon) {
        case Icon::Cpu: {
            AddRoundedRectangle(path, X(5), Y(5), 14 * u, 14 * u, 2.2f * u);
            AddRoundedRectangle(path, X(9), Y(9), 6 * u, 6 * u, 0.8f * u);
            for (const float v : {8.0f, 12.0f, 16.0f}) {
                path.AddLine(X(v), Y(2), X(v), Y(5));
                path.AddLine(X(v), Y(19), X(v), Y(22));
                path.AddLine(X(2), Y(v), X(5), Y(v));
                path.AddLine(X(19), Y(v), X(22), Y(v));
            }
            break;
        }
        case Icon::Ram: {
            AddRoundedRectangle(path, X(2.5f), Y(5.5f), 19 * u, 10 * u, 1.5f * u);
            for (const float v : {5.5f, 9.0f, 15.0f, 18.5f}) {
                path.AddLine(X(v), Y(15.5f), X(v), Y(19));
            }
            for (const float v : {7.0f, 11.0f, 15.0f, 19.0f}) {
                path.AddLine(X(v), Y(8.5f), X(v), Y(12.5f));
            }
            break;
        }
        case Icon::Gpu: {
            AddRoundedRectangle(path, X(2.5f), Y(5), 19 * u, 12 * u, 2.2f * u);
            path.AddEllipse(X(6), Y(8.5f), 5.5f * u, 5.5f * u);
            path.AddEllipse(X(12.5f), Y(8.5f), 5.5f * u, 5.5f * u);
            path.AddLine(X(1.5f), Y(4), X(1.5f), Y(20));
            path.AddLine(X(6), Y(17), X(6), Y(20.5f));
            path.AddLine(X(6), Y(20.5f), X(15), Y(20.5f));
            path.AddLine(X(15), Y(20.5f), X(15), Y(17));
            break;
        }
        case Icon::Wifi: {
            auto addArc = [&](float radius, float arcCenterY, float start, float sweep) {
                path.StartFigure();
                path.AddArc(RectF(X(12 - radius), Y(arcCenterY - radius), 2 * radius * u,
                                  2 * radius * u),
                            start, sweep);
            };
            addArc(16.1f, 20.5f, 229.3f, 81.4f);
            addArc(10.5f, 19.9f, 228.8f, 82.4f);
            addArc(5.0f, 19.45f, 228.7f, 82.6f);
            fillDot = 2;
            break;
        }
        case Icon::Temp: {
            path.AddLine(X(12), Y(6.2f), X(12), Y(16.0f));
            path.AddEllipse(X(8.1f), Y(13.3f), 7.8f * u, 7.8f * u);
            fillDot = 1;
            break;
        }
        case Icon::Up: {
            path.AddLine(X(12), Y(21), X(12), Y(3));
            path.AddLine(X(5), Y(10), X(12), Y(3));
            path.AddLine(X(12), Y(3), X(19), Y(10));
            break;
        }
        case Icon::Down: {
            path.AddLine(X(12), Y(3), X(12), Y(21));
            path.AddLine(X(5), Y(14), X(12), Y(21));
            path.AddLine(X(12), Y(21), X(19), Y(14));
            break;
        }
        case Icon::ArrowRight: {
            path.AddLine(X(9), Y(5), X(16), Y(12));
            path.AddLine(X(16), Y(12), X(9), Y(19));
            break;
        }
        case Icon::Back: {
            path.AddLine(X(21), Y(12), X(3), Y(12));
            path.AddLine(X(11), Y(4), X(3), Y(12));
            path.AddLine(X(3), Y(12), X(11), Y(20));
            break;
        }
        case Icon::ArrowUpChevron: {
            path.AddLine(X(5), Y(15), X(12), Y(8));
            path.AddLine(X(12), Y(8), X(19), Y(15));
            break;
        }
        case Icon::Pulse: {
            path.AddLine(X(1), Y(12), X(6), Y(12));
            path.AddLine(X(6), Y(12), X(9), Y(3));
            path.AddLine(X(9), Y(3), X(14.5f), Y(21));
            path.AddLine(X(14.5f), Y(21), X(17.5f), Y(12));
            path.AddLine(X(17.5f), Y(12), X(23), Y(12));
            break;
        }
        case Icon::Pause: {
            path.AddLine(X(8), Y(5), X(8), Y(19));
            path.AddLine(X(16), Y(5), X(16), Y(19));
            break;
        }
        case Icon::Play: {
            path.AddLine(X(6), Y(4), X(6), Y(20));
            path.AddLine(X(6), Y(20), X(19), Y(12));
            path.AddLine(X(19), Y(12), X(6), Y(4));
            break;
        }
        case Icon::Clock: {
            path.AddEllipse(X(2.5f), Y(2.5f), 19 * u, 19 * u);
            path.AddLine(X(12), Y(6.5f), X(12), Y(12));
            path.AddLine(X(12), Y(12), X(15.5f), Y(14));
            break;
        }
        case Icon::Settings: {
            path.AddEllipse(X(8.55f), Y(8.55f), 6.9f * u, 6.9f * u);
            for (int i = 0; i < 8; ++i) {
                const float angle = static_cast<float>(i) * 2.0f * kPi / 8.0f;
                const float inner = 6.2f;
                const float outer = 9.4f;
                path.AddLine(X(12.0f + std::sin(angle) * inner),
                             Y(12.0f - std::cos(angle) * inner),
                             X(12.0f + std::sin(angle) * outer),
                             Y(12.0f - std::cos(angle) * outer));
            }
            break;
        }
        case Icon::Close: {
            path.AddLine(X(5), Y(5), X(19), Y(19));
            path.AddLine(X(19), Y(5), X(5), Y(19));
            break;
        }
        case Icon::Check: {
            path.AddLine(X(4), Y(12), X(9), Y(17));
            path.AddLine(X(9), Y(17), X(20), Y(6));
            break;
        }
        case Icon::Layers: {
            AddPolyline(path, {PointF(X(12), Y(3.5f)), PointF(X(21), Y(8)),
                               PointF(X(12), Y(12.5f)), PointF(X(3), Y(8)),
                               PointF(X(12), Y(3.5f))});
            path.StartFigure();
            AddPolyline(path, {PointF(X(3.5f), Y(12.5f)), PointF(X(12), Y(16.5f)),
                               PointF(X(20.5f), Y(12.5f))});
            path.StartFigure();
            AddPolyline(path, {PointF(X(3.5f), Y(16.5f)), PointF(X(12), Y(20.5f)),
                               PointF(X(20.5f), Y(16.5f))});
            break;
        }
        case Icon::BrokenLink: {
            path.StartFigure();
            path.AddArc(X(3.0f), Y(7.5f), 8 * u, 9 * u, 110.0f, 170.0f);
            path.StartFigure();
            path.AddArc(X(13.0f), Y(7.5f), 8 * u, 9 * u, 290.0f, 170.0f);
            path.AddLine(X(4), Y(4), X(20), Y(20));
            break;
        }
    }

    Gdiplus::Pen pen(color, std::max(1.0f, stroke * u));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    graphics.DrawPath(&pen, &path);

    Gdiplus::SolidBrush dot(color);
    if (fillDot == 1) {
        graphics.FillEllipse(&dot, X(10.5f), Y(16.1f), 3.0f * u, 3.0f * u);
    } else if (fillDot == 2) {
        graphics.FillEllipse(&dot, X(10.9f), Y(18.2f), 2.2f * u, 2.2f * u);
    }
}

void DrawLogo(Graphics& graphics, float x, float y, float size) {
    GraphicsPath shape;
    AddRoundedRectangle(shape, x, y, size, size, size * 0.27f);
    Gdiplus::LinearGradientBrush background(
        RectF(x, y, size, size), Color(255, 139, 233, 253), Color(255, 137, 108, 208),
        Gdiplus::LinearGradientModeVertical);
    graphics.FillPath(&background, &shape);

    // D2 pulse: light geometric trace on the two-tone tile.
    const float u = size / 24.0f;
    auto X = [x, size, u](float value) { return x + value * u; };
    auto Y = [y, u](float value) { return y + value * u; };
    GraphicsPath pulse;
    const PointF points[] = {PointF(X(4.5f), Y(13.0f)), PointF(X(8.5f), Y(13.0f)),
                             PointF(X(11.2f), Y(6.0f)), PointF(X(14.6f), Y(18.5f)),
                             PointF(X(17.0f), Y(11.0f)), PointF(X(19.6f), Y(11.0f))};
    pulse.AddLines(points, static_cast<INT>(std::size(points)));
    Gdiplus::Pen line(Color(235, 255, 255, 255), std::max(1.3f, 1.8f * u));
    line.SetStartCap(Gdiplus::LineCapRound);
    line.SetEndCap(Gdiplus::LineCapRound);
    line.SetLineJoin(Gdiplus::LineJoinRound);
    graphics.DrawPath(&line, &pulse);
}

float MeasureText(Graphics& graphics, const std::wstring& text, Gdiplus::Font& font) {
    if (text.empty()) {
        return 0.0f;
    }
    if (g_gdiText != nullptr) {
        FontMetrics metrics;
        if (LookupFontMetrics(font, metrics)) {
            const bool numberFamily = metrics.family == &BrandNumberFontFamily();
            const bool bold = (font.GetStyle() & Gdiplus::FontStyleBold) != 0;
            HFONT gdiFont = GetGdiFont(*g_gdiText, numberFamily, font.GetSize(), bold);
            if (gdiFont != nullptr) {
                const HGDIOBJ previous = SelectObject(g_gdiText->dc, gdiFont);
                SIZE extent{};
                const BOOL ok = GetTextExtentPoint32W(
                    g_gdiText->dc, text.c_str(), static_cast<int>(text.size()), &extent);
                SelectObject(g_gdiText->dc, previous);
                if (ok != FALSE) {
                    return static_cast<float>(extent.cx) / g_gdiText->scale;
                }
            }
        }
    }
    Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
    format.SetFormatFlags(format.GetFormatFlags() | Gdiplus::StringFormatFlagsNoWrap |
                          Gdiplus::StringFormatFlagsMeasureTrailingSpaces);
    RectF bounds;
    if (graphics.MeasureString(text.c_str(), static_cast<INT>(text.size()), &font,
                               PointF(0.0f, 0.0f), &format, &bounds) != Gdiplus::Ok) {
        return 0.0f;
    }
    return bounds.Width;
}

void RegisterFontMetrics(const Gdiplus::Font& font, const Gdiplus::FontFamily& family) {
    const INT style = static_cast<INT>(font.GetStyle()) &
                      (Gdiplus::FontStyleBold | Gdiplus::FontStyleItalic |
                       Gdiplus::FontStyleUnderline | Gdiplus::FontStyleStrikeout);
    const int em = static_cast<int>(family.GetEmHeight(style));
    const int ascent = static_cast<int>(family.GetCellAscent(style));
    float ratio = 0.87f;
    if (em > 0 && ascent > 0) {
        ratio = static_cast<float>(ascent) / static_cast<float>(em);
    }
    const std::lock_guard<std::mutex> lock(g_fontMetricsMutex);
    g_fontAscentRatio[&font] = FontMetrics{ratio, &family};
}

float TextAscent(Gdiplus::Font& font) {
    // GDI+ owns the family returned through Font::GetFamily. Wrapping that
    // pointer in a temporary FontFamily releases it when the temporary is
    // destroyed and corrupts the font for its next use. Look up the metric
    // ratio registered when the Font was created instead.
    float ratio = 0.87f;
    {
        const std::lock_guard<std::mutex> lock(g_fontMetricsMutex);
        const auto found = g_fontAscentRatio.find(&font);
        if (found != g_fontAscentRatio.end()) {
            ratio = found->second.ascentRatio;
        }
    }
    return font.GetSize() * ratio;
}

void DrawTextAt(Graphics& graphics, const std::wstring& text, Gdiplus::Font& font,
              const Color& color, float x, float baseline, HAlign align) {
    if (text.empty()) {
        return;
    }
    if (g_gdiText != nullptr) {
        FontMetrics metrics;
        if (LookupFontMetrics(font, metrics)) {
            const auto* family = metrics.family;
            const bool isUi = family == &BrandUiFontFamily();
            const bool isNumber = family == &BrandNumberFontFamily();
            if (isUi || isNumber) {
                Gdiplus::Matrix transform;
                if (graphics.GetTransform(&transform) == Gdiplus::Ok) {
                    PointF point(x, baseline);
                    transform.TransformPoints(&point, 1);
                    GdiTextOp op;
                    op.text = text;
                    op.color = color;
                    op.deviceX = point.X;
                    op.deviceBaseline = point.Y;
                    op.logicalSize = font.GetSize();
                    op.bold = (font.GetStyle() & Gdiplus::FontStyleBold) != 0;
                    op.numberFamily = isNumber;
                    op.align = align;
                    g_gdiText->ops.push_back(std::move(op));
                    return;
                }
            }
        }
    }
    if (align != HAlign::Left) {
        const float width = MeasureText(graphics, text, font);
        x -= align == HAlign::Center ? width / 2.0f : width;
    }
    Gdiplus::SolidBrush brush(color);
    Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
    format.SetFormatFlags(format.GetFormatFlags() | Gdiplus::StringFormatFlagsNoWrap);
    graphics.DrawString(text.c_str(), static_cast<INT>(text.size()), &font,
                        PointF(x, baseline - TextAscent(font)), &format, &brush);
}

void BeginGdiTextPass(HDC dc, float deviceScale) {
    FlushGdiTextPass();
    if (dc == nullptr || deviceScale <= 0.0f) {
        return;
    }
    if (!BrandGdiFontsAvailable()) {
        return;
    }
    auto* pass = new GdiTextPass();
    pass->dc = dc;
    pass->scale = deviceScale;
    if (SaveDC(dc) == 0) {
        delete pass;
        return;
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextAlign(dc, TA_LEFT | TA_BASELINE | TA_NOUPDATECP);
    g_gdiText = pass;
}

void FlushGdiTextPass() {
    GdiTextPass* pass = g_gdiText;
    if (pass == nullptr) {
        return;
    }
    g_gdiText = nullptr;
    HDC dc = pass->dc;
    for (const GdiTextOp& op : pass->ops) {
        HFONT font = GetGdiFont(*pass, op.numberFamily, op.logicalSize, op.bold);
        if (font == nullptr) {
            continue;
        }
        const HGDIOBJ previous = SelectObject(dc, font);
        SetTextColor(dc, RGB(op.color.GetR(), op.color.GetG(), op.color.GetB()));
        SIZE extent{};
        GetTextExtentPoint32W(dc, op.text.c_str(), static_cast<int>(op.text.size()), &extent);
        int x = static_cast<int>(std::lround(op.deviceX));
        if (op.align == HAlign::Center) {
            x -= extent.cx / 2;
        } else if (op.align == HAlign::Right) {
            x -= extent.cx;
        }
        const int y = static_cast<int>(std::lround(op.deviceBaseline));
        ExtTextOutW(dc, x, y, 0, nullptr, op.text.c_str(), static_cast<UINT>(op.text.size()),
                    nullptr);
        SelectObject(dc, previous);
    }
    RestoreDC(dc, -1);
    for (const auto& entry : pass->fonts) {
        if (entry.second != nullptr) {
            DeleteObject(entry.second);
        }
    }
    delete pass;
}

void BeginGdiMaskTextPass(float deviceScale) {
    FlushGdiTextPass();
    if (deviceScale <= 0.0f || !BrandGdiFontsAvailable()) {
        return;
    }
    auto* pass = new GdiTextPass();
    pass->dc = CreateCompatibleDC(nullptr);
    if (pass->dc == nullptr) {
        delete pass;
        return;
    }
    pass->scale = deviceScale;
    SetBkMode(pass->dc, TRANSPARENT);
    SetTextAlign(pass->dc, TA_LEFT | TA_BASELINE | TA_NOUPDATECP);
    g_gdiText = pass;
}

void FlushGdiMaskTextPass(void* premultipliedArgbBits, int width, int height) {
    GdiTextPass* pass = g_gdiText;
    if (pass == nullptr) {
        return;
    }
    g_gdiText = nullptr;
    HDC dc = pass->dc;
    if (premultipliedArgbBits == nullptr || width <= 0 || height <= 0 || dc == nullptr) {
        for (const auto& entry : pass->fonts) {
            if (entry.second != nullptr) {
                DeleteObject(entry.second);
            }
        }
        if (dc != nullptr) {
            DeleteDC(dc);
        }
        delete pass;
        return;
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* maskBits = nullptr;
    HBITMAP mask = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &maskBits, nullptr, 0);
    if (mask != nullptr && maskBits != nullptr) {
        std::memset(maskBits, 0, static_cast<std::size_t>(width) * height * 4);
        const HGDIOBJ previous = SelectObject(dc, mask);
        SetTextColor(dc, RGB(255, 255, 255));
        auto* pixels = static_cast<std::uint32_t*>(premultipliedArgbBits);
        auto* maskPixels = static_cast<const std::uint32_t*>(maskBits);
        for (const GdiTextOp& op : pass->ops) {
            HFONT font = GetGdiFont(*pass, op.numberFamily, op.logicalSize, op.bold);
            if (font == nullptr) {
                continue;
            }
            const HGDIOBJ oldFont = SelectObject(dc, font);
            SIZE extent{};
            GetTextExtentPoint32W(dc, op.text.c_str(), static_cast<int>(op.text.size()),
                                  &extent);
            int x = static_cast<int>(std::lround(op.deviceX));
            if (op.align == HAlign::Center) {
                x -= extent.cx / 2;
            } else if (op.align == HAlign::Right) {
                x -= extent.cx;
            }
            const int y = static_cast<int>(std::lround(op.deviceBaseline));
            // Clear previous glyph coverage, render this run in white on black
            // using ClearType, then treat max(R,G,B) as grayscale coverage.
            PatBlt(dc, 0, 0, width, height, BLACKNESS);
            ExtTextOutW(dc, x, y, 0, nullptr, op.text.c_str(),
                        static_cast<UINT>(op.text.size()), nullptr);
            GdiFlush();
            const int left = std::max(0, x - 4);
            const int right = std::min(width, x + static_cast<int>(extent.cx) + 4);
            const int top = std::max(0, y - static_cast<int>(extent.cy) - 2);
            const int bottom = std::min(height, y + static_cast<int>(extent.cy) + 2);
            const unsigned sr = op.color.GetR();
            const unsigned sg = op.color.GetG();
            const unsigned sb = op.color.GetB();
            for (int py = top; py < bottom; ++py) {
                for (int px = left; px < right; ++px) {
                    const std::uint32_t m = maskPixels[py * width + px];
                    const unsigned r = m & 0xFFu;
                    const unsigned g = (m >> 8) & 0xFFu;
                    const unsigned b = (m >> 16) & 0xFFu;
                    const unsigned coverage = std::max(r, std::max(g, b));
                    if (coverage == 0) {
                        continue;
                    }
                    std::uint32_t& dest = pixels[py * width + px];
                    const unsigned dR = (dest >> 16) & 0xFFu;
                    const unsigned dG = (dest >> 8) & 0xFFu;
                    const unsigned dB = dest & 0xFFu;
                    const unsigned dA = (dest >> 24) & 0xFFu;
                    const unsigned inverse = 255u - coverage;
                    const unsigned outR = (sr * coverage + dR * inverse + 127u) / 255u;
                    const unsigned outG = (sg * coverage + dG * inverse + 127u) / 255u;
                    const unsigned outB = (sb * coverage + dB * inverse + 127u) / 255u;
                    const unsigned outA = std::min(255u, coverage + (dA * inverse + 127u) / 255u);
                    dest = (outA << 24) | (outR << 16) | (outG << 8) | outB;
                }
            }
            SelectObject(dc, oldFont);
        }
        SelectObject(dc, previous);
    }
    if (mask != nullptr) {
        DeleteObject(mask);
    }
    DeleteDC(dc);
    for (const auto& entry : pass->fonts) {
        if (entry.second != nullptr) {
            DeleteObject(entry.second);
        }
    }
    delete pass;
}

std::wstring Ellipsize(Graphics& graphics, const std::wstring& text, Gdiplus::Font& font,
                       float maxWidth) {
    if (text.empty() || maxWidth <= 0.0f || MeasureText(graphics, text, font) <= maxWidth) {
        return text;
    }
    std::size_t low = 0;
    std::size_t high = text.size();
    while (low < high) {
        const std::size_t middle = (low + high + 1) / 2;
        const std::wstring candidate = text.substr(0, middle) + L"…";
        if (MeasureText(graphics, candidate, font) <= maxWidth) {
            low = middle;
        } else {
            high = middle - 1;
        }
    }
    return low == 0 ? std::wstring(L"…") : text.substr(0, low) + L"…";
}

void DrawSparkline(Graphics& graphics, const std::vector<HistoryReading>& series, const RectF& area,
                   double windowSeconds, double maxValue, const Color& color,
                   const Color& gridColor, bool grid, float thickness, bool endDot,
                   double gapSeconds) {
    if (area.Width <= 0.0f || area.Height <= 0.0f) {
        return;
    }
    if (grid) {
        Gdiplus::Pen gridPen(WithAlpha(gridColor, 72), 0.65f);
        gridPen.SetDashPattern(std::array<float, 2>{2.0f, 3.0f}.data(), 2);
        for (const float fraction : {0.25f, 0.50f, 0.75f}) {
            const float y = area.Y + area.Height * fraction;
            graphics.DrawLine(&gridPen, area.X, y, area.X + area.Width, y);
        }
    }
    const double window = std::max(0.001, windowSeconds);
    const double scaleMaximum = maxValue > 1e-9 ? maxValue : 100.0;

    struct Run {
        std::vector<PointF> points;
        double newestAge = 0.0;
    };
    std::vector<Run> runs;
    Run current;
    double previousAge = 0.0;
    bool havePrevious = false;
    for (const HistoryReading& reading : series) {
        if (reading.ageSeconds < -1e-6 || reading.ageSeconds > window + 1e-6) {
            continue;
        }
        const bool valid = reading.value && std::isfinite(*reading.value);
        const bool gap = havePrevious && (previousAge - reading.ageSeconds) > gapSeconds;
        if (!valid || gap) {
            if (!current.points.empty()) {
                runs.push_back(std::move(current));
                current = Run{};
            }
            havePrevious = valid;
            previousAge = reading.ageSeconds;
            if (!valid) {
                continue;
            }
        }
        const float x = area.X + area.Width *
                                      static_cast<float>(1.0 - std::clamp(reading.ageSeconds / window,
                                                                          0.0, 1.0));
        const float normalized = Clamp01(*reading.value / scaleMaximum);
        const float y = area.Y + area.Height * (1.0f - normalized);
        current.points.emplace_back(x, y);
        current.newestAge = reading.ageSeconds;
        havePrevious = true;
        previousAge = reading.ageSeconds;
    }
    if (!current.points.empty()) {
        runs.push_back(std::move(current));
    }

    const float bottom = area.Y + area.Height;
    for (const Run& run : runs) {
        if (run.points.size() < 2) {
            Gdiplus::SolidBrush dot(WithAlpha(color, 210));
            graphics.FillEllipse(&dot, run.points[0].X - thickness, run.points[0].Y - thickness,
                                 thickness * 2.0f, thickness * 2.0f);
            continue;
        }
        float minY = bottom;
        for (const PointF& point : run.points) {
            minY = std::min(minY, point.Y);
        }
        GraphicsPath fillPath;
        BuildCurvedFill(fillPath, run.points, bottom);
        const float gradientTop = std::min(minY, bottom - 0.5f);
        Gdiplus::LinearGradientBrush fillBrush(
            RectF(area.X, gradientTop, area.Width, std::max(1.0f, bottom - gradientTop)),
            WithAlpha(color, 92), WithAlpha(color, 1), Gdiplus::LinearGradientModeVertical);
        graphics.FillPath(&fillBrush, &fillPath);

        GraphicsPath strokePath;
        BuildCurvedStroke(strokePath, run.points);
        Gdiplus::Pen pen(color, thickness);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        graphics.DrawPath(&pen, &strokePath);
    }

    if (endDot && !runs.empty() && !series.empty() && series.back().value &&
        runs.back().newestAge <= 1e-6) {
        const PointF point = runs.back().points.back();
        Gdiplus::SolidBrush halo(WithAlpha(color, 41));
        graphics.FillEllipse(&halo, point.X - 5.7f, point.Y - 5.7f, 11.4f, 11.4f);
        Gdiplus::SolidBrush core(color);
        graphics.FillEllipse(&core, point.X - 2.7f, point.Y - 2.7f, 5.4f, 5.4f);
    }
}

}  // namespace wm::paint
