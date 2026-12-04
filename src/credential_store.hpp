#pragma once

#include "portal_login.hpp"
#include "seed_store.hpp"

namespace credentials {
enum class Status { empty, stored, legacy, incomplete, occupied, error };
Status inspect();
Status lastStatus();
const char *statusName(Status status);
bool save(const char *frame);
bool clear();
// Read verified credentials directly into the form encoder. No USB readback.
size_t encode(const portal::Form &form, char *body, size_t capacity);
}

namespace credentialFlash {
constexpr unsigned block = 32;
constexpr unsigned capacity = 736;
using Word = seedFlash::Word;
Word read(unsigned offset, uint16_t &word);
bool write(unsigned offset, uint16_t word);
bool erase(unsigned offset);
}
