#include "ui/ui_paint.h"

#include "ui/ui_fonts.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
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
    bool clipped = false;
    RECT clipRect{};
};

struct GdiTextPass {
    HDC dc = nullptr;
    float scale = 1.0f;
    bool isMask = false;
    // HFONTs are owned by a process-level cache so layout measurement and
    // drawing share font objects without per-frame CreateFont/DeleteObject.
    std::vector<GdiTextOp> ops;
};

GdiTextPass* g_gdiText = nullptr;
bool g_gdiTextClipSet = false;
RECT g_gdiTextClip{};

struct GdiFontCache {
    std::mutex mutex;
    std::map<std::tuple<std::wstring, int, int>, HFONT> fonts;
    ~GdiFontCache() {
        for (const auto& entry : fonts) {
            if (entry.second != nullptr) {
                DeleteObject(entry.second);
            }
        }
    }
};

GdiFontCache& FontCache() {
    static GdiFontCache cache;
    return cache;
}

// Single cleanup path for both device and mask passes. Device DCs are borrowed
// and restored via SaveDC/RestoreDC; mask DCs come from the shared process-level
// mask surface and are never deleted or RestoreDC'd per pass. Fonts live in the
// process cache and are not deleted here.
void DestroyGdiPass(GdiTextPass* pass) {
    if (pass == nullptr) {
        return;
    }
    if (pass->dc != nullptr) {
        if (!pass->isMask) {
            RestoreDC(pass->dc, -1);
        }
        pass->dc = nullptr;
    }
    delete pass;
}

struct MaskSurface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    void* bits = nullptr;
    HGDIOBJ defaultBitmap = nullptr;
    int width = 0;
    int height = 0;

    MaskSurface() {
        dc = CreateCompatibleDC(nullptr);
        if (dc != nullptr) {
            SetBkMode(dc, TRANSPARENT);
            SetTextAlign(dc, TA_LEFT | TA_BASELINE | TA_NOUPDATECP);
        }
    }

    ~MaskSurface() {
        if (dc != nullptr && defaultBitmap != nullptr) {
            SelectObject(dc, defaultBitmap);
        }
        if (bitmap != nullptr) {
            DeleteObject(bitmap);
        }
        if (dc != nullptr) {
            DeleteDC(dc);
        }
    }

    bool EnsureSize(int w, int h) {
        if (dc == nullptr) {
            return false;
        }
        if (bitmap != nullptr && width == w && height == h) {
            return true;
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* newBits = nullptr;
        HBITMAP newBitmap =
            CreateDIBSection(dc, &info, DIB_RGB_COLORS, &newBits, nullptr, 0);
        if (newBitmap == nullptr || newBits == nullptr) {
            if (newBitmap != nullptr) {
                DeleteObject(newBitmap);
            }
            return false;
        }
        const HGDIOBJ previous = SelectObject(dc, newBitmap);
        if (defaultBitmap == nullptr) {
            defaultBitmap = previous;
        }
        if (bitmap != nullptr) {
            DeleteObject(bitmap);
        }
        bitmap = newBitmap;
        bits = newBits;
        width = w;
        height = h;
        return true;
    }
};

MaskSurface& GetMaskSurface() {
    static MaskSurface surface;
    return surface;
}

HFONT GetGdiFont(GdiTextPass& pass, bool numberFamily, float logicalSize, bool bold) {
    const int px = std::max(1, static_cast<int>(std::lround(logicalSize * pass.scale)));
    const int weight = bold ? FW_BOLD : FW_NORMAL;
    const std::wstring face = numberFamily ? BrandNumberGdiFace() : BrandUiGdiFace();
    const auto key = std::make_tuple(face, px, weight);
    GdiFontCache& cache = FontCache();
    const std::lock_guard<std::mutex> lock(cache.mutex);
    const auto found = cache.fonts.find(key);
    if (found != cache.fonts.end()) {
        return found->second;
    }
    HFONT font = CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, face.c_str());
    cache.fonts.emplace(key, font);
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

