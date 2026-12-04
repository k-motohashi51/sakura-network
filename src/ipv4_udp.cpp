#include "ipv4_udp.hpp"

#include <string.h>

namespace wire {
namespace {
uint16_t checksum(const uint8_t *data, size_t length, uint32_t sum = 0)
{
    while (length >= 2) {
        sum += read16(data);
        data += 2;
        length -= 2;
    }
    if (length) sum += uint16_t(*data) << 8;
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return uint16_t(~sum);
}

uint32_t pseudoSum(const uint8_t *ip, size_t udpLength)
{
    return uint32_t(read16(ip + 12)) + read16(ip + 14) + read16(ip + 16) +
           read16(ip + 18) + 17 + udpLength;
}
} // namespace

size_t writeUdpHeader(uint8_t *frame, size_t payloadSize, const uint8_t srcMac[6],
                      const uint8_t dstMac[6], Endpoint from, Endpoint to)
{
    const size_t udpLength = 8 + payloadSize;
    memcpy(frame, dstMac, 6);
    memcpy(frame + 6, srcMac, 6);
    write16(frame + 12, 0x0800);
    uint8_t *ip = frame + 14;
    memset(ip, 0, 20);
    ip[0] = 0x45;
    write16(ip + 2, 20 + udpLength);
    ip[8] = 64;
    ip[9] = 17;
    write32(ip + 12, from.ip);
    write32(ip + 16, to.ip);
    write16(ip + 10, checksum(ip, 20));
    uint8_t *udp = ip + 20;
    write16(udp, from.port);
    write16(udp + 2, to.port);
    write16(udp + 4, udpLength);
    write16(udp + 6, 0);
    const uint16_t sum = checksum(udp, udpLength, pseudoSum(ip, udpLength));
    write16(udp + 6, sum ? sum : 0xffff);
    return udpPayloadOffset + payloadSize;
}

bool readUdp(const uint8_t *frame, size_t length, Datagram &packet)
{
    if (length < 34 || read16(frame + 12) != 0x0800) return false;
    const uint8_t *ip = frame + 14;
    const size_t headerLength = (ip[0] & 15) * 4;
    const size_t total = read16(ip + 2);
    if ((ip[0] >> 4) != 4 || headerLength < 20 || total > length - 14 ||
        total < headerLength + 8 || ip[9] != 17 || (read16(ip + 6) & 0x3fff) ||
        checksum(ip, headerLength) != 0) return false;

    const uint8_t *udp = ip + headerLength;
    const size_t udpLength = read16(udp + 4);
    if (udpLength < 8 || udpLength > total - headerLength) return false;
    if (read16(udp + 6) && checksum(udp, udpLength, pseudoSum(ip, udpLength)) != 0) return false;
    packet = {{read32(ip + 12), read16(udp)}, {read32(ip + 16), read16(udp + 2)},
              udp + 8, udpLength - 8};
    return true;
}
} // namespace wire
