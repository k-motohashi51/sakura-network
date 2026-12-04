#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dhcp {

enum class Message : uint8_t { discover = 1, offer = 2, request = 3, ack = 5, nak = 6 };

struct Reply {
    Message type{};
    uint32_t address{};
    uint32_t server{};
    uint32_t mask{};
    uint32_t gateway{};
    uint32_t dns{};
};

// All IPv4 values use the first octet as the most significant byte.
size_t buildRequest(uint8_t *frame, size_t capacity, const uint8_t mac[6],
                    uint32_t xid, const Reply *offer, uint16_t elapsedSeconds);
bool readReply(const uint8_t *frame, size_t length, const uint8_t mac[6],
               uint32_t xid, Reply &reply);

} // namespace dhcp
