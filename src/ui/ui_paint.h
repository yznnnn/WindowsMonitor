#pragma once

#include "ui/theme.h"
#include "core/history.h"

#include <objidl.h>
#include <gdiplus.h>
#include <windows.h>

#include <string>
#include <vector>

namespace wm::paint {

enum class Icon {
    Cpu,
    Ram,
    Gpu,
    Wifi,
    Temp,
    Up,
    Down,
    ArrowRight,
    Back,
    ArrowUpChevron,
    Pulse,
    Pause,
    Play,
    Clock,
    Settings,
    Close,
    Check,
    Layers,
    BrokenLink,
};

enum class HAlign {
    Left,
    Center,
    Right,
};

void AddRoundedRectangle(Gdiplus::GraphicsPath& path, float x, float y, float width, float height,
                         float radius);
void FillRoundedRect(Gdiplus::Graphics& graphics, float x, float y, float width, float height,
                     float radius, const Gdiplus::Color& color);
void DrawRoundedOutline(Gdiplus::Graphics& graphics, float x, float y, float width, float height,
                        float radius, const Gdiplus::Color& color, float thickness = 1.0f);

void DrawIcon(Gdiplus::Graphics& graphics, Icon icon, float centerX, float centerY, float size,
              const Gdiplus::Color& color, float stroke = 1.85f);
void DrawLogo(Gdiplus::Graphics& graphics, float x, float y, float size);

// Text is positioned by its baseline (the SVG baseline used by the design's
// Preview.html). The ascent comes from the actual font family metrics so
// Segoe UI and Microsoft YaHei UI both sit on the intended line.
float MeasureText(Gdiplus::Graphics& graphics, const std::wstring& text, Gdiplus::Font& font);
// Records the family's cell-ascent ratio for this Font object. DrawTextAt uses
// the cache because calling Font::GetFamily into a temporary FontFamily wrong-
// owns the native family on Windows and breaks later DrawString calls.
void RegisterFontMetrics(const Gdiplus::Font& font, const Gdiplus::FontFamily& family);
float TextAscent(Gdiplus::Font& font);
void DrawTextAt(Gdiplus::Graphics& graphics, const std::wstring& text, Gdiplus::Font& font,
              const Gdiplus::Color& color, float x, float baseline,
              HAlign align = HAlign::Left);

// The opaque flyout uses native GDI ClearType instead of GDI+ DrawString: the
// GDI+ path applies only grayscale-style, unhinted anti-aliasing at the
// non-integer DPI scale, which makes the embedded fonts look thin and fuzzy.
// While this pass is active DrawTextAt records text operations; Flush draws
// them onto the supplied device DC with the embedded private fonts. The
// transparent taskbar keeps using the GDI+ path because ClearType requires an
// opaque background.
void BeginGdiTextPass(HDC dc, float deviceScale);
void FlushGdiTextPass();
// Ends whichever pass (device or mask) is currently active and discards its
// queued operations without drawing them. Safe to call from RAII scope guards
// on early-return or exception paths; a no-op when no pass is active.
void CancelGdiTextPass();
// Drops text queued in the current pass without ending it. Used when an
// in-flyout overlay replaces the page: the opaque GDI+ layer is painted after
// the underlying page, but queued native text is not drawn until flush.
void ClearGdiTextPass();
// Restricts subsequently recorded GDI text operations to a device-space clip
// rectangle (pass nullptr to remove the restriction). GDI+ clips do not apply
// to text, which is drawn later on the device DC, so scrolling views must set
// this too.
void SetGdiTextClip(const RECT* deviceClip);

// Transparent taskbar variant: ClearType glyphs are rendered into a grayscale
// coverage mask, then composited into the premultiplied ARGB DIB. This gets
// ClearType's hinted glyph shapes without colour fringes on an arbitrary
// transparent background. Pass the same bits/flags used for the layered DIB.
void BeginGdiMaskTextPass(float deviceScale);
void FlushGdiMaskTextPass(void* premultipliedArgbBits, int width, int height);
std::wstring Ellipsize(Gdiplus::Graphics& graphics, const std::wstring& text,
                       Gdiplus::Font& font, float maxWidth);

// Draws the filled trend line and its stroke over the supplied area. The x
// coordinate is computed from each reading's timestamp, so 1 s and 2 s
// sampling cadences share the same time window. Nullopt entries and gaps
// longer than gapSeconds break the path instead of being connected or zeroed.
void DrawSparkline(Gdiplus::Graphics& graphics, const std::vector<HistoryReading>& series,
                   const Gdiplus::RectF& area, double windowSeconds, double maxValue,
                   const Gdiplus::Color& color, const Gdiplus::Color& gridColor, bool grid,
                   float thickness, bool endDot, double gapSeconds);

}  // namespace wm::paint
