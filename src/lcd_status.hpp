#pragma once
#include <stdint.h>

void initLcdStatus();
// Restart the idle timer. True if the panel was dark or is still waking.
bool wakeLcdStatus(uint32_t now);
void pollLcdStatus();
