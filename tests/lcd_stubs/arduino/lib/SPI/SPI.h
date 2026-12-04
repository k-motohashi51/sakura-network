#pragma once
#include <stdint.h>

enum { SPI_CLOCK_DIV2, MSBFIRST, SPI_MODE0 };
struct SpiStub {
    void begin() {}
    void setClockDivider(int) {}
    void setBitOrder(int) {}
    void setDataMode(int) {}
    void transfer(uint8_t value);
};
extern SpiStub SPI;
