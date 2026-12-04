#pragma once

#include <stdint.h>
#include <stddef.h>

namespace tcp {
enum class Result { pending, ok, refused, failed, ioError };

Result connect(const uint8_t mac[6], uint32_t address, uint32_t mask, uint32_t gateway,
               uint32_t peer, uint16_t port, uint32_t nonce, uint32_t now);
Result poll(uint32_t now);
constexpr int wouldBlock = -1, ioFailure = -2;
// Call again with the same buffer after poll() until the operation completes.
int send(const uint8_t *data, size_t size);
int receive(uint8_t *data, size_t size);
int lastIoCode(); // T4 result before starting the transport close.
Result close();
void stop();
} // namespace tcp
