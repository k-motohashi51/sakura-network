#include "dhcp_packet.hpp"
#include "ipv4_udp.hpp"

#include <string.h>

#include "arduino/lib/Ethernet/utility/T4_src/r_dhcp_client.h"

namespace dhcp {
namespace {

using namespace wire;
constexpr size_t cookieOffset = offsetof(DHCP_DATA, options);
constexpr size_t optionsOffset = cookieOffset + 4;
constexpr uint32_t magicCookie = 0x63825363;
constexpr size_t requestSize = 300; // BOOTP minimum message size, including padding.
static_assert(sizeof(ETHER_PACKET) == 14 && sizeof(IPV4_PACKET) == 20 && sizeof(UDP_PACKET) == 8 && cookieOffset == 236,
              "Unexpected T4 protocol layout");

bool readOptions(const uint8_t *p, const uint8_t *end, Reply &result)
{
    while (p < end) {
        const uint8_t code = *p++;
        if (code == 0) continue;
        if (code == 255) return result.server && uint8_t(result.type);
        if (p == end) return false;
        const uint8_t size = *p++;
        if (size > end - p) return false;
        switch (code) {
        case 1:
            if (size != 4) return false;
            result.mask = read32(p);
            break;
        case 53:
            if (size != 1) return false;
            result.type = static_cast<Message>(*p);
            break;
        case 54:
            if (size != 4) return false;
            result.server = read32(p);
            break;
        case 3: // RFC 2132 orders routers and name servers by preference.
        case 6:
            if (size < 4 || size % 4) return false;
            if (code == 3) result.gateway = read32(p);
            else result.dns = read32(p);
            break;
        }
        p += size;
    }
    return false;
}

} // namespace

size_t buildRequest(uint8_t *frame, size_t capacity, const uint8_t mac[6],
                    uint32_t xid, const Reply *offer, uint16_t elapsedSeconds)
{
    if (capacity < udpPayloadOffset + requestSize) return 0;
    uint8_t *bootp = frame + udpPayloadOffset;
    memset(bootp, 0, requestSize);
    bootp[0] = 1; // BOOTREQUEST over Ethernet
    bootp[1] = 1;
    bootp[2] = 6;
    write32(bootp + offsetof(DHCP_DATA, transaction_id), xid);
    write16(bootp + offsetof(DHCP_DATA, second), elapsedSeconds);
    write16(bootp + 10, 0x8000); // Request broadcast replies before configuring IPv4.
    memcpy(bootp + offsetof(DHCP_DATA, client_hard_addr), mac, 6);
    write32(bootp + cookieOffset, magicCookie);

    uint8_t *opt = bootp + optionsOffset;
    const uint8_t common[] = {53, 1, uint8_t(offer ? Message::request : Message::discover),
                              61, 7, 1};
    memcpy(opt, common, sizeof(common));
    opt += sizeof(common);
    memcpy(opt, mac, 6);
    opt += 6;
    if (offer) {
        *opt++ = 50;
        *opt++ = 4;
        write32(opt, offer->address);
        opt += 4;
        *opt++ = 54;
        *opt++ = 4;
        write32(opt, offer->server);
        opt += 4;
    }
    const uint8_t parameters[] = {55, 3, 1, 3, 6, 255}; // Mask, router, DNS, end.
    memcpy(opt, parameters, sizeof(parameters));
    const uint8_t broadcast[] = {255, 255, 255, 255, 255, 255};
    return writeUdpHeader(frame, requestSize, mac, broadcast, {0, 68}, {0xffffffff, 67});
}

bool readReply(const uint8_t *frame, size_t length, const uint8_t mac[6],
               uint32_t xid, Reply &reply)
{
    Datagram packet{};
    if (!readUdp(frame, length, packet) || packet.from.port != 67 || packet.to.port != 68 ||
        packet.size < optionsOffset) return false;
    const uint8_t *bootp = packet.data;
    if (bootp[0] != 2 || bootp[1] != 1 || bootp[2] != 6 ||
        read32(bootp + offsetof(DHCP_DATA, transaction_id)) != xid ||
        memcmp(bootp + offsetof(DHCP_DATA, client_hard_addr), mac, 6) != 0 ||
        read32(bootp + cookieOffset) != magicCookie) return false;
    Reply result{};
    result.address = read32(bootp + offsetof(DHCP_DATA, user_ip));
    if (!readOptions(bootp + optionsOffset, bootp + packet.size, result)) return false;
    reply = result;
    return true;
}

} // namespace dhcp
