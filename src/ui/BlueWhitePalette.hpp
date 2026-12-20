#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <cmath>

// D2 / BlueWhite. Opaque ARGB for GDI+ Color. Use ToColorRef for GDI.
namespace wm::bluewhite {
using Argb = std::uint32_t;
constexpr Argb ToColorRef(Argb c) noexcept {
    return ((c & 0xffu) << 16) | (c & 0xff00u) | ((c >> 16) & 0xffu);
}
inline constexpr Argb kBg = 0xFFEDF2F9u;
inline constexpr Argb kCard = 0xFFFCFDFFu;
inline constexpr Argb kRule = 0xFFDAE2EFu;
inline constexpr Argb kOutline = 0xFFF9FCFFu;
inline constexpr Argb kWhite = 0xFF111F32u;
inline constexpr Argb kMid = 0xFF42566Eu;
inline constexpr Argb kMuted = 0xFF536781u;
inline constexpr Argb kCpu = 0xFF008565u;
inline constexpr Argb kRam = 0xFF1473D6u;
inline constexpr Argb kGpu = 0xFF7649D6u;
inline constexpr Argb kIgpu = 0xFF7649D6u;
inline constexpr Argb kDown = 0xFF126FC8u;
inline constexpr Argb kUp = 0xFF008160u;
inline constexpr Argb kHot = 0xFFB65503u;
inline constexpr Argb kSoft = 0xFFDFEAF8u;
inline constexpr Argb kAccent = 0xFF146BC0u;
inline constexpr Argb kBrand = 0xFF8BE9FDu;
inline constexpr Argb kFocus = 0xFF2174BEu;
inline constexpr Argb kLive = 0xFF008565u;
inline constexpr std::array<Argb, 4> kTemperature { 0xFF007457u, 0xFF885900u, 0xFFAE4300u, 0xFFBF1536u };

// Supply a matching device and sensor limit. No universal fallback.
inline Argb Temperature(std::optional<double> reading,
                        std::optional<double> limit) noexcept {
    if (!reading || !limit || !std::isfinite(*reading) ||
        !std::isfinite(*limit) || *limit <= 0.0) return kMid;
    const double gap = *limit - *reading;
    return kTemperature[gap <= 5.0 ? 3 : gap <= 15.0 ? 2 : gap <= 30.0 ? 1 : 0];
}
} // namespace wm::bluewhite
