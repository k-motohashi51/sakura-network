#pragma once

#include "seed_store.hpp"
#include "mbedtls/sha256.h"
#include <string.h>

// The first erase block identifies the owner. Never erase foreign or unidentified data.
namespace flashRecord {
constexpr unsigned block = 32;
using Word = seedFlash::Word;
enum class State { empty, complete, incomplete, legacy, occupied, error };
struct Region {
    unsigned size;
    Word (*read)(unsigned, uint16_t &);
    bool (*write)(unsigned, uint16_t);
    bool (*erase)(unsigned);
};

inline State read(const Region &region, const char (&owner)[block], void *record,
                  const uint8_t *legacyDigest = nullptr)
{
    uint8_t marker[block]{};
    unsigned marked = 0, written = 0;
    for (unsigned i = 0; i < region.size; i += 2) {
        uint16_t word;
        Word state = region.read(i, word);
        if (state == Word::error) return State::error;
        if (state == Word::blank) continue;
        if (i < block) {
            if (i != marked) return State::occupied;
            memcpy(marker + i, &word, 2);
            marked += 2;
        } else {
            if (marked != block) return State::occupied;
            memcpy(static_cast<uint8_t *>(record) + (i - block), &word, 2);
            written += 2;
        }
    }
    if (memcmp(marker, owner, marked)) {
        uint8_t digest[32];
        if (legacyDigest && marked == block && !mbedtls_sha256(marker, block, digest, 0) &&
            !memcmp(digest, legacyDigest, sizeof digest)) return State::legacy;
        return State::occupied;
    }
    if (!written) return State::empty;
    return written == region.size - block ? State::complete : State::incomplete;
}

inline bool program(const Region &region, unsigned offset, const void *source, unsigned size)
{
    auto bytes = static_cast<const uint8_t *>(source);
    for (unsigned i = 0; i < size; i += 2) {
        uint16_t value, observed;
        memcpy(&value, bytes + i, 2);
        Word state = region.read(offset + i, observed);
        if (state == Word::blank) {
            if (!region.write(offset + i, value)) return false;
            state = region.read(offset + i, observed);
        }
        if (state != Word::written || observed != value) return false;
    }
    return true;
}

inline bool clearData(const Region &region)
{
    for (unsigned i = block; i < region.size; i += block)
        if (!region.erase(i)) return false;
    return true;
}
}
