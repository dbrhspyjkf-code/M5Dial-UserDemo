/**
 * @file weather_client.h
 * @brief Direct public-network weather client (modeled on cardputerzero
 * oneapp): resolves exit-IP coordinates via ip-api.com (cached 30 min,
 * falling back to Shenzhen) and fetches live temperature / humidity /
 * WMO weather code directly from api.open-meteo.com.
 */
#pragma once
#include <string>

namespace WEATHER_CLIENT
{
    struct WeatherInfo
    {
        bool ok = false;
        std::string city;           /* "深圳" */
        std::string temp_c;         /* "27.0" */
        std::string feels_like_c;   /* "29.0" */
        std::string humidity;       /* "62" (%), no unit in payload */
        std::string condition;      /* "多云" (Chinese, mapped from WMO code) */
        std::string condition_code; /* "cloudy" (machine code) */
    };

    /**
     * @brief Fetch current weather directly from Open-Meteo using IP-based
     * geolocation (cached 30 min, fallback Shenzhen). Returns ok=false on failure.
     */
    WeatherInfo get_weather();
}
