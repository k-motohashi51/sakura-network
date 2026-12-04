#pragma once

#include <stdint.h>

namespace rtc {
struct Utc {
    unsigned year, month, day, hour, minute, second, weekday; // Sunday = 0
};

// The RX63N stores two year digits. This firmware uses the century 2000–2099.
bool fromUnix(const char *decimal, Utc &utc);
bool fromUnix(uint32_t seconds, Utc &utc);
uint32_t toUnix(const Utc &utc); // utc must be a validated RTC reading.
bool valid(const Utc &utc);
enum class Status { ok, unset, hardwareError };
void begin();
Status read(Utc &utc);
bool set(const Utc &utc);
} // namespace rtc
