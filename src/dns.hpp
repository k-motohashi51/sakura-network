#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dns {
using Name = char[254]; // 253 characters plus the terminator.
constexpr unsigned maxAliases = 8;

struct Query {
    Name name;
    uint16_t id;
    unsigned aliases;
};

enum class Result { ignore, address, followAlias, noAddress, truncated, serverError, invalid };
struct Answer {
    uint32_t address;
    uint8_t rcode;
};

size_t writeQuery(uint8_t *data, size_t capacity, const Query &query);
// Only a matching CNAME chain may change query.name / query.aliases.
Result readAnswer(const uint8_t *data, size_t size, Query &query, Answer &answer);
} // namespace dns
