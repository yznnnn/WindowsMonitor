#pragma once

#include "core/format.h"
#include "core/hardware_types.h"
#include "core/view_model.h"
#include "ui/flyout_render.h"
#include "ui/theme.h"
#include "ui/ui_fonts.h"
#include "ui/ui_paint.h"

#include <string>
#include <vector>

namespace wm {

using Gdiplus::Color;
using Gdiplus::Font;
using Gdiplus::FontFamily;
using Gdiplus::FontStyleBold;
using Gdiplus::FontStyleRegular;
using Gdiplus::Graphics;
using Gdiplus::GraphicsState;
using Gdiplus::PointF;
using Gdiplus::RectF;
using Gdiplus::SolidBrush;
using Gdiplus::UnitPixel;

// One set of GDI+ fonts is built per paint. Sizes and weights follow the D2
// type scale from tokens.json / Preview.html. The Graphics transform handles
// per-monitor DPI, so these always remain logical pixels (DIP).
struct UiFonts {
    UiFonts()
        : uiFamily(&BrandUiFontFamily()),
          numberFamily(&BrandNumberFontFamily()),
          brand(numberFamily, 18.0f, FontStyleBold, UnitPixel),
          pageTitle(uiFamily, 17.0f, FontStyleBold, UnitPixel),
          status(uiFamily, 12.0f, FontStyleRegular, UnitPixel),
          cardTitle(uiFamily, 15.0f, FontStyleBold, UnitPixel),
          gpuTitle(uiFamily, 14.5f, FontStyleBold, UnitPixel),
          netTitle(uiFamily, 14.5f, FontStyleBold, UnitPixel),
          model(uiFamily, 12.5f, FontStyleRegular, UnitPixel),
          badge(uiFamily, 11.0f, FontStyleRegular, UnitPixel),
          hero(numberFamily, 34.0f, FontStyleBold, UnitPixel),
          heroUnit(numberFamily, 19.0f, FontStyleRegular, UnitPixel),
          gpuValue(numberFamily, 28.0f, FontStyleBold, UnitPixel),
          gpuUnit(numberFamily, 15.68f, FontStyleRegular, UnitPixel),
          netValue(numberFamily, 22.0f, FontStyleBold, UnitPixel),
          netUnit(numberFamily, 12.0f, FontStyleRegular, UnitPixel),
          temperature(numberFamily, 13.0f, FontStyleBold, UnitPixel),
          fieldLabel(uiFamily, 11.5f, FontStyleRegular, UnitPixel),
          fieldValue(numberFamily, 15.0f, FontStyleBold, UnitPixel),
          fieldSuffix(numberFamily, 12.5f, FontStyleRegular, UnitPixel),
          footer(uiFamily, 11.5f, FontStyleRegular, UnitPixel),
          footerBold(uiFamily, 11.5f, FontStyleBold, UnitPixel),
          sectionTitle(uiFamily, 13.0f, FontStyleBold, UnitPixel),
          sectionTail(uiFamily, 12.0f, FontStyleRegular, UnitPixel),
          graphTitle(uiFamily, 14.0f, FontStyleBold, UnitPixel),
          graphStat(numberFamily, 19.0f, FontStyleBold, UnitPixel),
          scale(numberFamily, 10.5f, FontStyleRegular, UnitPixel),
          info(uiFamily, 13.0f, FontStyleRegular, UnitPixel),
          coreIndex(numberFamily, 11.0f, FontStyleRegular, UnitPixel),
          settingsTitle(uiFamily, 14.0f, FontStyleBold, UnitPixel),
          option(uiFamily, 13.0f, FontStyleRegular, UnitPixel),
          optionBold(uiFamily, 13.0f, FontStyleBold, UnitPixel),
          selfTitle(uiFamily, 14.0f, FontStyleRegular, UnitPixel),
          selfBrand(numberFamily, 17.0f, FontStyleBold, UnitPixel),
          selfVersion(uiFamily, 13.0f, FontStyleRegular, UnitPixel),
          small(uiFamily, 11.5f, FontStyleRegular, UnitPixel),
          note(uiFamily, 11.0f, FontStyleRegular, UnitPixel) {
        paint::RegisterFontMetrics(brand, *numberFamily);
        paint::RegisterFontMetrics(pageTitle, *uiFamily);
        paint::RegisterFontMetrics(status, *uiFamily);
        paint::RegisterFontMetrics(cardTitle, *uiFamily);
        paint::RegisterFontMetrics(gpuTitle, *uiFamily);
        paint::RegisterFontMetrics(netTitle, *uiFamily);
        paint::RegisterFontMetrics(model, *uiFamily);
        paint::RegisterFontMetrics(badge, *uiFamily);
        paint::RegisterFontMetrics(hero, *numberFamily);
        paint::RegisterFontMetrics(heroUnit, *numberFamily);
        paint::RegisterFontMetrics(gpuValue, *numberFamily);
        paint::RegisterFontMetrics(gpuUnit, *numberFamily);
        paint::RegisterFontMetrics(netValue, *numberFamily);
        paint::RegisterFontMetrics(netUnit, *numberFamily);
        paint::RegisterFontMetrics(temperature, *numberFamily);
        paint::RegisterFontMetrics(fieldLabel, *uiFamily);
        paint::RegisterFontMetrics(fieldValue, *numberFamily);
        paint::RegisterFontMetrics(fieldSuffix, *numberFamily);
        paint::RegisterFontMetrics(footer, *uiFamily);
        paint::RegisterFontMetrics(footerBold, *uiFamily);
        paint::RegisterFontMetrics(sectionTitle, *uiFamily);
        paint::RegisterFontMetrics(sectionTail, *uiFamily);
        paint::RegisterFontMetrics(graphTitle, *uiFamily);
        paint::RegisterFontMetrics(graphStat, *numberFamily);
        paint::RegisterFontMetrics(scale, *numberFamily);
        paint::RegisterFontMetrics(info, *uiFamily);
        paint::RegisterFontMetrics(coreIndex, *numberFamily);
        paint::RegisterFontMetrics(settingsTitle, *uiFamily);
        paint::RegisterFontMetrics(option, *uiFamily);
        paint::RegisterFontMetrics(optionBold, *uiFamily);
        paint::RegisterFontMetrics(selfTitle, *uiFamily);
        paint::RegisterFontMetrics(selfBrand, *numberFamily);
        paint::RegisterFontMetrics(selfVersion, *uiFamily);
        paint::RegisterFontMetrics(small, *uiFamily);
        paint::RegisterFontMetrics(note, *uiFamily);
    }

