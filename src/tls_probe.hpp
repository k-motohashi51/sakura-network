#pragma once
#include <stddef.h>
#include <stdint.h>

namespace tls {
void init();
const char *randomStatus();
bool randomBytes(uint8_t *data, size_t size);
uint32_t generation();
bool provision(const uint8_t seed[32]);
const char *begin(const char *hostname); // nullptr when ready for the handshake
enum class Step { wait, ok, failed };
Step handshake();
Step closeNotify();
// Positive byte count, wouldBlock, or ioError. Only an authenticated close_notify returns 0.
constexpr int wouldBlock = -1, ioError = -2;
int write(const uint8_t *data, size_t size);
int read(uint8_t *data, size_t size);
const char *error();
int code();
size_t peakBytes();
void freeConnection();
}
