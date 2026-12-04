#pragma once

#include "rtc_clock.hpp"
#include <stddef.h>

namespace sntp {
using Cookie = uint8_t[8];
constexpr size_t packetSize = 48;
size_t writeRequest(uint8_t *data, size_t capacity, const Cookie &cookie);
enum class Reply { ignore, unavailable, time };
Reply readReply(const uint8_t *data, size_t size, const Cookie &cookie, rtc::Utc &utc);
} // namespace sntp
