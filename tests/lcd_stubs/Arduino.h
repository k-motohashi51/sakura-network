#pragma once
#include <stdint.h>

enum { LOW, HIGH, OUTPUT, INPUT_PULLUP };
enum { PIN_LED0 = 61, PIN_LED1, PIN_LED2, PIN_LED3, PIN_SW };
void pinMode(int pin, int mode);
void digitalWrite(int pin, int level);
int digitalRead(int pin);
uint32_t millis();
void delay(unsigned ms);
struct SerialStub { void println(const char *) {} };
extern SerialStub Serial;