const wchar_t* SvgIconPath(Icon icon) {
    switch (icon) {
        case Icon::Cpu:
            return L"M7 5h10q2 0 2 2v10q0 2-2 2H7q-2 0-2-2V7q0-2 2-2ZM9 9h6v6H9ZM8 2v3m4-3v3m4-3v3M8 19v3m4-3v3m4-3v3M2 8h3m-3 4h3m-3 4h3m14-8h3m-3 4h3m-3 4h3";
        case Icon::Ram:
            return L"M3 5.5h18q1 0 1 1v10H2v-10q0-1 1-1ZM5 16.5v3m3.5-3v3m7-3v3m3.5-3v3M6 9v4m4-4v4m4-4v4m4-4v4";
        case Icon::Gpu:
            return L"M1.5 4v14m0-12h19q1 0 1 1v9q0 1-1 1h-19M6 17v2.5h9V17M9.8 11.5a2.55 2.55 0 1 1-5.1 0 2.55 2.55 0 1 1 5.1 0ZM18.4 11.5a2.55 2.55 0 1 1-5.1 0 2.55 2.55 0 1 1 5.1 0Z";
        case Icon::Wifi:
            return L"M1.5 8.3a16.1 16.1 0 0 1 21 0M5.1 12a10.5 10.5 0 0 1 13.8 0m-10.2 3.7a5 5 0 0 1 6.6 0M12 19.3v.3";
        case Icon::Temp:
            return L"M9 13.2V5a3 3 0 0 1 6 0v8.2a5 5 0 1 1-6 0ZM12 8.5v9m-1 0a1 1 0 1 0 2 0 1 1 0 1 0-2 0";
        case Icon::Up:
            return L"M12 21V3m-7 7 7-7 7 7";
        case Icon::Down:
            return L"M12 3v18m-7-7 7 7 7-7";
        case Icon::ArrowRight:
            return L"m9 5 7 7-7 7";
        case Icon::Back:
            return L"M21 12H3m8-8-8 8 8 8";
        case Icon::ArrowUpChevron:
            return L"m5 15 7-7 7 7";
        case Icon::Pulse:
            return L"M1 12h5l3-9 5.5 18 3-9H23";
        case Icon::Pause:
            return L"M8 5v14m8-14v14";
        case Icon::Play:
            return L"M6 4v16l13-8Z";
        case Icon::Clock:
            return L"M21.5 12a9.5 9.5 0 1 1-19 0 9.5 9.5 0 1 1 19 0ZM12 6.5V12l3.5 2";
        case Icon::Settings:
            return L"M10 2h4l.75 2.55 2 .96 2.45-.73 2 3.44-1.85 1.86v3.84l1.85 1.86-2 3.44-2.45-.73-2 .96L14 22h-4l-.75-2.55-2-.96-2.45.73-2-3.44 1.85-1.86v-3.84L2.8 8.22l2-3.44 2.45.73 2-.96ZM15.45 12a3.45 3.45 0 1 1-6.9 0 3.45 3.45 0 1 1 6.9 0";
        case Icon::Close:
            return L"M5 5l14 14m0-14L5 19";
        case Icon::Check:
            return L"M4 12l5 5L20 6";
        default:
            return nullptr;
    }
}

struct SvgPathScanner {
    const wchar_t* p = nullptr;

    void SkipSeparators() {
        while (*p == L' ' || *p == L'\t' || *p == L'\r' || *p == L'\n' || *p == L',') {
            ++p;
        }
    }

    bool ReadNumber(float& value) {
        SkipSeparators();
        const wchar_t ch = *p;
        if (!(ch == L'+' || ch == L'-' || ch == L'.' ||
              std::iswdigit(static_cast<wint_t>(ch)) != 0)) {
            return false;
        }
        wchar_t* end = nullptr;
        const double parsed = wcstod(p, &end);
        if (end == p) {
            return false;
        }
        value = static_cast<float>(parsed);
        p = end;
        return true;
    }
};

