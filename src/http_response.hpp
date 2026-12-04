#pragma once

#include <stddef.h>
#include <stdint.h>

namespace http {
enum class Expect { loginPage, loginResult, connectivity };
enum class Signal { unknown, noContent, portalRedirect, authRequired };
// Incremental reader for the portal login page or the connectivity probe's headers.
class Response {
public:
    void reset(Expect mode = Expect::loginPage, char *body = nullptr, size_t capacity = 0,
               const char *primary = nullptr, const char *alias = nullptr);
    void feed(const uint8_t *data, size_t size);
    void endOfStream(); // Only a TLS close_notify authenticates the end of an unframed body.
    bool complete() const { return state == State::done; }
    const char *error() const { return failure; }
    Signal signal() const;
    unsigned status() const { return statusCode; }
    uint32_t bodyBytes() const { return received; }

private:
    enum class State { status, headers, fixed, untilClose, chunkSize, chunk, chunkEnd, trailers, done };
    void handleLine();
    void header();
    void bodyByte(uint8_t byte);
    void finishBody();

    const char *portalHost, *portalAlias;
    Expect expect;
    char *capture;
    size_t captureSize;
    bool locationSeen, portalLocation;
    State state;
    char line[1025];
    size_t used, titleMatch;
    uint32_t metaBytes, remaining, received;
    unsigned statusCode;
    bool sawCR, html, hasLength, chunked, foundTitle;
    const char *failure;
};
}
