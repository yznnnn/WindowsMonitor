#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace wm {

// The Windows advanced TCP/IP dialog accepts interface metrics in this range.
// Larger values written by other tools are still displayed as read-only truth.
inline constexpr std::uint32_t kMinInterfaceMetric = 1;
inline constexpr std::uint32_t kMaxInterfaceMetric = 9999;

struct InterfaceMetric {
    bool valid = false;
    bool automatic = false;
    std::uint32_t value = 0;
};

enum class InterfaceMetricInputError {
    None,
    Empty,
    NotDigits,
    OutOfRange,
};

struct InterfaceMetricInput {
    bool valid = false;
    std::uint32_t value = 0;
    InterfaceMetricInputError error = InterfaceMetricInputError::Empty;
};

// Parses the text entered for a manual interface metric. Whitespace around the
// number is ignored; signs, decimals and other separators are not accepted.
InterfaceMetricInput ParseInterfaceMetricInput(std::wstring_view text) noexcept;

// Human-readable value for an interface's IPv4 or IPv6 metric row.
std::wstring FormatInterfaceMetric(const InterfaceMetric& metric);

}  // namespace wm