void AppendSvgArc(GraphicsPath& path, const PointF& from, float rxValue, float ryValue,
                  float rotationDegrees, bool largeArc, bool sweep, const PointF& to) {
    constexpr double kPiValue = 3.14159265358979323846;
    if (from.X == to.X && from.Y == to.Y) {
        return;
    }
    double rx = std::fabs(static_cast<double>(rxValue));
    double ry = std::fabs(static_cast<double>(ryValue));
    if (rx < 1e-9 || ry < 1e-9) {
        path.AddLine(from, to);
        return;
    }
    const double phi = static_cast<double>(rotationDegrees) * kPiValue / 180.0;
    const double cphi = std::cos(phi);
    const double sphi = std::sin(phi);
    const double dx = (static_cast<double>(from.X) - to.X) * 0.5;
    const double dy = (static_cast<double>(from.Y) - to.Y) * 0.5;
    const double xp = cphi * dx + sphi * dy;
    const double yp = -sphi * dx + cphi * dy;
    const double lambda = xp * xp / (rx * rx) + yp * yp / (ry * ry);
    if (lambda > 1.0) {
        const double scale = std::sqrt(lambda);
        rx *= scale;
        ry *= scale;
    }
    const double rx2 = rx * rx;
    const double ry2 = ry * ry;
    const double numerator = rx2 * ry2 - rx2 * yp * yp - ry2 * xp * xp;
    const double denominator = rx2 * yp * yp + ry2 * xp * xp;
    double coefficient = denominator > 0.0 ? std::sqrt(std::max(0.0, numerator / denominator)) : 0.0;
    if (largeArc == sweep) {
        coefficient = -coefficient;
    }
    const double cxp = coefficient * rx * yp / ry;
    const double cyp = -coefficient * ry * xp / rx;
    const double cx = cphi * cxp - sphi * cyp + (static_cast<double>(from.X) + to.X) * 0.5;
    const double cy = sphi * cxp + cphi * cyp + (static_cast<double>(from.Y) + to.Y) * 0.5;
    const double theta1 = std::atan2((yp - cyp) / ry, (xp - cxp) / rx);
    const double theta2 = std::atan2((-yp - cyp) / ry, (-xp - cxp) / rx);
    double delta = theta2 - theta1;
    if (sweep && delta < 0.0) {
        delta += 2.0 * kPiValue;
    } else if (!sweep && delta > 0.0) {
        delta -= 2.0 * kPiValue;
    }
    const int steps = std::max(4, static_cast<int>(std::ceil(std::fabs(delta) / (kPiValue / 36.0))));
    PointF previous = from;
    for (int i = 1; i <= steps; ++i) {
        const double t = theta1 + delta * static_cast<double>(i) / steps;
        const double px = cx + cphi * rx * std::cos(t) - sphi * ry * std::sin(t);
        const double py = cy + sphi * rx * std::cos(t) + cphi * ry * std::sin(t);
        const PointF point(static_cast<float>(px), static_cast<float>(py));
        path.AddLine(previous, point);
        previous = point;
    }
}

