#include "site_config.hpp"
#include "credential_store.hpp"
#include "flash_record.hpp"
#include <string.h>

namespace {
constexpr char owner[flashRecord::block] = "sakura-network site v1";
const flashRecord::Region region = {siteFlash::capacity, siteFlash::read, siteFlash::write, siteFlash::erase};
struct Record {
    char spec[site::textCapacity]{};
    uint8_t digest[32]{};
};
static_assert(sizeof(Record) + sizeof(owner) == siteFlash::capacity, "site flash layout");
struct Names {
    char text[site::textCapacity]{};
    unsigned offsets[2 + site::maxNtp]{};
    unsigned count = 0;
};
Names names;
site::Status current = site::Status::error;

bool validName(char *p)
{
    unsigned label = 0;
    if (!*p || strlen(p) > 253) return false;
    for (; *p; ++p) {
        if (*p == '.') {
            if (!label || p[-1] == '-') return false;
            label = 0;
            continue;
        }
        if (*p >= 'A' && *p <= 'Z') *p = char(*p - 'A' + 'a');
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || (*p == '-' && label))) return false;
        if (++label > 63) return false;
    }
    return label && p[-1] != '-';
}

bool parse(const char *spec, Names &out)
{
    if (strlen(spec) >= sizeof out.text) return false;
    strcpy(out.text, spec);
    out.count = 0;
    char *start = out.text;
    while (true) {
        char *next = strchr(start, ',');
        if (next) *next = 0;
        if (out.count == 2 + site::maxNtp || !((out.count == 1 && !*start) || validName(start))) return false;
        out.offsets[out.count++] = unsigned(start - out.text);
        if (!next) return out.count >= 2;
        start = next + 1;
    }
}
const char *name(unsigned i)
{
    return current == site::Status::ready && i < names.count ? names.text + names.offsets[i] : "";
}
bool checksum(const Record &r, uint8_t digest[32])
{
    return !mbedtls_sha256(reinterpret_cast<const uint8_t *>(r.spec), sizeof r.spec, digest, 0);
}
}

namespace site {
Status load()
{
    Record r;
    using flashRecord::State;
    switch (flashRecord::read(region, owner, &r)) {
    case State::empty: return current = Status::empty;
    case State::occupied: return current = Status::occupied;
    case State::incomplete: return current = Status::incomplete;
    case State::complete: break;
    default: return current = Status::error;
    }
    uint8_t digest[32];
    if (!checksum(r, digest)) return current = Status::error;
    if (memcmp(r.digest, digest, sizeof digest) || !memchr(r.spec, 0, sizeof r.spec) || !parse(r.spec, names))
        return current = Status::incomplete;
    return current = Status::ready;
}
Status status() { return current; }
const char *host() { return name(0); }
const char *redirectAlias() { return name(1); }
const char *ntp(unsigned index) { return index < maxNtp ? name(index + 2) : ""; }

const char *save(const char *spec)
{
    if (load() != Status::empty) return "SITE FAIL not-empty";
    if (credentials::inspect() != credentials::Status::empty) return "SITE FAIL credentials";
    if (!parse(spec, names)) return "SITE FAIL input";
    Record r;
    strcpy(r.spec, spec);
    bool written = checksum(r, r.digest) && flashRecord::program(region, 0, owner, sizeof owner) &&
                   flashRecord::program(region, sizeof owner, &r, sizeof r);
    Status result = load();
    return written && result == Status::ready ? "SITE saved" : "SITE FAIL storage";
}
const char *clear()
{
    Status before = load();
    if (credentials::inspect() != credentials::Status::empty) return "SITE FAIL credentials";
    if (before == Status::empty) return "SITE empty";
    if (before != Status::ready && before != Status::incomplete) return "SITE FAIL storage";
    bool erased = flashRecord::clearData(region);
    Status after = load();
    return erased && after == Status::empty ? "SITE empty" : "SITE FAIL storage";
}
}
