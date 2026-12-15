#pragma once
#include <cmath>
#include <cstdint>

//Pure arithmetic shared by contract actions and native property tests.
namespace works_security {
constexpr uint32_t percent_scale = 10000;
inline bool percentage_units(double percent, uint32_t& units) {
    if (!std::isfinite(percent) || percent < 0 || percent > 100) return false;
    const double scaled = percent * 100.0;
    const double rounded = std::round(scaled);
    if (std::fabs(scaled - rounded) > 0.0000001) return false;
    units = static_cast<uint32_t>(rounded);
    return true;
}
inline bool meets(int64_t part, int64_t whole, uint32_t basis_points) {
    return part >= 0 && whole > 0 && basis_points <= percent_scale &&
        static_cast<__int128>(part) * percent_scale >=
        static_cast<__int128>(whole) * basis_points;
}
}
