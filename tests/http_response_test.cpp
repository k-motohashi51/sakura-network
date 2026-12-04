#include "http_response.hpp"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
const std::string html = "<html><TITLE>Lock-And-Key login</TITLE></html>";
const std::string headers = "HTTP/1.1 200 OK\r\nContent-Type: Text/HTML; charset=utf-8\r\n";
const std::string fixed = headers + "Content-Length: " + std::to_string(html.size()) + "\r\n\r\n";
const std::string chunks = headers + "Transfer-Encoding: Chunked\r\n\r\n";

void feed(http::Response &r, const std::string &data, size_t step)
{
    for (size_t i = 0; i < data.size(); i += step)
        r.feed(reinterpret_cast<const uint8_t *>(data.data() + i), std::min(step, data.size() - i));
}

void success(const std::string &wire, bool needsClose = false)
{
    http::Response r;
    for (size_t step = 1; step <= wire.size(); ++step) {
        r.reset();
        feed(r, wire, step);
        if (needsClose) { assert(!r.complete()); r.endOfStream(); }
        assert(!r.error() && r.complete() && r.status() == 200 && r.bodyBytes() == html.size());
    }
}

void probe(const std::string &wire, http::Signal expected,
           const char *primary = "portal.example.org", const char *alias = "alias.example.org")
{
    http::Response r;
    for (size_t step = 1; step <= wire.size(); ++step) {
        r.reset(http::Expect::connectivity, nullptr, 0, primary, alias);
        feed(r, wire, step);
        if (!r.complete()) r.endOfStream();
        assert(r.signal() == expected);
    }
}

void fails(const std::string &wire, const char *why, unsigned status = 200)
{
    http::Response r;
    r.reset();
    feed(r, wire, 1);
    r.endOfStream();
    assert(!r.complete() && r.error() && !strcmp(r.error(), why) && r.status() == status);
}
}

int main()
{
    success(fixed + html);
    success(headers + "\r\n" + html, true);
    std::string chunked = chunks;
    for (char c : html) chunked += std::string("1;foo=bar\r\n") + c + "\r\n";
    success(chunked + "0\r\nExample: end\r\n\r\n");
    fails(fixed + html.substr(0, html.size() - 1), "truncated");
    fails(chunked + "0\r\n", "truncated");
    fails(chunks + "zz\r\n", "chunk-size");
    fails(chunks + "1\r\nx!\r\n", "chunk-ending");
    fails(headers + "Content-Length: 0\r\n\r\n", "page-title");
    fails(headers + "\r\n<html>other page</html>", "page-title");
    fails("HTTP/1.1 302 Found\r\nLocation: /elsewhere\r\n\r\n", "status", 302);
    fails("HTTP/1.1 503 Unavailable\r\n\r\n", "status", 503);
    fails("HTTP/1.1 20\r\n", "status-line", 0);
    fails("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\n", "content-type");
    fails(headers + "Content-Encoding: gzip\r\n\r\n", "content-encoding");
    fails(headers + "Content-Length: 20\r\nTransfer-Encoding: chunked\r\n", "transfer-encoding");
    fails(headers + "Transfer-Encoding: chunked\r\nContent-Length: 20\r\n", "length");
    fails(headers + "Content-Length: 13000000000\r\n", "length");
    fails(chunks + "20001\r\n", "chunk-size");
    fails(headers + "\r\n" + std::string(131073, 'x'), "body-limit");
    fails(headers + "Foo: " + std::string(1024, 'x') + "\r\n", "invalid-line");
    std::string manyHeaders;
    for (int i = 0; i < 2048; ++i) manyHeaders += "X-Test: yes\r\n";
    fails(headers + manyHeaders, "metadata-limit");
    using http::Signal;
    probe("HTTP/1.1 204 No Content\r\n\r\n", Signal::noContent);
    probe("HTTP/1.1 204 No Content\r\n", Signal::unknown);
    probe("HTTP/1.1 204 No Content\r\nContent-Length: 1\r\n\r\n", Signal::unknown);
    probe("HTTP/1.1 204 No Content\r\nTransfer-Encoding: chunked\r\n\r\n", Signal::unknown);
    probe("HTTP/1.1 511 Network Authentication Required\r\n\r\n", Signal::authRequired);
    const std::string redirect = "HTTP/1.1 302 Found\r\nLocation: ";
    probe(redirect + "https://portal.example.org/cgi-bin/start\r\n\r\n", Signal::portalRedirect);
    probe(redirect + "https://portal.example.org/\r\n\r\n", Signal::unknown, "", "");
    probe(redirect + "https://alias.example.org/\r\n\r\n", Signal::unknown, "portal.example.org", "");
    probe(redirect + "https://other.example.org/\r\n\r\n", Signal::portalRedirect, "other.example.org", "");
    probe(redirect + "HTTP://ALIAS.EXAMPLE.ORG:80/\r\n\r\n", Signal::portalRedirect);
    probe(redirect + "https://alias.example.org:8080/\r\n\r\n", Signal::unknown);
    probe(redirect + "https://alias.example.org.example.org/\r\n\r\n", Signal::unknown);
    probe(redirect + "https://alias.example.org@example.org/\r\n\r\n", Signal::unknown);
    probe(redirect + "/somewhere\r\n\r\n", Signal::unknown);
    probe(redirect + "https://alias.example.org/\r\nLocation: /other\r\n\r\n", Signal::unknown);
    probe("HTTP/1.1 500 Error\r\nLocation: https://alias.example.org/\r\n\r\n", Signal::unknown);
    probe(fixed + html, Signal::unknown);
    puts("HTTP response tests passed");
}