void BuildSvgIconPath(GraphicsPath& path, const wchar_t* data) {
    SvgPathScanner scanner{data};
    wchar_t command = 0;
    PointF current{};
    PointF subpath{};
    for (;;) {
        scanner.SkipSeparators();
        if (*scanner.p == L'\0') {
            break;
        }
        if (std::iswalpha(static_cast<wint_t>(*scanner.p)) != 0) {
            command = *scanner.p++;
        } else if (command == 0) {
            break;
        }
        const wchar_t lower = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(command)));
        const bool relative = command >= L'a' && command <= L'z';
        if (lower == L'z') {
            path.CloseFigure();
            current = subpath;
            command = 0;
            continue;
        }
        if (lower == L'm') {
            float x = 0.0f;
            float y = 0.0f;
            if (!scanner.ReadNumber(x) || !scanner.ReadNumber(y)) {
                break;
            }
            const PointF next = relative ? PointF(current.X + x, current.Y + y) : PointF(x, y);
            path.StartFigure();
            path.AddLine(next, next);
            current = next;
            subpath = next;
            command = relative ? L'l' : L'L';
        } else if (lower == L'l') {
            float x = 0.0f;
            float y = 0.0f;
            if (!scanner.ReadNumber(x) || !scanner.ReadNumber(y)) {
                break;
            }
            const PointF next = relative ? PointF(current.X + x, current.Y + y) : PointF(x, y);
            path.AddLine(current, next);
            current = next;
        } else if (lower == L'h') {
            float x = 0.0f;
            if (!scanner.ReadNumber(x)) {
                break;
            }
            const PointF next(relative ? current.X + x : x, current.Y);
            path.AddLine(current, next);
            current = next;
        } else if (lower == L'v') {
            float y = 0.0f;
            if (!scanner.ReadNumber(y)) {
                break;
            }
            const PointF next(current.X, relative ? current.Y + y : y);
            path.AddLine(current, next);
            current = next;
        } else if (lower == L'q') {
            float x1 = 0.0f;
            float y1 = 0.0f;
            float x2 = 0.0f;
            float y2 = 0.0f;
            if (!scanner.ReadNumber(x1) || !scanner.ReadNumber(y1) ||
                !scanner.ReadNumber(x2) || !scanner.ReadNumber(y2)) {
                break;
            }
            const PointF control1 = relative ? PointF(current.X + x1, current.Y + y1) : PointF(x1, y1);
            const PointF control2 = relative ? PointF(current.X + x2, current.Y + y2) : PointF(x2, y2);
            path.AddBezier(current, control1, control2, control2);
            current = control2;
        } else if (lower == L'a') {
            float rx = 0.0f;
            float ry = 0.0f;
            float rotation = 0.0f;
            float largeArc = 0.0f;
            float sweep = 0.0f;
            float x = 0.0f;
            float y = 0.0f;
            if (!scanner.ReadNumber(rx) || !scanner.ReadNumber(ry) ||
                !scanner.ReadNumber(rotation) || !scanner.ReadNumber(largeArc) ||
                !scanner.ReadNumber(sweep) || !scanner.ReadNumber(x) ||
                !scanner.ReadNumber(y)) {
                break;
            }
            const PointF next = relative ? PointF(current.X + x, current.Y + y) : PointF(x, y);
            AppendSvgArc(path, current, rx, ry, rotation, largeArc != 0.0f, sweep != 0.0f, next);
            current = next;
        } else {
            break;
        }
    }
}

