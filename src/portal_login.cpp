#include "portal_login.hpp"

#include <stdio.h>
#include <string.h>
#include <strings.h>

namespace {
bool space(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f'; }
bool same(const char *a, const char *b) { return a && strcasecmp(a, b) == 0; }

char *tagEnd(char *p)
{
    char quote = 0;
    for (; *p; ++p) {
        if (quote) { if (*p == quote) quote = 0; }
        else if (*p == '"' || *p == '\'') quote = *p;
        else if (*p == '>') return p;
    }
    return nullptr;
}

bool tagIs(const char *p, const char *name)
{
    const size_t n = strlen(name);
    return !strncasecmp(p, name, n) && (p[n] == 0 || p[n] == '>' || p[n] == '/' || space(p[n]));
}

// Skip non-displayed blocks so their examples or strings cannot supply a form or success message.
char *afterHidden(char *p)
{
    if (!strncmp(p, "<!--", 4)) {
        char *end = strstr(p + 4, "-->");
        return end ? end + 3 : nullptr;
    }
    const char *name = tagIs(p + 1, "script") ? "/script" : tagIs(p + 1, "style") ? "/style" : nullptr;
    if (!name) return p;
    char *end = tagEnd(p + 1);
    while (end && (end = strchr(end + 1, '<'))) {
        if (tagIs(end + 1, name)) {
            end = strchr(end, '>');
            return end ? end + 1 : nullptr;
        }
    }
    return nullptr;
}

struct Attributes {
    const char *names[24], *values[24];
    unsigned count = 0;
    const char *get(const char *key) const
    {
        for (unsigned i = 0; i < count; ++i) if (same(names[i], key)) return values[i];
        return nullptr;
    }

    bool parse(char *p)
    {
        while (*p) {
            while (space(*p)) ++p;
            if (!*p || !strcmp(p, "/")) break;
            char *name = p;
            while (*p && !space(*p) && *p != '=') ++p;
            if (name == p || count == 24) return false;
            const char sep = *p;
            if (sep) *p++ = 0;
            while (space(*p)) ++p;
            const char *value = "";
            if (sep == '=' || *p == '=') {
                if (sep != '=') ++p;
                while (space(*p)) ++p;
                if (*p == '"' || *p == '\'') {
                    const char quote = *p++;
                    value = p;
                    p = strchr(p, quote);
                    if (!p) return false;
                    *p++ = 0;
                } else {
                    value = p;
                    while (*p && !space(*p)) ++p;
                    if (*p) *p++ = 0;
                }
            }
            if (get(name)) return false;
            names[count] = name;
            values[count++] = value;
        }
        return true;
    }
};

bool ipv4(const char *p)
{
    if (!p) return false;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned n = 0, digits = 0;
        while (*p >= '0' && *p <= '9') { n = n * 10 + unsigned(*p++ - '0'); if (++digits > 3) return false; }
        if (!digits || n > 255) return false;
        if (i < 3 && *p++ != '.') return false;
    }
    return !*p;
}

enum Fields { code = 1, station = 2, id = 4, password = 8, login = 16, token = 32 };
bool input(const Attributes &a, portal::Form &form, unsigned &fields)
{
    const char *name = a.get("name"), *type = a.get("type"), *v = a.get("value");
    if (!name || a.get("disabled")) return true;
    if (a.get("form") || a.get("formaction") || a.get("formmethod") || a.get("formenctype")) return false;
    unsigned field;
    if (!strcmp(name, "code") && same(type, "hidden")) {
        if (!v || !*v || strlen(v) >= sizeof form.code || strchr(v, '&')) return false;
        strcpy(form.code, v);
        field = code;
    } else if (!strcmp(name, "ipaddr") && (same(type, "ipaddr") || same(type, "text"))) {
        if (!ipv4(v)) return false;
        strcpy(form.station, v);
        field = station;
    } else if (!strcmp(name, "loginid") && same(type, "text")) field = id;
    else if (!strcmp(name, "password") && same(type, "password")) field = password;
    else if (!strcmp(name, "networkaccesstoken") && same(type, "password")) field = token;
    else if (!strcmp(name, "action") && same(type, "submit") && v) {
        if (!strcmp(v, "Logout")) return true;
        if (strcmp(v, "Login")) return false;
        field = login;
    } else return false;
    if (fields & field) return false;
    fields |= field;
    return true;
}

bool hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
}

