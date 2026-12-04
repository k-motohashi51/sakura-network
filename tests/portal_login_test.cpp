#include "portal_login.hpp"
#include "http_response.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
const std::string start = "<form name=loginbox METHOD='POST' action=\"/cgi-bin/laklogin\">";
const std::string fields =
    "<input type=hidden name=code value='A+B'>"
    "<input TYPE=text name=loginid><input type=password name=password>"
    "<input name=networkaccesstoken type=password><input type=ipaddr name=ipaddr value=10.4.3.2>"
    "<input name=action value=Login type=submit><input type=submit name=action value=Logout>";
portal::Form form;
bool parse(const std::string &text)
{
    std::vector<char> page(text.begin(), text.end());
    page.push_back(0);
    return portal::readForm(page.data(), form);
}
bool confirms(const std::string &text)
{
    std::vector<char> page(text.begin(), text.end());
    page.push_back(0);
    return portal::confirmed(page.data());
}
}

int main()
{
    assert(!parse("<base href='https://other.invalid'>" + start + fields + "</form>"));
    assert(!parse("<form method=POST action='https://other.invalid/cgi-bin/laklogin'>" + fields + "</form>"));
    assert(!parse("<form method=GET action=/cgi-bin/laklogin>" + fields + "</form>"));
    assert(!parse(start + fields));
    assert(!parse(start + fields + "<input type=hidden name=code value=b></form>"));
    assert(!parse(start + fields + "</form>" + start + fields + "</form>"));
    assert(!parse("<!--" + start + fields + "</form>-->"));
    assert(!parse("<script>" + start + fields + "</form></script>"));
    std::string bad = fields;
    bad.replace(bad.find("10.4.3.2"), 8, "10.0.2.999");
    assert(!parse(start + bad + "</form>"));
    assert(parse("<!DOCTYPE HTML><head><style>.x { color: red; }</style></head>" + start + fields + "</form>"));
    assert(!strcmp(form.station,"10.4.3.2") && !strcmp(form.code,"A+B"));
    char out[1536];
    const char *packet = "0012:4126 2b2f3d!";
    assert(portal::encodeSubmission(form, packet, out, sizeof out));
    assert(!strcmp(out, "code=%41%2B%42&loginid=%41%26&password=%2b%2f%3d&networkaccesstoken=&ipaddr=10.4.3.2&action=Login"));
    assert(!portal::encodeSubmission(form, packet, out, 16));
    assert(!portal::encodeSubmission(form, "0012:4126 2b3d!", out, sizeof out));
    assert(!portal::encodeSubmission(form, "0012:4126 2b3d?x!", out, sizeof out));
    assert(!portal::encodeSubmission(form, "0004: 00!", out, sizeof out));
    assert(confirms("<BODY><b>Authentisierung gelungen</b><BR>Verbindung wurde hergestellt<br>2026</body>"));
    assert(!confirms("<body>Authentisierung gelungen<!-- Verbindung wurde hergestellt --></body>"));
    assert(!confirms("<body><script>Authentisierung gelungen</script>Verbindung wurde hergestellt</body>"));
    assert(!confirms("<body><a>Zurück</a></body>"));

    http::Response r;
    char capture[16];
    const std::string headers = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: ";
    auto feed = [&](const std::string &s) {
        for (auto c : s) { uint8_t b = c; r.feed(&b, 1); }
    };
    r.reset(http::Expect::loginResult, capture, sizeof capture);
    feed(headers + "4\r\n\r\nabcd");
    assert(r.complete() && !strcmp(capture, "abcd"));
    r.reset(http::Expect::loginResult, capture, sizeof capture);
    feed(headers + "16\r\n\r\n0123456789abcdef");
    assert(r.error() && !r.complete());
    r.reset(http::Expect::loginResult, capture, sizeof capture);
    feed(headers + "4\r\n\r\nab");
    r.endOfStream();
    assert(r.error() && !r.complete());
    puts("Portal form, one-shot credential frame, response and success markers passed");
}