    const FontFamily* uiFamily;
    const FontFamily* numberFamily;
    Font brand;
    Font pageTitle;
    Font status;
    Font cardTitle;
    Font gpuTitle;
    Font netTitle;
    Font model;
    Font badge;
    Font hero;
    Font heroUnit;
    Font gpuValue;
    Font gpuUnit;
    Font netValue;
    Font netUnit;
    Font temperature;
    Font fieldLabel;
    Font fieldValue;
    Font fieldSuffix;
    Font footer;
    Font footerBold;
    Font sectionTitle;
    Font sectionTail;
    Font graphTitle;
    Font graphStat;
    Font scale;
    Font info;
    Font coreIndex;
    Font settingsTitle;
    Font option;
    Font optionBold;
    Font selfTitle;
    Font selfBrand;
    Font selfVersion;
    Font small;
    Font note;
};

struct RenderContext {
    Graphics& g;
    UiFonts& fonts;
    const Palette& p;
    const Snapshot& snap;
    const SampleHistory& history;
    const UiSettings& settings;
    const HardwareInfo* hardware = nullptr;
    const VntSnapshot* vnt = nullptr;
    bool paused = false;
    bool light = true;
    int detailGpu = 0;
    std::size_t gpuRowSlots = 1;
    std::vector<FlyoutHitTarget>& hits;
    double gapSeconds = 2.5;
    float contentScroll = 0.0f;
    float panelHeight = kDetailMaxHeight;
    const VntProfileEditorState* vntEditor = nullptr;
};

struct InfoRow {
    std::wstring name;
    std::wstring value;
    Color color;
};

void AddHit(RenderContext& c, float left, float top, float right, float bottom, int command,
            int value = 0);
void DrawCard(RenderContext& c, float x, float y, float width, float height);
void DrawSeparator(Graphics& g, float x1, float y1, float x2, float y2, const Color& color);
std::wstring JoinStrings(const std::vector<std::wstring>& values, const wchar_t* separator);
std::wstring ThermalDetailText(const ThermalState& state);
std::wstring PercentStat(bool valid, double value, int decimals);
void DrawInfoRows(RenderContext& c, float y, const std::vector<InfoRow>& rows, float rowHeight);
void DrawSection(RenderContext& c, float y, const std::wstring& title, const std::wstring& tail);
void DrawGraphCard(RenderContext& c, float x, float y, float width, float height,
                   const std::wstring& label, const std::wstring& stat, const Color& statColor,
                   const std::vector<HistoryReading>& series, double maxValue,
                   const std::wstring& maxLabel);

void DrawVntCard(RenderContext& c, float top);
void DrawCpuDetail(RenderContext& c);
void DrawRamDetail(RenderContext& c);
void DrawGpuDetail(RenderContext& c);
void DrawNetworkDetail(RenderContext& c);
void DrawVntDetail(RenderContext& c);
void DrawSelfDetail(RenderContext& c);
void DrawSettingsDetail(RenderContext& c);

// Shared VNT status presentation helpers (flyout_render.cpp).
const wchar_t* VntPhaseText(VntPhase phase);
Gdiplus::Color VntPhaseColor(const Palette& p, VntPhase phase);
std::wstring FormatVntInfoLine(const VntEntry& entry);
Gdiplus::Color VntInfoColor(const Palette& p, const VntEntry& entry);

// VNT main-page card measurement.
float VntMainCardHeight(const VntSnapshot* vnt);
// VNT detail-page content bottom (for scroll range and panel height).
float VntDetailContentBottom(const VntSnapshot* vnt);

// In-flyout VNT profile editor overlay (drawn instead of the page when active).
void DrawVntProfileEditor(Graphics& graphics, UiFonts& fonts, const Palette& p,
                          const VntProfileEditorState& editor,
                          std::vector<FlyoutHitTarget>& hits, float panelHeight);

}  // namespace wm
