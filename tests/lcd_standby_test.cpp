#include <Arduino.h>
#include "arduino/lib/SPI/SPI.h"
#include "board_controls.hpp"
#include "credential_store.hpp"
#include "lcd_status.hpp"
#include "network_check.hpp"
#include <cassert>
#include <cstdio>
#include <vector>

namespace {
uint32_t clockMs = UINT32_MAX - 260000; // The first idle period crosses millis() rollover.
int levels[PIN_SW + 1]{};
bool busy;
AccessReport report{};
std::vector<Check> checks;
std::vector<uint8_t> commands;
unsigned scanlines;

void poll(unsigned elapsed = 1)
{
    clockMs += elapsed;
    pollBoardControls();
    pollLcdStatus();
}

void render()
{
    for (unsigned i = 0; i < 300; ++i) poll();
}

void press(bool down)
{
    levels[PIN_SW] = down ? LOW : HIGH;
    poll();
    poll(30);
}
}

SerialStub Serial;
SpiStub SPI;
uint32_t millis() { return clockMs; }
void delay(unsigned ms) { clockMs += ms; }
void pinMode(int, int) {}
void digitalWrite(int pin, int level) { levels[pin] = level; }
int digitalRead(int pin) { return levels[pin]; }
void SpiStub::transfer(uint8_t value)
{
    if (levels[9] == HIGH) return; // Data byte.
    if (value == 0x2c) ++scanlines;
    else if (value == 0x10 || value == 0x11 || value == 0x28 || value == 0x29)
        commands.push_back(value);
}
const AccessReport &accessReport() { return report; }
AccessState accessState() { return report.state; }
bool networkCheckBusy() { return busy; }
const char *loginDisplay() { return "LOGIN OK"; }
const char *ntpDisplay() { return "SYNCED"; }
credentials::Status credentials::lastStatus() { return Status::stored; }
void startNetworkCheck(Check check) { checks.push_back(check); }

int main()
{
    levels[PIN_SW] = HIGH;
    report.state = AccessState::online;
    initBoardControls();
    initLcdStatus();
    render();
    assert(levels[6] == HIGH && scanlines == 240);
    commands.clear();

    busy = true;
    poll(190000);
    assert(levels[6] == HIGH);
    busy = false;
    poll(179999);
    assert(levels[6] == HIGH);
    poll(21);
    assert(levels[6] == LOW && (commands == std::vector<uint8_t>{0x28, 0x10}));

    // A long press immediately after sleep must wake without starting LOGIN.
    press(true);
    assert(commands.back() == 0x10 && levels[6] == LOW);
    poll(150);
    assert(commands.back() == 0x11 && levels[6] == LOW);
    poll(150);
    assert(commands.back() == 0x29 && levels[6] == HIGH);
    render();
    assert(scanlines == 480);
    poll(2100);
    press(false);
    assert(checks.empty());

    press(true); press(false);
    press(true); poll(2100); press(false);
    assert((checks == std::vector<Check>{Check::internetAccess, Check::storedLogin}));

    poll(180001);
    assert(levels[6] == LOW);
    poll(1000);
    assert(scanlines == 480);
    busy = true; // An automatic check starts while the display is asleep.
    poll(); poll(150); render();
    assert(levels[6] == HIGH && scanlines == 720);
    busy = false;
    poll(180001);
    assert(levels[6] == LOW);
    press(true); press(false); poll(150); poll(150); render();
    assert(levels[6] == HIGH && checks.size() == 2);
    puts("PASS: idle timeout, busy hold, panel timings, full redraw, wake-only presses and automatic wake");
}
