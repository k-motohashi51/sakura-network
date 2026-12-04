#pragma once

#include <stddef.h>

namespace portal {
constexpr char submitPath[] = "/cgi-bin/laklogin";
constexpr size_t maxId = 64, maxPassword = 256;
constexpr size_t frameCapacity = sizeof("0000: !") + 2 * (maxId + maxPassword);
bool validCredentialFrame(const char *payload);
struct Form {
    char code[97];
    char station[16];
};
bool readForm(char *html, Form &form);
bool confirmed(char *html);
// USB payload contains two hex strings separated by a space and ends with '!'.
size_t encodeSubmission(const Form &form, const char *payload, char *out, size_t capacity);
}
