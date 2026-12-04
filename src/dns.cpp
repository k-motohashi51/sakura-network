#include "dns.hpp"
#include "ipv4_udp.hpp"

#include <string.h>

namespace dns {
namespace {
using wire::read16;
using wire::read32;

// Follow compression pointers within this DNS message. Keep the caller's cursor
// at the byte after the encoded name, independently of the pointed-to text.
bool readName(const uint8_t *data, size_t size, size_t &cursor, Name &out)
{
    size_t pos = cursor, used = 0;
    bool jumped = false;
    unsigned pointers = 0;
    while (pos < size) {
        const unsigned n = data[pos++];
        if (n == 0) {
            out[used] = '\0';
            if (!jumped) cursor = pos;
            return true;
        }
        if ((n & 0xc0) == 0xc0) {
            if (pos == size || ++pointers > 32) return false;
            const size_t target = ((n & 63) << 8) | data[pos];
            if (target < 12 || target >= pos - 1) return false;
            if (!jumped) cursor = pos + 1;
            pos = target;
            jumped = true;
            continue;
        }
        if (n > 63 || n > size - pos || used + (used != 0) + n >= sizeof(Name)) return false;
        if (used) out[used++] = '.';
        for (unsigned i = 0; i < n; ++i) {
            const uint8_t c = data[pos++];
            if (c <= ' ' || c >= 127 || c == '.') return false;
            out[used++] = char(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
        }
    }
    return false;
}
} // namespace

size_t writeQuery(uint8_t *data, size_t capacity, const Query &query)
{
    const size_t length = strlen(query.name);
    if (!length || length > 253 || capacity < 12 + length + 2 + 4) return 0;
    memset(data, 0, 12);
    wire::write16(data, query.id);
    wire::write16(data + 2, 0x0100); // Ask the configured resolver for recursion.
    wire::write16(data + 4, 1);
    uint8_t *p = data + 12;
    const char *label = query.name;
    while (*label) {
        const size_t n = strcspn(label, ".");
        if (n == 0 || n > 63) return 0;
        *p++ = uint8_t(n);
        memcpy(p, label, n);
        p += n;
        label += n;
        if (*label) ++label;
    }
    *p++ = 0;
    wire::write16(p, 1);     // A
    wire::write16(p + 2, 1); // IN
    return size_t(p + 4 - data);
}

Result readAnswer(const uint8_t *data, size_t size, Query &query, Answer &answer)
{
    if (size < 12 || read16(data) != query.id) return Result::ignore;
    const uint16_t flags = read16(data + 2);
    if (!(flags & 0x8000) || (flags & 0x7800) || read16(data + 4) != 1) return Result::ignore;
    size_t start = 12;
    Name owner;
    if (!readName(data, size, start, owner) || size - start < 4) return Result::ignore;
    if (strcmp(owner, query.name) || read16(data + start) != 1 || read16(data + start + 2) != 1)
        return Result::ignore;
    if (flags & 0x0200) return Result::truncated;
    answer.rcode = flags & 15;
    if (answer.rcode) return Result::serverError;
    start += 4;

    // Rescan the answer section for each matching alias; RR order is immaterial.
    const unsigned before = query.aliases;
    for (;;) {
        size_t pos = start;
        bool followed = false;
        for (unsigned i = 0; i < read16(data + 6); ++i) {
            if (!readName(data, size, pos, owner) || size - pos < 10) return Result::invalid;
            const unsigned type = read16(data + pos), klass = read16(data + pos + 2);
            const size_t length = read16(data + pos + 8);
            pos += 10;
            if (length > size - pos) return Result::invalid;
            if (klass == 1 && strcmp(owner, query.name) == 0) {
                if (type == 1) {
                    if (length != 4) return Result::invalid;
                    answer.address = read32(data + pos);
                    return Result::address;
                }
                if (type == 5) {
                    const size_t end = pos + length;
                    if (++query.aliases > maxAliases || !readName(data, size, pos, query.name) ||
                        pos != end || !query.name[0]) return Result::invalid;
                    followed = true;
                    break;
                }
            }
            pos += length;
        }
        if (!followed) return query.aliases == before ? Result::noAddress : Result::followAlias;
    }
}
} // namespace dns
