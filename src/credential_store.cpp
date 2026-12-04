#include "credential_store.hpp"
#include "site_config.hpp"
#include "flash_record.hpp"
#include "mbedtls/platform_util.h"
#include "mbedtls/sha256.h"
#include <string.h>

namespace {
using credentials::Status;
using credentialFlash::block;
Status lastInspection = Status::error;
constexpr char owner[block] = "sakura-network login v2";
// Recognize the old unbound layout only for explicit erasure.
constexpr uint8_t legacyOwnerDigest[32] = {
    0xe7, 0xf9, 0x65, 0x25, 0x32, 0x15, 0x79, 0xde,
    0xc2, 0xe2, 0x26, 0x6a, 0xcf, 0x9f, 0xdf, 0x51,
    0x3a, 0xc1, 0xaf, 0xa6, 0xea, 0x22, 0x72, 0x72,
    0x20, 0x05, 0x76, 0xa4, 0x76, 0xe2, 0xee, 0xf4
};
const flashRecord::Region region = {credentialFlash::capacity, credentialFlash::read,
                                    credentialFlash::write, credentialFlash::erase};

struct Record {
    char frame[portal::frameCapacity]{};
    uint8_t hostDigest[24]{};
    uint8_t digest[32]{};
    ~Record() { mbedtls_platform_zeroize(this, sizeof *this); }
};
static_assert(block + sizeof(Record) == credentialFlash::capacity, "credential flash layout");

bool checksum(const Record &r, uint8_t digest[32])
{
    return mbedtls_sha256(reinterpret_cast<const uint8_t *>(&r), offsetof(Record, digest), digest, 0) == 0;
}

bool hashHost(uint8_t digest[32])
{
    const char *host = site::host();
    return *host && !mbedtls_sha256(reinterpret_cast<const uint8_t *>(host), strlen(host), digest, 0);
}

Status readRecord(Record &r)
{
    using flashRecord::State;
    switch (flashRecord::read(region, owner, &r, legacyOwnerDigest)) {
    case State::empty: return Status::empty;
    case State::incomplete: return Status::incomplete;
    case State::legacy: return Status::legacy;
    case State::occupied: return Status::occupied;
    case State::complete: break;
    default: return Status::error;
    }
    uint8_t digest[32];
    if (!memchr(r.frame, 0, sizeof r.frame) || !portal::validCredentialFrame(r.frame) ||
        !hashHost(digest) || memcmp(digest, r.hostDigest, sizeof r.hostDigest)) return Status::incomplete;
    if (!checksum(r, digest)) return Status::error;
    return memcmp(digest, r.digest, sizeof digest) == 0 ? Status::stored : Status::incomplete;
}
}

namespace credentials {
Status inspect() { Record r; lastInspection = readRecord(r); return lastInspection; }
Status lastStatus() { return lastInspection; }
const char *statusName(Status status)
{
    switch (status) {
    case Status::empty: return "empty";
    case Status::stored: return "stored";
    case Status::legacy: return "legacy";
    case Status::incomplete: return "incomplete";
    case Status::occupied: return "occupied";
    default: return "error";
    }
}

bool save(const char *frame)
{
    if (!portal::validCredentialFrame(frame)) return false;
    Record r;
    if (readRecord(r) != Status::empty) return false;
    uint8_t digest[32];
    if (!hashHost(digest)) return false;
    memcpy(r.hostDigest, digest, sizeof r.hostDigest);
    strcpy(r.frame, frame);
    return checksum(r, r.digest) && flashRecord::program(region, 0, owner, block) &&
           flashRecord::program(region, block, &r, sizeof r) && inspect() == Status::stored;
}

bool clear()
{
    const Status status = inspect();
    if (status == Status::empty) return true;
    if (status != Status::stored && status != Status::incomplete && status != Status::legacy) return false;
    // Invalidate the record on the first erase. A second clear finishes an interrupted deletion.
    if (!flashRecord::clearData(region)) return false;
    if (status == Status::legacy && !credentialFlash::erase(0)) return false;
    return inspect() == Status::empty;
}

size_t encode(const portal::Form &form, char *body, size_t capacity)
{
    Record r;
    if (readRecord(r) != Status::stored) return 0;
    return portal::encodeSubmission(form, r.frame, body, capacity);
}
}
