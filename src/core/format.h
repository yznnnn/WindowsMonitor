#pragma once

#include <cstdint>
#include <string>

namespace wm {

// Pure value formatting shared by the app/UI layers. Keeping it here makes
// the display rules reusable without depending on Win32 or GDI.
std::wstring FormatBytes(std::uint64_t bytes, int decimals = 1);
std::wstring FormatByteRate(double bytesPerSecond);
std::wstring FormatFixed(double value, int decimals);

// Splits "12.3 MB/s" into its numeric and unit parts for typography that
// draws the two parts with different fonts. A string without a space is
// returned entirely as the number.
void SplitValueUnit(const std::wstring& text, std::wstring& number, std::wstring& unit);

}  // namespace wm
