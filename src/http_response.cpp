#include "http_response.hpp"

#include <string.h>

namespace {
constexpr uint32_t maxBody = 128 * 1024;
constexpr uint32_t maxMetadata = 16 * 1024;
constexpr char title[] = "<title>lock-and-key login</title>";

char lower(uint8_t c)
{
    return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : char(c);
}

bool equals(const char *a, const char *b)
{
    while (*a && lower(*a) == *b) { ++a; ++b; }
    return !*a && !*b;
}

bool space(char c) { return c == ' ' || c == '\t'; }

char *trim(char *s)
{
    while (space(*s)) ++s;
    char *end = s + strlen(s);
    while (end > s && space(end[-1])) --end;
    *end = 0;
    return s;
}

// Enforce the body limit while converting, including before multiplication.
bool bodySize(const char *s, unsigned base, uint32_t &out)
{
    if (!*s) return false;
    uint32_t n = 0;
    for (; *s; ++s) {
        char c = lower(*s);
        unsigned digit;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else return false;
        if (digit >= base || n > (maxBody - digit) / base) return false;
        n = n * base + digit;
    }
    out = n;
    return true;
}

bool pointsToPortal(char *value, const char *primary, const char *alias)
{
    // Match the entire authority of an absolute URL. Never follow it.
    char *scheme = strstr(value, "://");
    if (!scheme) return false;
    *scheme = 0;
    const bool https = equals(value, "https");
    if (!https && !equals(value, "http")) return false;
    char *authority = scheme + 3;
    authority[strcspn(authority, "/?#")] = 0;
    char *port = strchr(authority, ':');
    if (port) {
        *port++ = 0;
        if (!equals(port, https ? "443" : "80")) return false;
    }
    return (primary && *primary && equals(authority, primary)) || (alias && *alias && equals(authority, alias));
}

bool decimal(char c) { return c >= '0' && c <= '9'; }
}

namespace http {
Signal Response::signal() const
{
    if (expect != Expect::connectivity || !complete() || error()) return Signal::unknown;
    switch (statusCode) {
    case 204: return Signal::noContent;
    case 511: return Signal::authRequired;
    case 301: case 302: case 303: case 307: case 308:
        return portalLocation ? Signal::portalRedirect : Signal::unknown;
    default: return Signal::unknown;
    }
}

void Response::reset(Expect mode, char *body, size_t capacity, const char *primary, const char *alias)
{
    portalHost = primary;
    portalAlias = alias;
    expect = mode;
    capture = body;
    captureSize = capacity;
    if (capture && captureSize) capture[0] = 0;
    locationSeen = portalLocation = false;
    state = State::status;
    used = titleMatch = 0;
    metaBytes = remaining = received = statusCode = 0;
    sawCR = html = hasLength = chunked = foundTitle = false;
    failure = nullptr;
}

void Response::header()
{
    char *colon = strchr(line, ':');
    if (!colon || colon == line) { failure = "header"; return; }
    for (char *p = line; p < colon; ++p) {
        if (space(*p)) { failure = "header"; return; }
    }
    *colon = 0;
    char *value = trim(colon + 1);
    if (expect == Expect::connectivity && equals(line, "location")) {
        if (locationSeen) { failure = "duplicate-location"; return; }
        locationSeen = true;
        portalLocation = pointsToPortal(value, portalHost, portalAlias);
    } else if (expect == Expect::connectivity && statusCode != 204) {
        return; // Redirects and 511 are observations from headers only.
    } else if (equals(line, "content-length")) {
        if (hasLength || chunked || !bodySize(value, 10, remaining)) failure = "length";
        hasLength = true;
    } else if (equals(line, "transfer-encoding")) {
        if (chunked || hasLength || !equals(value, "chunked")) failure = "transfer-encoding";
        chunked = true;
    } else if (equals(line, "content-type")) {
        char *params = strchr(value, ';');
        if (params) *params = 0;
        html = equals(trim(value), "text/html");
    } else if (equals(line, "content-encoding") && !equals(value, "identity")) {
        failure = "content-encoding";
    }
}

void Response::handleLine()
{
    switch (state) {
    case State::status:
        if ((strncmp(line, "HTTP/1.1 ", 9) && strncmp(line, "HTTP/1.0 ", 9)) ||
            used < 12 || !decimal(line[9]) || !decimal(line[10]) || !decimal(line[11]) ||
            (line[12] && line[12] != ' ')) {
            failure = "status-line";
            return;
        }
        statusCode = (line[9] - '0') * 100 + (line[10] - '0') * 10 + line[11] - '0';
        if (expect != Expect::connectivity && statusCode != 200) failure = "status";
        state = State::headers;
        return;
    case State::headers:
        if (used) return header();
        if (expect == Expect::connectivity) {
            if (statusCode == 204 && (chunked || remaining)) failure = "unexpected-body";
            else state = State::done;
            return;
        }
        if (!html) { failure = "content-type"; return; }
        if (chunked) state = State::chunkSize;
        else if (!hasLength) state = State::untilClose;
        else if (remaining) state = State::fixed;
        else finishBody();
        return;
    case State::chunkSize: {
        char *ext = strchr(line, ';');
        if (ext) *ext = 0;
        if (!bodySize(trim(line), 16, remaining) || remaining > maxBody - received)
            failure = "chunk-size";
        else state = remaining ? State::chunk : State::trailers;
        return;
    }
    case State::chunkEnd:
        if (used) failure = "chunk-ending";
        state = State::chunkSize;
        return;
    case State::trailers:
        if (!used) finishBody();
        else if (!strchr(line, ':') || line[0] == ':' || space(line[0])) failure = "trailer";
        return;
    default: return;
    }
}

void Response::bodyByte(uint8_t byte)
{
    if (received == maxBody) { failure = "body-limit"; return; }
    if (capture) {
        if (!byte || received + 1 >= captureSize) { failure = "page-buffer"; return; }
        capture[received] = static_cast<char>(byte);
    }
    ++received;
    if (foundTitle) return;
    const char c = lower(byte);
    if (c == title[titleMatch]) {
        if (++titleMatch == sizeof title - 1) foundTitle = true;
    } else {
        titleMatch = c == title[0] ? 1u : 0u;
    }
}

void Response::finishBody()
{
    if (failure) return;
    if (capture && captureSize) capture[received] = 0;
    if (expect == Expect::loginResult || foundTitle) state = State::done;
    else failure = "page-title";
}

void Response::feed(const uint8_t *data, size_t size)
{
    for (size_t i = 0; i < size && !failure && !complete(); ++i) {
        const uint8_t c = data[i];
        if (state == State::fixed || state == State::chunk || state == State::untilClose) {
            bodyByte(c);
            if (state != State::untilClose && --remaining == 0) {
                if (state == State::fixed) finishBody();
                else state = State::chunkEnd;
            }
        } else if (++metaBytes > maxMetadata) {
            failure = "metadata-limit";
        } else if (sawCR) {
            if (c != '\n') { failure = "line-ending"; return; }
            line[used] = 0;
            handleLine();
            used = 0;
            sawCR = false;
        } else if (c == '\r') {
            sawCR = true;
        } else if (used == sizeof line - 1 || (c < 32 && c != '\t') || c == 127) {
            failure = "invalid-line";
        } else {
            line[used++] = char(c);
        }
    }
}

void Response::endOfStream()
{
    if (failure || complete()) return;
    if (state == State::untilClose) finishBody();
    else failure = "truncated";
}
}
