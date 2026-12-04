#include <Arduino.h>

#include "board_controls.hpp"
#include "lcd_status.hpp"
#include "network_check.hpp"

namespace {
constexpr uint32_t debounceMs = 30;
constexpr uint32_t holdMs = 2000;
constexpr uint32_t blinkHalfPeriodMs = 250;

bool rawPressed, stablePressed, consumed, blinkOn;
uint32_t pressedAt;
uint32_t buttonChangedAt, blinkChangedAt;
AccessState displayed;

void buttonAction(bool held)
{
    Serial.println(held ? "BUTTON LOGIN" : "BUTTON CHECK");
    startNetworkCheck(held ? Check::storedLogin : Check::internetAccess);
}

void pollButton(uint32_t now)
{
    const bool pressed = digitalRead(PIN_SW) == LOW;
    if (pressed != rawPressed) {
        rawPressed = pressed;
        buttonChangedAt = now;
        // Consume the entire wake press, including a hold through the login threshold.
        if (pressed && wakeLcdStatus(now)) consumed = true;
    }
    if ((pressed || stablePressed) && networkCheckBusy()) consumed = true;
    if (now - buttonChangedAt < debounceMs) return;

    if (pressed != stablePressed) {
        stablePressed = pressed;
        if (pressed) {
            pressedAt = buttonChangedAt;
        } else {
            if (!consumed) buttonAction(buttonChangedAt - pressedAt >= holdMs);
        }
    }
    if (!pressed) consumed = false; // Also release a press suppressed during debounce.
    if (pressed && !consumed && now - pressedAt >= holdMs) {
        consumed = true;
        buttonAction(true);
    }
}

void pollLeds(uint32_t now)
{
    const AccessState state = accessState();
    if (state != displayed) {
        displayed = state;
        blinkOn = state == AccessState::checking;
        blinkChangedAt = now;
        digitalWrite(PIN_LED0, blinkOn ? HIGH : LOW);
        digitalWrite(PIN_LED1, state == AccessState::online ? HIGH : LOW);
        digitalWrite(PIN_LED2, (state == AccessState::captive || state == AccessState::wouldLogin) ? HIGH : LOW);
        digitalWrite(PIN_LED3, state == AccessState::unknown ? HIGH : LOW);
    } else if (state == AccessState::checking && now - blinkChangedAt >= blinkHalfPeriodMs) {
        blinkOn = !blinkOn;
        blinkChangedAt = now;
        digitalWrite(PIN_LED0, blinkOn ? HIGH : LOW);
    }
}
} // namespace

void initBoardControls()
{
    pinMode(PIN_SW, INPUT_PULLUP);
    constexpr uint8_t leds[] = {PIN_LED0, PIN_LED1, PIN_LED2, PIN_LED3};
    for (uint8_t pin : leds) {
        pinMode(pin, OUTPUT);
        digitalWrite(pin, LOW);
    }
    displayed = AccessState::untested;
    rawPressed = digitalRead(PIN_SW) == LOW;
    buttonChangedAt = millis();
    stablePressed = consumed = rawPressed;
}

void pollBoardControls()
{
    const uint32_t now = millis();
    pollButton(now);
    pollLeds(now);
}
