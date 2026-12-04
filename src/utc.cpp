#include "rtc_clock.hpp"

namespace {
constexpr uint32_t firstEpoch = 946684800u; // 2000-01-01 00:00:00 UTC
constexpr uint32_t lastEpoch = 4102444799u; // 2099-12-31 23:59:59 UTC

unsigned daysInMonth(unsigned year, unsigned month)
{
    static const unsigned lengths[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    return lengths[month - 1] + (month == 2 && year % 4 == 0);
}
}

bool rtc::fromUnix(const char *decimal, Utc &utc)
{
    uint32_t seconds = 0;
    for (; *decimal; ++decimal) {
        if (*decimal < '0' || *decimal > '9') return false;
        const unsigned digit = *decimal - '0';
        if (seconds > (lastEpoch - digit) / 10u) return false;
        seconds = seconds * 10u + digit;
    }
    return fromUnix(seconds, utc);
}

bool rtc::fromUnix(uint32_t seconds, Utc &utc)
{
    if (seconds < firstEpoch || seconds > lastEpoch) return false;
    const uint32_t elapsed = seconds - firstEpoch;
    unsigned days = elapsed / 86400u;
    Utc date{2000, 1, 1, elapsed / 3600u % 24, elapsed / 60u % 60, elapsed % 60,
             (days + 6u) % 7u}; // 2000-01-01 was Saturday.
    while (days >= 365u + (date.year % 4 == 0)) {
        days -= 365u + (date.year % 4 == 0);
        ++date.year;
    }
    while (days >= daysInMonth(date.year, date.month)) {
        days -= daysInMonth(date.year, date.month);
        ++date.month;
    }
    date.day += days;
    utc = date;
    return true;
}

bool rtc::valid(const Utc &utc)
{
    if (utc.year < 2000 || utc.year > 2099 || utc.month < 1 || utc.month > 12 ||
        utc.day < 1 || utc.day > daysInMonth(utc.year, utc.month) ||
        utc.hour >= 24 || utc.minute >= 60 || utc.second >= 60) return false;
    const unsigned days = (toUnix(utc) - firstEpoch) / 86400u;
    return utc.weekday == (days + 6u) % 7u;
}

uint32_t rtc::toUnix(const Utc &utc)
{
    const unsigned years = utc.year - 2000;
    unsigned days = 365u * years + (years + 3u) / 4u + utc.day - 1u;
    for (unsigned m = 1; m < utc.month; ++m) days += daysInMonth(utc.year, m);
    return firstEpoch + days * 86400u + utc.hour * 3600u + utc.minute * 60u + utc.second;
}
