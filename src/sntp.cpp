#include "sntp.hpp"
#include "ipv4_udp.hpp"
#include <string.h>

namespace sntp {
size_t writeRequest(uint8_t *data, size_t capacity, const Cookie &cookie)
{
    if (capacity < packetSize) return 0;
    memset(data, 0, packetSize);
    data[0] = 0x23; // Version 4, client mode.
    memcpy(data + 40, cookie, sizeof cookie);
    return packetSize;
}

Reply readReply(const uint8_t *data, size_t size, const Cookie &cookie, rtc::Utc &utc)
{
    if (size < packetSize || (data[0] & 7) != 4 || memcmp(data + 24, cookie, sizeof cookie))
        return Reply::ignore;
    const unsigned version = (data[0] >> 3) & 7;
    if (version != 3 && version != 4) return Reply::ignore;
    if ((data[0] >> 6) == 3 || !data[1] || data[1] >= 16) return Reply::unavailable;
    const uint8_t zero[8]{};
    if (!memcmp(data + 32, zero, 8) || !memcmp(data + 40, zero, 8)) return Reply::unavailable;

    // Unsigned subtraction unfolds the 2036 NTP rollover into Unix seconds.
    // The RTC range ends in 2099, before the next rollover.
    const uint32_t seconds = wire::read32(data + 40) - 2208988800u;
    rtc::Utc date;
    if (!rtc::fromUnix(seconds, date) || date.year < 2026) return Reply::unavailable;
    utc = date;
    return Reply::time;
}
} // namespace sntp
