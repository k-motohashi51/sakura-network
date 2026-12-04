#include "check_schedule.hpp"
#include <cassert>
#include <cstdio>

namespace {
uint32_t local(unsigned month, unsigned day, unsigned hour, unsigned minute)
{
    rtc::Utc utc{2026, month, day, hour, minute, 0, 0};
    assert(rtc::fromUnix(rtc::toUnix(utc), utc)); // Populate the weekday as the RTC does.
    return schedule::berlinSeconds(utc);
}
unsigned clockMinute(uint32_t local) { return local % 86400 / 60; }
}

int main()
{
    assert(clockMinute(local(3,29,0,59)) == 119);
    assert(clockMinute(local(3,29,1,0)) == 180);
    assert(clockMinute(local(10,25,0,59)) == 179);
    assert(clockMinute(local(10,25,1,0)) == 120);
    assert(local(12,3,23,15) / 86400 == local(12,4,0,0) / 86400);
    unsigned minute;
    assert(schedule::parseMinute("00:15", minute) && minute == 15);
    assert(!schedule::parseMinute("0:15", minute) && !schedule::parseMinute("00:60", minute));
    assert(!schedule::parseMinute("24:00", minute) && !schedule::parseMinute("0x:15", minute));
    schedule::DailyCheck test;
    assert(!test.setToday(local(12,3,23,8), 7));
    assert(test.setToday(local(12,3,23,8), 15));
    assert(!test.due(local(12,3,23,14), false));
    assert(test.due(local(12,3,23,15), false));
    for (unsigned s = 0; s < 60; ++s) assert(!test.due(local(12,3,23,15) + s, false));
    assert(!test.due(local(12,4,6,5), false));
    assert(!test.setToday(local(12,4,6,5), 600));
    assert(!test.due(local(12,5,6,1), false));
    assert(!test.due(local(12,5,6,4), false));
    assert(test.due(local(12,5,6,5), false));
    schedule::DailyCheck summer;
    assert(!summer.due(local(7,1,5,1), false));
    assert(!summer.due(local(7,1,5,5), true));
    assert(summer.due(local(7,1,5,6), false));
    assert(!summer.due(local(7,1,5,6), false));
    schedule::DailyCheck restarted;
    assert(!restarted.due(local(7,1,5,5), false));
    schedule::DailyCheck autumn;
    assert(autumn.setToday(local(10,24,23,0), 150));
    assert(autumn.due(local(10,25,0,30), false));
    assert(!autumn.due(local(10,25,1,30), false));
    puts("Schedule tests passed");
}
