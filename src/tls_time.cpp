#include <time.h>
#include "mbedtls/platform_util.h"
#include "rtc_clock.hpp"
#include <Arduino.h>

extern "C" int64_t sakura_tls_time(int64_t *out)
{
    rtc::Utc utc;
    const int64_t t = rtc::read(utc) == rtc::Status::ok ? int64_t(rtc::toUnix(utc)) : -1;
    if (out) *out = t;
    return t;
}

extern "C" struct tm *mbedtls_platform_gmtime_r(const mbedtls_time_t *t, struct tm *out)
{
    rtc::Utc utc;
    if (*t < 0 || *t > UINT32_MAX || !rtc::fromUnix(static_cast<uint32_t>(*t), utc)) return nullptr;
    *out = {};
    out->tm_year = utc.year - 1900;
    out->tm_mon = utc.month - 1;
    out->tm_mday = utc.day;
    out->tm_hour = utc.hour;
    out->tm_min = utc.minute;
    out->tm_sec = utc.second;
    out->tm_wday = utc.weekday;
    rtc::Utc jan1{utc.year, 1, 1, 0, 0, 0, 0};
    out->tm_yday = (static_cast<uint32_t>(*t) - rtc::toUnix(jan1)) / 86400u;
    return out;
}

extern "C" mbedtls_ms_time_t mbedtls_ms_time()
{
    static uint32_t previous;
    static mbedtls_ms_time_t elapsed;
    const uint32_t now = millis();
    elapsed += uint32_t(now - previous);
    previous = now;
    return elapsed;
}
