#pragma once

#include "BlueWhitePalette.hpp"
#include "DraculaPalette.hpp"
#include "core/thermal.h"

#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <array>
#include <cstdint>

namespace wm {

// Runtime palette used by the native GDI+ renderer. The values come directly
// from the design delivery's DraculaPalette.hpp / BlueWhitePalette.hpp so the
// app and the design tokens cannot drift apart.
struct Palette {
    Gdiplus::Color bg;
    Gdiplus::Color card;
    Gdiplus::Color rule;
    Gdiplus::Color outline;
    Gdiplus::Color white;
    Gdiplus::Color mid;
    Gdiplus::Color muted;
    Gdiplus::Color cpu;
    Gdiplus::Color ram;
    Gdiplus::Color gpu;
    Gdiplus::Color igpu;
    Gdiplus::Color down;
    Gdiplus::Color up;
    Gdiplus::Color hot;
    Gdiplus::Color soft;
    Gdiplus::Color accent;
    Gdiplus::Color brand;
    Gdiplus::Color focus;
    Gdiplus::Color live;
    std::array<Gdiplus::Color, 4> temperature;
};

inline Gdiplus::Color WithAlpha(const Gdiplus::Color& color, int alpha) {
    return Gdiplus::Color(static_cast<BYTE>(std::clamp(alpha, 0, 255)), color.GetR(),
                          color.GetG(), color.GetB());
}

inline Palette MakePalette(bool light) {
    Palette p;
    if (light) {
        namespace t = wm::bluewhite;
        p.bg = Gdiplus::Color(t::kBg);
        p.card = Gdiplus::Color(t::kCard);
        p.rule = Gdiplus::Color(t::kRule);
        p.outline = Gdiplus::Color(t::kOutline);
        p.white = Gdiplus::Color(t::kWhite);
        p.mid = Gdiplus::Color(t::kMid);
        p.muted = Gdiplus::Color(t::kMuted);
        p.cpu = Gdiplus::Color(t::kCpu);
        p.ram = Gdiplus::Color(t::kRam);
        p.gpu = Gdiplus::Color(t::kGpu);
        p.igpu = Gdiplus::Color(t::kIgpu);
        p.down = Gdiplus::Color(t::kDown);
        p.up = Gdiplus::Color(t::kUp);
        p.hot = Gdiplus::Color(t::kHot);
        p.soft = Gdiplus::Color(t::kSoft);
        p.accent = Gdiplus::Color(t::kAccent);
        p.brand = Gdiplus::Color(t::kBrand);
        p.focus = Gdiplus::Color(t::kFocus);
        p.live = Gdiplus::Color(t::kLive);
        for (std::size_t i = 0; i < p.temperature.size(); ++i) {
            p.temperature[i] = Gdiplus::Color(t::kTemperature[i]);
        }
    } else {
        namespace t = wm::dracula;
        p.bg = Gdiplus::Color(t::kBg);
        p.card = Gdiplus::Color(t::kCard);
        p.rule = Gdiplus::Color(t::kRule);
        p.outline = Gdiplus::Color(t::kOutline);
        p.white = Gdiplus::Color(t::kWhite);
        p.mid = Gdiplus::Color(t::kMid);
        p.muted = Gdiplus::Color(t::kMuted);
        p.cpu = Gdiplus::Color(t::kCpu);
        p.ram = Gdiplus::Color(t::kRam);
        p.gpu = Gdiplus::Color(t::kGpu);
        p.igpu = Gdiplus::Color(t::kIgpu);
        p.down = Gdiplus::Color(t::kDown);
        p.up = Gdiplus::Color(t::kUp);
        p.hot = Gdiplus::Color(t::kHot);
        p.soft = Gdiplus::Color(t::kSoft);
        p.accent = Gdiplus::Color(t::kAccent);
        p.brand = Gdiplus::Color(t::kBrand);
        p.focus = Gdiplus::Color(t::kFocus);
        p.live = Gdiplus::Color(t::kLive);
        for (std::size_t i = 0; i < p.temperature.size(); ++i) {
            p.temperature[i] = Gdiplus::Color(t::kTemperature[i]);
        }
    }
    return p;
}

inline Gdiplus::Color ThermalColor(const Palette& palette, ThermalBand band) {
    switch (band) {
        case ThermalBand::Sufficient:
            return palette.temperature[0];
        case ThermalBand::Moderate:
            return palette.temperature[1];
        case ThermalBand::NearLimit:
            return palette.temperature[2];
        case ThermalBand::Critical:
            return palette.temperature[3];
        case ThermalBand::NoLimit:
            return palette.mid;
        case ThermalBand::NoReading:
        default:
            return palette.muted;
    }
}

}  // namespace wm
