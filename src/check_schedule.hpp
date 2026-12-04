#pragma once

#include "rtc_clock.hpp"

namespace schedule {
// Seconds on the Berlin wall clock, for computing the local date and minute only.
uint32_t berlinSeconds(const rtc::Utc &utc);
bool parseMinute(const char *text, unsigned &minute);

class DailyCheck {
public:
    static constexpr unsigned defaultMinute = 7 * 60 + 5;
    bool setToday(uint32_t local, unsigned minute);
    bool due(uint32_t local, bool busy);
private:
    uint32_t overrideDay = 0, armedDay = 0, pendingDay = 0, lastRunDay = 0;
    unsigned overrideMinute = 0;
};
}