void DrawIcon(Graphics& graphics, Icon icon, float centerX, float centerY, float size,
              const Color& color, float stroke) {
    const float u = size / 24.0f;
    GraphicsPath path;
    if (const wchar_t* data = SvgIconPath(icon)) {
        BuildSvgIconPath(path, data);
    } else if (icon == Icon::BrokenLink) {
        path.StartFigure();
        path.AddArc(3.0f, 7.5f, 8.0f, 9.0f, 110.0f, 170.0f);
        path.StartFigure();
        path.AddArc(13.0f, 7.5f, 8.0f, 9.0f, 290.0f, 170.0f);
        path.StartFigure();
        path.AddLine(PointF(4.0f, 4.0f), PointF(20.0f, 20.0f));
    } else {
        path.StartFigure();
        path.AddLine(12.0f, 3.5f, 21.0f, 8.0f);
        path.AddLine(21.0f, 8.0f, 12.0f, 12.5f);
        path.AddLine(12.0f, 12.5f, 3.0f, 8.0f);
        path.AddLine(3.0f, 8.0f, 12.0f, 3.5f);
        path.StartFigure();
        path.AddLine(3.5f, 12.5f, 12.0f, 16.5f);
        path.AddLine(12.0f, 16.5f, 20.5f, 12.5f);
        path.StartFigure();
        path.AddLine(3.5f, 16.5f, 12.0f, 20.5f);
        path.AddLine(12.0f, 20.5f, 20.5f, 16.5f);
    }
    const Gdiplus::GraphicsState state = graphics.Save();
    graphics.TranslateTransform(centerX - size / 2.0f, centerY - size / 2.0f);
    graphics.ScaleTransform(u, u);
    Gdiplus::Pen pen(color, std::max(0.6f, stroke));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    graphics.DrawPath(&pen, &path);
    graphics.Restore(state);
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
                    op.clipped = g_gdiTextClipSet;
                    op.clipRect = g_gdiTextClip;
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
    CancelGdiTextPass();
    g_gdiTextClipSet = false;
    if (dc == nullptr || deviceScale <= 0.0f) {
        return;
    }
    if (!BrandGdiFontsAvailable()) {
        return;
    }
    auto* pass = new GdiTextPass();
    pass->dc = dc;
    pass->isMask = false;
    pass->scale = deviceScale;
    if (SaveDC(dc) == 0) {
        delete pass;
        return;
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextAlign(dc, TA_LEFT | TA_BASELINE | TA_NOUPDATECP);
    g_gdiText = pass;
}

void SetGdiTextClip(const RECT* deviceClip) {
    if (deviceClip == nullptr) {
        g_gdiTextClipSet = false;
        return;
    }
    g_gdiTextClip = *deviceClip;
    g_gdiTextClipSet = true;
}

void ClearGdiTextPass() {
    if (g_gdiText != nullptr) {
        g_gdiText->ops.clear();
    }
}

void CancelGdiTextPass() {
    GdiTextPass* pass = g_gdiText;
    if (pass == nullptr) {
        return;
    }
    g_gdiText = nullptr;
    DestroyGdiPass(pass);
}

void FlushGdiTextPass() {
    GdiTextPass* pass = g_gdiText;
    if (pass == nullptr) {
        return;
    }
    g_gdiText = nullptr;
    if (pass->isMask) {
        // A mask pass handed to the wrong flush function is cleaned up without
        // running device rendering (which would RestoreDC an unsaved DC).
        DestroyGdiPass(pass);
        return;
    }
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
        RECT clip = op.clipRect;
        ExtTextOutW(dc, x, y, op.clipped ? ETO_CLIPPED : 0,
                    op.clipped ? &clip : nullptr, op.text.c_str(),
                    static_cast<UINT>(op.text.size()), nullptr);
        SelectObject(dc, previous);
    }
    DestroyGdiPass(pass);
}

void BeginGdiMaskTextPass(float deviceScale) {
    CancelGdiTextPass();
    g_gdiTextClipSet = false;
    if (deviceScale <= 0.0f || !BrandGdiFontsAvailable()) {
        return;
    }
    MaskSurface& surface = GetMaskSurface();
    if (surface.dc == nullptr) {
        return;
    }
    auto* pass = new GdiTextPass();
    pass->dc = surface.dc;
    pass->isMask = true;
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
    MaskSurface& surface = GetMaskSurface();
    if (!pass->isMask || premultipliedArgbBits == nullptr || width <= 0 || height <= 0 ||
        pass->dc == nullptr || !surface.EnsureSize(width, height)) {
        DestroyGdiPass(pass);
        return;
    }
    HDC dc = surface.dc;
    std::memset(surface.bits, 0, static_cast<std::size_t>(width) * height * 4);
    SetTextColor(dc, RGB(255, 255, 255));
    auto* pixels = static_cast<std::uint32_t*>(premultipliedArgbBits);
    auto* maskPixels = static_cast<const std::uint32_t*>(surface.bits);
    try {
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
            const int left = std::max(0, x - 4);
            const int right = std::min(width, x + static_cast<int>(extent.cx) + 4);
            const int top = std::max(0, y - static_cast<int>(extent.cy) - 2);
            const int bottom = std::min(height, y + static_cast<int>(extent.cy) + 2);
            if (left >= right || top >= bottom) {
                SelectObject(dc, oldFont);
                continue;
            }
            // Clear only the glyph bounding box read below, then render in
            // white on black using ClearType and composite max(R,G,B) coverage.
            PatBlt(dc, left, top, right - left, bottom - top, BLACKNESS);
            ExtTextOutW(dc, x, y, 0, nullptr, op.text.c_str(),
                        static_cast<UINT>(op.text.size()), nullptr);
            GdiFlush();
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
    } catch (...) {
        // Fonts are restored per operation; finish pass cleanup below.
    }
    DestroyGdiPass(pass);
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
