#pragma once

#include <optional>
#include <string>

namespace wm {

// Four product display bands based on the headroom between a sensor reading
// and that device's reference limit. They are presentation policy, not a
// hardware-protection or fault-diagnosis decision.
enum class ThermalBand {
    NoReading,   // no valid sensor value
    NoLimit,     // valid reading, but no trustworthy reference limit
    Sufficient,  // headroom > 30 C
    Moderate,    // 15 < headroom <= 30 C
    NearLimit,   // 5 < headroom <= 15 C
    Critical,    // headroom <= 5 C
};

// Threshold ties fall into the hotter band.
ThermalBand ClassifyThermal(std::optional<double> readingC,
                            std::optional<double> referenceLimitC);
const wchar_t* ThermalBandDescription(ThermalBand band);

// Returns a reference limit only for models whose limit is known from the
// device specification. Unknown models intentionally return nullopt: the UI
// then shows a neutral reading instead of inventing a universal limit.
std::optional<double> CpuReferenceTemperatureC(const std::wstring& cpuName);

}  // namespace wm
