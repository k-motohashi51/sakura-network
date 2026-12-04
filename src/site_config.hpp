#pragma once
#include "seed_store.hpp"

namespace site {
constexpr unsigned maxNtp = 3;
constexpr unsigned textCapacity = 512;
enum class Status { empty, ready, incomplete, occupied, error };
Status load();
Status status();
const char *host();
const char *redirectAlias();
const char *ntp(unsigned index);
// Format: primary,optional-alias[,ntp1[,ntp2[,ntp3]]].
const char *save(const char *spec);
const char *clear();
}

namespace siteFlash {
constexpr unsigned capacity = 576;
using Word = seedFlash::Word;
Word read(unsigned offset, uint16_t &word);
bool write(unsigned offset, uint16_t word);
bool erase(unsigned offset);
}
