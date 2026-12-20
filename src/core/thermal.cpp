#include "core/thermal.h"

#include <cmath>
#include <cwctype>

namespace wm {

ThermalBand ClassifyThermal(std::optional<double> readingC,
                            std::optional<double> referenceLimitC) {
    if (!readingC || !std::isfinite(*readingC)) {
        return ThermalBand::NoReading;
    }
    if (!referenceLimitC || !std::isfinite(*referenceLimitC) || *referenceLimitC <= 0.0) {
        return ThermalBand::NoLimit;
    }
    const double headroom = *referenceLimitC - *readingC;
    if (headroom <= 5.0) {
        return ThermalBand::Critical;
    }
    if (headroom <= 15.0) {
        return ThermalBand::NearLimit;
    }
    if (headroom <= 30.0) {
        return ThermalBand::Moderate;
    }
    return ThermalBand::Sufficient;
}

const wchar_t* ThermalBandDescription(ThermalBand band) {
    switch (band) {
        case ThermalBand::Sufficient:
            return L"余量充足";
        case ThermalBand::Moderate:
            return L"中等余量";
        case ThermalBand::NearLimit:
            return L"接近上限";
        case ThermalBand::Critical:
            return L"距上限 ≤ 5°C";
        case ThermalBand::NoLimit:
            return L"无参考上限";
        case ThermalBand::NoReading:
        default:
            return L"无温度读数";
    }
}

std::optional<double> CpuReferenceTemperatureC(const std::wstring& cpuName) {
    std::wstring key;
    key.reserve(cpuName.size());
    for (const wchar_t ch : cpuName) {
        if (std::iswalnum(static_cast<wint_t>(ch)) != 0) {
            key.push_back(static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch))));
        }
    }
    if (key.empty()) {
        return std::nullopt;
    }

    struct KnownCpu {
        const wchar_t* model;
        double limitC;
    };
    // Limits below are taken from the corresponding product specification.
    // Do not add a model here based on a guess or a similar CPU SKU.
    static constexpr KnownCpu kKnown[] = {
        {L"i913900hx", 100.0},  // Intel Core i9-13900HX, Tjunction 100 C.
    };
    for (const KnownCpu& entry : kKnown) {
        if (key.find(entry.model) != std::wstring::npos) {
            return entry.limitC;
        }
    }
    return std::nullopt;
}

}  // namespace wm
