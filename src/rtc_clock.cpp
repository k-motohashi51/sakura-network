#include <Arduino.h>
#include "rtc_clock.hpp"
#include "arduino/rx63n/iodefine.h"

namespace {
bool ready, timeSet;
constexpr unsigned standardDrive = 6;

template <class Predicate>
bool waitFor(Predicate completed)
{
    const uint32_t start = millis();
    do {
        if (completed()) return true;
    } while (uint32_t(millis() - start) < 100);
    return false;
}

uint8_t bcd(unsigned value) { return ((value / 10) << 4) | (value % 10); }
unsigned decimal(uint8_t raw)
{
    if ((raw & 15) > 9 || (raw >> 4) > 9) return 100;
    return (raw >> 4) * 10 + (raw & 15);
}

bool readCalendar(rtc::Utc &utc)
{
    // Reject a sample straddling a carry (including midnight or year rollover).
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        const uint8_t second = RTC0.RSECCNT.BYTE;
        rtc::Utc date{2000u + decimal(uint8_t(RTC0.RYRCNT.WORD)), decimal(RTC0.RMONCNT.BYTE),
                      decimal(RTC0.RDAYCNT.BYTE), decimal(RTC0.RHRCNT.BYTE & 0x3f),
                      decimal(RTC0.RMINCNT.BYTE), decimal(second), RTC0.RWKCNT.BYTE};
        if (RTC0.RSECCNT.BYTE == second && rtc::valid(date)) {
            utc = date;
            return true;
        }
    }
    return false;
}

bool startSubClock()
{
    // Renesas TN-RX*-A052A/E, pattern B: only the RTC uses the sub-clock.
    RTC0.RCR4.BIT.RCKSEL = 0;
    if (!waitFor([] { return !RTC0.RCR4.BIT.RCKSEL; })) return false;
    const uint16_t protection = SYSTEM.PRCR.WORD & 0x0b;
    SYSTEM.PRCR.WORD = 0xa501 | protection;
    SYSTEM.SOSCCR.BYTE = 1;
    const bool stopped = waitFor([] { return SYSTEM.SOSCCR.BIT.SOSTP; });
    SYSTEM.PRCR.WORD = 0xa500 | protection;
    if (!stopped) return false;
    RTC0.RCR3.BIT.RTCEN = 0;
    if (!waitFor([] { return !RTC0.RCR3.BIT.RTCEN; })) return false;
    delayMicroseconds(200); // At least five periods of 32.768 kHz.
    RTC0.RCR3.BYTE = standardDrive << 1;
    if (!waitFor([] { return RTC0.RCR3.BIT.RTCDV == standardDrive; })) return false;
    RTC0.RCR3.BIT.RTCEN = 1;
    if (!waitFor([] { return RTC0.RCR3.BIT.RTCEN; })) return false;
    delay(3000); // Crystal stabilization at first startup, before accepting commands.
    return true;
}

bool stopCounter()
{
    RTC0.RCR2.BIT.START = 0;
    return waitFor([] { return !RTC0.RCR2.BIT.START; });
}

bool ticking()
{
    const uint8_t first = RTC0.R64CNT.BYTE;
    return waitFor([first] { return RTC0.R64CNT.BYTE != first; });
}
} // namespace

void rtc::begin()
{
    const bool configured = !RTC0.RCR4.BIT.RCKSEL && RTC0.RCR3.BIT.RTCEN &&
                            RTC0.RCR3.BIT.RTCDV == standardDrive;
    Utc date;
    if (configured && SYSTEM.RSTSR1.BIT.CWSF && RTC0.RCR2.BIT.START &&
        RTC0.RCR2.BIT.HR24 && readCalendar(date) && ticking()) {
        ready = timeSet = true;
        return;
    }
    timeSet = false;
    ready = startSubClock() && stopCounter();
    if (!ready) return;
    RTC0.RCR2.BIT.RESET = 1;
    ready = waitFor([] { return !RTC0.RCR2.BIT.RESET; });
}

rtc::Status rtc::read(Utc &utc)
{
    if (!ready) return Status::hardwareError;
    if (!timeSet) return Status::unset;
    if (!RTC0.RCR2.BIT.START || !readCalendar(utc)) return Status::hardwareError;
    return Status::ok;
}

bool rtc::set(const Utc &utc)
{
    if (!ready || !valid(utc)) return false;
    timeSet = false;
    if (!stopCounter()) return false;
    RTC0.RCR2.BIT.HR24 = 1;
    RTC0.RYRCNT.WORD = bcd(utc.year % 100);
    RTC0.RMONCNT.BYTE = bcd(utc.month);
    RTC0.RDAYCNT.BYTE = bcd(utc.day);
    RTC0.RWKCNT.BYTE = utc.weekday;
    RTC0.RHRCNT.BYTE = bcd(utc.hour);
    RTC0.RMINCNT.BYTE = bcd(utc.minute);
    RTC0.RSECCNT.BYTE = bcd(utc.second);
    RTC0.RCR2.BIT.START = 1;
    timeSet = waitFor([] { return RTC0.RCR2.BIT.START; }) && ticking();
    if (timeSet) SYSTEM.RSTSR1.BIT.CWSF = 1;
    return timeSet;
}
