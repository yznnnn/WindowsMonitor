#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <cmath>

// D2 / Dracula. Opaque ARGB for GDI+ Color. Use ToColorRef for GDI.
namespace wm::dracula {
using Argb = std::uint32_t;
constexpr Argb ToColorRef(Argb c) noexcept {
    return ((c & 0xffu) << 16) | (c & 0xff00u) | ((c >> 16) & 0xffu);
}
inline constexpr Argb kBg = 0xFF282A36u;
inline constexpr Argb kCard = 0xFF323442u;
inline constexpr Argb kRule = 0xFF44475Au;
inline constexpr Argb kOutline = 0xFF55596Fu;
inline constexpr Argb kWhite = 0xFFF8F8F2u;
inline constexpr Argb kMid = 0xFFD0D2E2u;
inline constexpr Argb kMuted = 0xFFACB1CCu;
inline constexpr Argb kCpu = 0xFF8BE9FDu;
inline constexpr Argb kRam = 0xFFFF79C6u;
inline constexpr Argb kGpu = 0xFFBD93F9u;
inline constexpr Argb kIgpu = 0xFFBD93F9u;
inline constexpr Argb kDown = 0xFF8BE9FDu;
inline constexpr Argb kUp = 0xFFBD93F9u;
inline constexpr Argb kHot = 0xFFFFB86Cu;
inline constexpr Argb kSoft = 0xFF44475Au;
inline constexpr Argb kAccent = 0xFF8BE9FDu;
inline constexpr Argb kBrand = 0xFF8BE9FDu;
inline constexpr Argb kFocus = 0xFFBD93F9u;
inline constexpr Argb kLive = 0xFF50FA7Bu;
inline constexpr std::array<Argb, 4> kTemperature { 0xFF50FA7Bu, 0xFFF1FA8Cu, 0xFFFFB86Cu, 0xFFFF777Bu };

// Supply a matching device and sensor limit. No universal fallback.
inline Argb Temperature(std::optional<double> reading,
                        std::optional<double> limit) noexcept {
    if (!reading || !limit || !std::isfinite(*reading) ||
        !std::isfinite(*limit) || *limit <= 0.0) return kMid;
    const double gap = *limit - *reading;
    return kTemperature[gap <= 5.0 ? 3 : gap <= 15.0 ? 2 : gap <= 30.0 ? 1 : 0];
}
} // namespace wm::dracula
