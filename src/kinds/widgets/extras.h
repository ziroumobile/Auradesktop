#pragma once
#include "../../core/api.h"

namespace dgn::wd {
Json SamplePerf();                     // CPU%, RAM%, GPU% (fast, synchronous)
void SetWeatherCity(const std::string& city);   // "" = locate by network
Json GetWeather(bool force = false);   // cached 15 min, fetched on background thread via WinHTTP
}  // namespace dgn::wd
