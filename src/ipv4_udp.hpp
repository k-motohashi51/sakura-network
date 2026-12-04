#pragma once

#include <stddef.h>
#include <stdint.h>

namespace wire {
constexpr size_t udpPayloadOffset = 14 + 20 + 8;

struct Endpoint {
    uint32_t ip;
    uint16_t port;
};

struct Datagram {
    Endpoint from, to;
    const uint8_t *data;
    size_t size;
};

inline uint16_t read16(const uint8_t *p)
{
    return (uint16_t(p[0]) << 8) | p[1];
}

inline uint32_t read32(const uint8_t *p)
{
    return (uint32_t(read16(p)) << 16) | read16(p + 2);
}

inline void write16(uint8_t *p, uint16_t value)
{
    p[0] = uint8_t(value >> 8);
    p[1] = uint8_t(value);
}

inline void write32(uint8_t *p, uint32_t value)
{
    write16(p, uint16_t(value >> 16));
    write16(p + 2, uint16_t(value));
}

// The caller fills the payload at udpPayloadOffset before computing its checksum.
size_t writeUdpHeader(uint8_t *frame, size_t payloadSize, const uint8_t srcMac[6],
                      const uint8_t dstMac[6], Endpoint from, Endpoint to);
bool readUdp(const uint8_t *frame, size_t length, Datagram &packet);
} // namespace wire
