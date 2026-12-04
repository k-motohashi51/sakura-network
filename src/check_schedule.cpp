#include "check_schedule.hpp"
#include <string.h>

namespace schedule {
uint32_t berlinSeconds(const rtc::Utc &utc)
{
    bool summer = utc.month > 3 && utc.month < 10;
    if (utc.month == 3 || utc.month == 10) {
        // March and October both have 31 days. Change at 01:00 UTC on the last Sunday.
        const unsigned lastSunday = 31 - (utc.weekday + 31 - utc.day) % 7;
        const bool afterChange = utc.day > lastSunday || (utc.day == lastSunday && utc.hour >= 1);
        summer = utc.month == 3 ? afterChange : !afterChange;
    }
    return rtc::toUnix(utc) + (summer ? 7200u : 3600u);
}

bool parseMinute(const char *text, unsigned &minute)
{
    if (strlen(text) != 5 || text[2] != ':') return false;
    for (unsigned i = 0; i < 5; ++i) {
        if (i != 2 && (text[i] < '0' || text[i] > '9')) return false;
    }
    const unsigned h = 10 * (text[0] - '0') + (text[1] - '0');
    const unsigned m = 10 * (text[3] - '0') + (text[4] - '0');
    if (h >= 24 || m >= 60) return false;
    minute = h * 60 + m;
    return true;
}

bool DailyCheck::setToday(uint32_t local, unsigned minute)
{
    const uint32_t day = local / 86400u;
    if (day <= lastRunDay || minute >= 1440 || minute <= local % 86400u / 60) return false;
    overrideDay = armedDay = day;
    overrideMinute = minute;
    pendingDay = 0;
    return true;
}

bool DailyCheck::due(uint32_t local, bool busy)
{
    const uint32_t day = local / 86400u;
    const unsigned now = local % 86400u / 60;
    const unsigned target = overrideDay == day ? overrideMinute : defaultMinute;
    if (day <= lastRunDay) return false;
    if (now < target) {
        armedDay = day;
        pendingDay = 0;
    } else if (now == target && armedDay == day) {
        pendingDay = day;
    }
    if (pendingDay != day || busy) return false;
    lastRunDay = day;
    pendingDay = 0;
    return true;
}
}