namespace portal {
bool readForm(char *html, Form &form)
{
    form = {};
    bool inForm = false, closed = false;
    unsigned fields = 0;
    char *p = html;
    while ((p = strchr(p, '<'))) {
        char *next = afterHidden(p);
        if (!next) return false;
        if (next != p) { p = next; continue; }
        char *tag = p + 1;
        char *end = tagEnd(tag);
        if (!end) return false;
        *end = 0;
        p = end + 1;
        if (tagIs(tag, "base")) return false;
        if (tagIs(tag, "/form")) {
            if (!inForm) return false;
            inForm = false;
            closed = true;
        } else if (tagIs(tag, "form")) {
            Attributes a;
            if (inForm || closed || !a.parse(tag + 4) || !same(a.get("method"), "post")) return false;
            const char *action = a.get("action"), *encoding = a.get("enctype");
            if (!action || strcmp(action, submitPath) || (encoding && !same(encoding, "application/x-www-form-urlencoded"))) return false;
            inForm = true;
        } else if (inForm && tagIs(tag, "input")) {
            Attributes a;
            if (!a.parse(tag + 5) || !input(a, form, fields)) return false;
        }
    }
    return closed && !inForm && fields == (code | station | id | password | login | token);
}

bool confirmed(char *html)
{
    char *out = html, *p = html;
    bool gap = false, body = false;
    while (*p) {
        if (*p == '<') {
            char *next = afterHidden(p);
            if (!next) return false;
            if (next == p) {
                if (tagIs(p + 1, "body")) body = true;
                if (tagIs(p + 1, "/body")) break;
                next = tagEnd(p + 1);
                if (!next) return false;
                ++next;
            }
            p = next;
            gap = true;
        } else if (!body || space(*p)) { ++p; gap = true; }
        else {
            if (gap && out != html) *out++ = ' ';
            gap = false;
            *out++ = *p++;
        }
    }
    *out = 0;
    return strstr(html, "Authentisierung gelungen") && strstr(html, "Verbindung wurde hergestellt");
}

bool validCredentialFrame(const char *payload)
{
    // A dropped USB packet or partial line must never become a different password.
    if (strlen(payload) < 6 || payload[4] != ':') return false;
    unsigned expected = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (payload[i] < '0' || payload[i] > '9') return false;
        expected = 10 * expected + unsigned(payload[i] - '0');
    }
    payload += 5;
    if (strlen(payload) != expected) return false;
    const char *split = strchr(payload, ' ');
    const size_t all = strlen(payload);
    if (!split || !all || payload[all - 1] != '!') return false;
    const size_t idLen = split - payload, passLen = all - idLen - 2;
    if (!idLen || !passLen || idLen % 2 || passLen % 2 || idLen > 2 * maxId || passLen > 2 * maxPassword) return false;
    for (size_t i = 0; i < all - 1; ++i) {
        if (payload + i != split && !hex(payload[i])) return false;
    }
    return true;
}

size_t encodeSubmission(const Form &form, const char *payload, char *out, size_t capacity)
{
    if (!validCredentialFrame(payload) || !ipv4(form.station) || !form.code[0]) return 0;
    payload += 5;
    const char *split = strchr(payload, ' ');
    const size_t idLen = split - payload, passLen = strlen(split + 1) - 1;
    // Encode every byte as %HH. USB input can never introduce another form field.
    const char alphabet[] = "0123456789ABCDEF";
    size_t n = 0;
    auto append = [&](const char *s) {
        size_t len = strlen(s);
        if (n + len >= capacity) return false;
        memcpy(out + n, s, len); n += len;
        return true;
    };
    auto encoded = [&](const char *s, size_t bytes) {
        for (size_t i = 0; i < bytes; i += 2) {
            if (n + 3 >= capacity) return false;
            out[n++] = '%'; out[n++] = s[i]; out[n++] = s[i+1];
        }
        return true;
    };
    if (!append("code=")) return 0;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(form.code); *p; ++p) {
        char part[] = {'%', alphabet[*p >> 4], alphabet[*p & 15], 0};
        if (!append(part)) return 0;
    }
    if (!append("&loginid=") || !encoded(payload, idLen) || !append("&password=") ||
        !encoded(split + 1, passLen) || !append("&networkaccesstoken=&ipaddr=") ||
        !append(form.station) || !append("&action=Login")) return 0;
    out[n] = 0;
    return n;
}
}
