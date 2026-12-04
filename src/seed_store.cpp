#include "seed_store.hpp"
#include <string.h>
#include "mbedtls/md.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/sha256.h"

namespace {
using seedStore::Status;
constexpr unsigned block = 32, slotSize = 64;
constexpr char owner[block] = "sakura-network TLS seed v1";
struct Record {
    uint32_t number;
    uint8_t seed[32];
    uint8_t checksum[28];
};
static_assert(sizeof(Record) == slotSize && block + 2 * slotSize == seedFlash::capacity, "flash layout");
struct Journal {
    Record slot[2]{};
    bool valid[2]{};
    int active = -1;
    ~Journal() { mbedtls_platform_zeroize(slot, sizeof slot); }
};

enum class Contents { empty, partial, complete, error };
Contents load(unsigned offset, void *dest, unsigned size)
{
    auto bytes = static_cast<uint8_t *>(dest);
    unsigned written = 0;
    for (unsigned i = 0; i < size; i += 2) {
        uint16_t w = 0;
        switch (seedFlash::read(offset + i, w)) {
        case seedFlash::Word::error: return Contents::error;
        case seedFlash::Word::blank: break;
        case seedFlash::Word::written: written += 2; break;
        }
        memcpy(bytes + i, &w, 2);
    }
    if (!written) return Contents::empty;
    return written == size ? Contents::complete : Contents::partial;
}

bool checksum(const Record &record, uint8_t out[32])
{
    return mbedtls_sha256(reinterpret_cast<const uint8_t *>(&record),
                          offsetof(Record, checksum), out, 0) == 0;
}

// A power cut during first enrollment may leave only a prefix of our marker.
// Never erase the marker or overwrite a word belonging to another application.
bool ownerWords(bool fillBlank)
{
    for (unsigned i = 0; i < block; i += 2) {
        uint16_t expected, actual;
        memcpy(&expected, owner + i, 2);
        const auto state = seedFlash::read(i, actual);
        if (state == seedFlash::Word::written && actual == expected) continue;
        if (state != seedFlash::Word::blank) return false;
        if (fillBlank && (!seedFlash::write(i, expected) ||
            seedFlash::read(i, actual) != seedFlash::Word::written || actual != expected)) return false;
    }
    return true;
}

Status inspect(Journal &j, bool &owned)
{
    char header[block];
    const Contents marker = load(0, header, sizeof header);
    if (marker == Contents::error) return Status::error;
    owned = marker == Contents::complete && memcmp(header, owner, block) == 0;
    if (!owned && marker != Contents::empty && !ownerWords(false)) return Status::occupied;
    for (int i = 0; i < 2; ++i) {
        const Contents c = load(block + i * slotSize, &j.slot[i], slotSize);
        if (c == Contents::error) return Status::error;
        if (!owned && c != Contents::empty) return Status::occupied;
        uint8_t digest[32];
        j.valid[i] = c == Contents::complete && j.slot[i].number && checksum(j.slot[i], digest) &&
                     memcmp(digest, j.slot[i].checksum, sizeof j.slot[i].checksum) == 0;
        if (j.valid[i] && (j.active < 0 || j.slot[i].number > j.slot[j.active].number)) j.active = i;
    }
    if (j.active < 0) return Status::unprovisioned;
    if (j.valid[1-j.active] && j.slot[j.active].number - j.slot[1-j.active].number != 1)
        return Status::error;
    return Status::ready;
}

bool program(unsigned offset, const void *source, unsigned size)
{
    auto bytes = static_cast<const uint8_t *>(source);
    for (unsigned i = 0; i < size; i += 2) {
        uint16_t value, readback;
        memcpy(&value, bytes + i, 2);
        if (!seedFlash::write(offset+i, value) ||
            seedFlash::read(offset+i, readback) != seedFlash::Word::written || value != readback)
            return false;
    }
    return true;
}

bool save(int index, Record &record)
{
    uint8_t digest[32];
    if (!checksum(record, digest)) return false;
    memcpy(record.checksum, digest, sizeof record.checksum);
    const unsigned offset = block + index * slotSize;
    return seedFlash::erase(offset) && seedFlash::erase(offset + block) &&
           program(offset, &record, sizeof record);
}

bool derive(const uint8_t key[32], const char *label, uint8_t out[32])
{
    return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, 32,
                           reinterpret_cast<const uint8_t *>(label), strlen(label), out) == 0;
}
} // namespace

seedStore::Status seedStore::provision(const uint8_t seed[seedSize])
{
    Journal j;
    bool owned;
    const Status status = inspect(j, owned);
    if (status != Status::unprovisioned) return status == Status::ready ? Status::occupied : status;
    if (!owned && !ownerWords(true)) return Status::error;
    j.slot[0].number = 1;
    memcpy(j.slot[0].seed, seed, seedSize);
    return save(0, j.slot[0]) ? Status::ready : Status::error;
}

seedStore::Status seedStore::advance(uint8_t session[seedSize], uint32_t &generation)
{
    Journal j;
    bool owned;
    const Status status = inspect(j, owned);
    if (status != Status::ready) return status;
    const Record &current = j.slot[j.active];
    Record &next = j.slot[1-j.active];
    next.number = current.number + 1u;
    if (!next.number || !derive(current.seed, "sakura next seed v1", next.seed) ||
        !save(1-j.active, next)) return Status::error;
    // The successor is durable and verified before any bytes are released for TLS.
    if (!derive(current.seed, "sakura TLS session v1", session)) return Status::error;
    generation = next.number;
    return Status::ready;
}
