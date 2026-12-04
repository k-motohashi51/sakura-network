#pragma once

#include "ipv4_udp.hpp"
#include <string.h>

namespace arp {
enum Operation : uint16_t { request = 1, reply = 2 };
struct Peer {
    uint8_t mac[6];
    uint32_t ip;
};

inline size_t write(uint8_t *frame, size_t capacity, Operation op, const uint8_t localMac[6],
                    uint32_t localIp, const Peer &peer)
{
    if (capacity < 60) return 0;
    memset(frame, 0, 60); // Include Ethernet minimum-frame padding.
    if (op == request) memset(frame, 0xff, 6);
    else memcpy(frame, peer.mac, 6);
    memcpy(frame + 6, localMac, 6);
    wire::write16(frame + 12, 0x0806);
    wire::write16(frame + 14, 1);
    wire::write16(frame + 16, 0x0800);
    frame[18] = 6;
    frame[19] = 4;
    wire::write16(frame + 20, op);
    memcpy(frame + 22, localMac, 6);
    wire::write32(frame + 28, localIp);
    if (op == reply) memcpy(frame + 32, peer.mac, 6);
    wire::write32(frame + 38, peer.ip);
    return 60;
}

inline bool read(const uint8_t *frame, size_t size, const uint8_t localMac[6], uint32_t localIp,
                 Operation &op, Peer &peer)
{
    if (size < 42 || wire::read16(frame + 12) != 0x0806 || wire::read16(frame + 14) != 1 ||
        wire::read16(frame + 16) != 0x0800 || frame[18] != 6 || frame[19] != 4 ||
        wire::read32(frame + 38) != localIp || memcmp(frame + 6, frame + 22, 6) ||
        (frame[6] & 1)) return false;
    const uint16_t code = wire::read16(frame + 20);
    if (code != request && code != reply) return false;
    if (code == reply && (memcmp(frame, localMac, 6) || memcmp(frame + 32, localMac, 6)))
        return false;
    op = static_cast<Operation>(code);
    memcpy(peer.mac, frame + 22, 6);
    peer.ip = wire::read32(frame + 28);
    return true;
}
} // namespace arp
