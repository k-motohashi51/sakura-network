#pragma once
#include <stddef.h>
#include <stdint.h>

namespace seedStore {
constexpr size_t seedSize = 32;
enum class Status { ready, unprovisioned, occupied, error };
Status advance(uint8_t session[seedSize], uint32_t &generation);
Status provision(const uint8_t seed[seedSize]);
}

namespace seedFlash {
// Last 160 bytes of the RX63N data flash. All offsets are relative to this reservation.
constexpr unsigned capacity = 160;
enum class Word { blank, written, error };
bool init();
Word read(unsigned offset, uint16_t &word);
bool write(unsigned offset, uint16_t word);
bool erase(unsigned blockOffset);
}
