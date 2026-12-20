#pragma once

#include "app/theme.h"
#include "core/history.h"

#include <objidl.h>
#include <gdiplus.h>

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
