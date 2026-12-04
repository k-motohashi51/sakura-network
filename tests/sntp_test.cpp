#include "sntp.hpp"
#include "ipv4_udp.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

int main()
{
    const sntp::Cookie cookie = {0xef, 2, 3, 4, 5, 6, 7, 0x9a};
    uint8_t packet[sntp::packetSize];
    assert(!sntp::writeRequest(packet, sizeof packet - 1, cookie));
    assert(sntp::writeRequest(packet, sizeof packet, cookie) == sizeof packet);
    assert(packet[0] == 0x23 && !memcmp(packet + 40, cookie, sizeof cookie));
    for (unsigned i = 1; i < 40; ++i) assert(!packet[i]);

    packet[0] = 0x24;
    packet[1] = 2;
    memcpy(packet + 24, cookie, sizeof cookie);
    packet[36] = 1;
    packet[44] = 1;
    rtc::Utc utc{};
    const auto reply = [&]() { return sntp::readReply(packet, sizeof packet, cookie, utc); };
    using sntp::Reply;
    // Include both sides of the NTP seconds rollover, and the RTC upper bound.
    for (uint32_t seconds : {1796299200u, 2085978495u, 2085978496u, 4102444799u}) {
        wire::write32(packet + 40, seconds + 2208988800u);
        assert(reply() == Reply::time && rtc::valid(utc) && rtc::toUnix(utc) == seconds);
    }
    for (uint32_t seconds : {946684800u, 4102444800u}) {
        wire::write32(packet + 40, seconds + 2208988800u);
        assert(reply() == Reply::unavailable);
    }
    wire::write32(packet + 40, 1796299200u + 2208988800u);
    assert(sntp::readReply(packet, 47, cookie, utc) == Reply::ignore);
    packet[24] ^= 1;
    assert(reply() == Reply::ignore);
    packet[24] ^= 1;
    for (uint8_t flags : {0x23, 0x25, 0x14}) {
        packet[0] = flags;
        assert(reply() == Reply::ignore);
    }
    packet[0] = 0xe4;
    assert(reply() == Reply::unavailable);
    packet[0] = 0x1c; // v3 server is also accepted
    assert(reply() == Reply::time);
    for (uint8_t stratum : {0, 16, 255}) {
        packet[1] = stratum;
        assert(reply() == Reply::unavailable);
    }
    packet[1] = 2;
    packet[36] = 0;
    assert(reply() == Reply::unavailable);
    packet[36] = 1;
    memset(packet + 40, 0, 8);
    assert(reply() == Reply::unavailable);
    puts("SNTP packet and RTC range tests passed");
}
