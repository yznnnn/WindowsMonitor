#include "core/interface_metric.h"

#include <limits>

namespace wm {
namespace {

bool IsSpace(wchar_t ch) noexcept {
    return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
}

bool IsDigit(wchar_t ch) noexcept {
    return ch >= L'0' && ch <= L'9';
}

}  // namespace

InterfaceMetricInput ParseInterfaceMetricInput(std::wstring_view text) noexcept {
    InterfaceMetricInput result;
    while (!text.empty() && IsSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && IsSpace(text.back())) {
        text.remove_suffix(1);
    }
    if (text.empty()) {
        result.error = InterfaceMetricInputError::Empty;
        return result;
    }

    std::uint64_t value = 0;
    for (const wchar_t ch : text) {
        if (!IsDigit(ch)) {
            result.error = InterfaceMetricInputError::NotDigits;
            return result;
        }
        // Stop before overflow, even though the normal UI limits the input to
        // four digits. ParseInterfaceMetricInput is also used by tests/tools.
        if (value > (std::numeric_limits<std::uint64_t>::max() - 9) / 10) {
            result.error = InterfaceMetricInputError::OutOfRange;
            return result;
        }
        value = value * 10 + static_cast<std::uint64_t>(ch - L'0');
    }
    if (value < kMinInterfaceMetric || value > kMaxInterfaceMetric) {
        result.error = InterfaceMetricInputError::OutOfRange;
        return result;
    }
    result.valid = true;
    result.value = static_cast<std::uint32_t>(value);
    result.error = InterfaceMetricInputError::None;
    return result;
}

std::wstring FormatInterfaceMetric(const InterfaceMetric& metric) {
    if (!metric.valid) {
        return L"不可用";
    }
    return std::wstring(metric.automatic ? L"自动 " : L"手动 ") +
           std::to_wstring(metric.value);
}

}  // namespace wm
