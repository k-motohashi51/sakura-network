#include <Arduino.h>
#include <rx63n/reboot.h>
#include <stdio.h>
#include <string.h>

#include "board_controls.hpp"
#include "check_schedule.hpp"
#include "credential_store.hpp"
#include "lcd_status.hpp"
#include "network_check.hpp"
#include "portal_login.hpp"
#include "rtc_clock.hpp"
#include "site_config.hpp"
#include "tls_probe.hpp"
#include "mbedtls/platform_util.h"

namespace {
schedule::DailyCheck dailyCheck;

void setCheckToday(const char *time)
{
    unsigned minute;
    rtc::Utc utc;
    if (!schedule::parseMinute(time, minute)) { Serial.println("SCHEDULE FAIL input"); return; }
    if (rtc::read(utc) != rtc::Status::ok) { Serial.println("SCHEDULE FAIL clock"); return; }
    const uint32_t local = schedule::berlinSeconds(utc);
    if (!dailyCheck.setToday(local, minute)) { Serial.println("SCHEDULE FAIL not-upcoming"); return; }
    Serial.print("SCHEDULE TODAY ");
    Serial.print(time);
    Serial.println(" Europe/Berlin");
}

void pollDailyCheck()
{
    static uint32_t lastPoll;
    const uint32_t now = millis();
    if (now - lastPoll < 250) return;
    lastPoll = now;
    rtc::Utc utc;
    if (rtc::read(utc) != rtc::Status::ok) return;
    const uint32_t local = schedule::berlinSeconds(utc);
    if (!dailyCheck.due(local, networkCheckBusy())) return;
    char line[64];
    snprintf(line, sizeof line, "SCHEDULE CHECK %02u:%02u Europe/Berlin",
             unsigned(local / 3600 % 24), unsigned(local / 60 % 60));
    Serial.println(line);
    wakeLcdStatus(now);
    startNetworkCheck(Check::scheduledLogin);
}

void printTime()
{
    rtc::Utc utc;
    switch (rtc::read(utc)) {
    case rtc::Status::unset: Serial.println("TIME UNSET"); return;
    case rtc::Status::hardwareError: Serial.println("TIME FAIL rtc"); return;
    case rtc::Status::ok: break;
    }
    char line[sizeof("TIME UTC 2099-12-31T23:59:59Z")];
    snprintf(line, sizeof line, "TIME UTC %04u-%02u-%02uT%02u:%02u:%02uZ",
             utc.year, utc.month, utc.day, utc.hour, utc.minute, utc.second);
    Serial.println(line);
}

void printRandomStatus()
{
    Serial.print("RNG ");
    Serial.print(tls::randomStatus());
    if (tls::generation()) {
        Serial.print(" generation=");
        Serial.print(static_cast<unsigned long>(tls::generation()));
    }
    Serial.println();
}

int hexDigit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void provisionRandom(const char *text)
{
    uint8_t seed[32]{};
    bool valid = strlen(text) == 2 * sizeof seed;
    for (size_t i = 0; valid && i < sizeof seed; ++i) {
        const int hi = hexDigit(text[2*i]), lo = hexDigit(text[2*i+1]);
        valid = hi >= 0 && lo >= 0;
        if (valid) seed[i] = static_cast<uint8_t>(hi * 16 + lo);
    }
    if (!valid) Serial.println("RNG FAIL input");
    else if (!tls::provision(seed)) Serial.println("RNG FAIL provision");
    else printRandomStatus();
    mbedtls_platform_zeroize(seed, sizeof seed);
}

void printSite()
{
    switch (site::status()) {
    case site::Status::ready:
        Serial.print("SITE ready ");
        Serial.println(site::host());
        return;
    case site::Status::empty: Serial.println("SITE empty"); return;
    case site::Status::incomplete: Serial.println("SITE incomplete"); return;
    case site::Status::occupied: Serial.println("SITE occupied"); return;
    default: Serial.println("SITE error");
    }
}

void changeSite(char *frame)
{
    if (networkCheckBusy()) { Serial.println("SITE FAIL busy"); return; }
    if (!frame) { Serial.println(site::clear()); return; }
    size_t size = strlen(frame);
    if (size < 7 || frame[4] != ':' || frame[size - 1] != '!') { Serial.println("SITE FAIL input"); return; }
    unsigned expected = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (frame[i] < '0' || frame[i] > '9') { Serial.println("SITE FAIL input"); return; }
        expected = expected * 10 + unsigned(frame[i] - '0');
    }
    if (expected != size - 6) { Serial.println("SITE FAIL input"); return; }
    frame[size - 1] = 0;
    Serial.println(site::save(frame + 5));
}

void printCredentialStatus()
{
    Serial.print("CRED ");
    Serial.println(credentials::statusName(credentials::inspect()));
}

void changeCredentials(const char *frame)
{
    if (networkCheckBusy()) { Serial.println("CRED FAIL busy"); return; }
    if (frame && !*site::host()) { Serial.println("CRED FAIL no-site"); return; }
    if (frame && !portal::validCredentialFrame(frame)) { Serial.println("CRED FAIL input"); return; }
    if (frame && credentials::inspect() != credentials::Status::empty) {
        Serial.println("CRED FAIL not-empty");
        return;
    }
    const bool ok = frame ? credentials::save(frame) : credentials::clear();
    if (ok) printCredentialStatus();
    else {
        credentials::inspect();
        Serial.println("CRED FAIL storage");
    }
}

void dispatch(char *command, bool invalid)
{
    if (invalid) {
        if (strncmp(command, "LOGIN DATA ", 11) == 0) submitLoginData("");
        if (strncmp(command, "SITE", 4) == 0) Serial.println("SITE FAIL input");
        if (strncmp(command, "CRED", 4) == 0) Serial.println("CRED FAIL input");
        if (strncmp(command, "TIME", 4) == 0) Serial.println("TIME FAIL input");
        if (strncmp(command, "RNG", 3) == 0) Serial.println("RNG FAIL input");
    } else if (!strncmp(command, "SCHEDULE TODAY ", 15)) {
        setCheckToday(command + 15);
    } else if (!strcmp(command, "SITE?")) {
        printSite();
    } else if (!strncmp(command, "SITE SET ", 9)) {
        changeSite(command + 9);
    } else if (!strcmp(command, "SITE CLEAR")) {
        changeSite(nullptr);
    } else if (!strcmp(command, "CRED?")) {
        printCredentialStatus();
    } else if (!strncmp(command, "CRED SAVE ", 10)) {
        changeCredentials(command + 10);
    } else if (!strcmp(command, "CRED CLEAR")) {
        changeCredentials(nullptr);
    } else if (strcmp(command, "PING") == 0) {
        Serial.println("PONG");
    } else if (strcmp(command, "REBOOT_FIRMWARE") == 0) {
        system_reboot(REBOOT_FIRMWARE);
    } else if (strcmp(command, "RUN") == 0) {
        startNetworkCheck(Check::portalPage);
    } else if (strcmp(command, "LOGIN") == 0) {
        startNetworkCheck(Check::manualLogin);
    } else if (!strncmp(command, "LOGIN DATA ", 11)) {
        submitLoginData(command + 11);
    } else if (!strcmp(command, "LOGIN CANCEL")) {
        cancelLogin();
    } else if (strcmp(command, "CHECK") == 0) {
        startNetworkCheck(Check::internetAccess);
    } else if (strcmp(command, "PREVIEW") == 0) {
        startNetworkCheck(Check::loginPreview);
    } else if (strcmp(command, "RNG?") == 0) {
        printRandomStatus();
    } else if (strncmp(command, "RNG INIT ", 9) == 0) {
        provisionRandom(command + 9);
    } else if (strcmp(command, "TIME?") == 0) {
        printTime();
    } else if (strcmp(command, "TIME") == 0 || strncmp(command, "TIME ", 5) == 0) {
        rtc::Utc utc;
        if (command[4] != ' ' || strlen(command + 5) > 10 || !rtc::fromUnix(command + 5, utc)) Serial.println("TIME FAIL input");
        else if (!rtc::set(utc)) Serial.println("TIME FAIL rtc");
        else printTime();
    }
}
} // namespace

void setup()
{
    Serial.begin(115200);
    rtc::begin();
    tls::init();
    site::load();
    credentials::inspect();
    initBoardControls();
    initLcdStatus();
}

void loop()
{
    static char command[sizeof("LOGIN DATA 0000: !") + 2 * (portal::maxId + portal::maxPassword)];
    static uint32_t lastByte;
    static size_t length = 0;
    static bool invalid = false;
    if (length && millis() - lastByte > 5000 &&
        (!strncmp(command, "LOGIN DATA ", 11) || !strncmp(command, "CRED SAVE ", 10))) {
        mbedtls_platform_zeroize(command, sizeof command);
        length = 0;
        invalid = true; // Discard the rest of the expired frame through its terminator.
    }
    while (Serial.available() > 0) {
        lastByte = millis();
        const int c = Serial.read();
        if (c < 0) break;
        if (c == '\r' || c == '\n') {
            if (length || invalid) {
                command[length] = '\0';
                dispatch(command, invalid);
                mbedtls_platform_zeroize(command, sizeof command);
                length = 0;
                invalid = false;
            }
        } else if (!invalid && c != 0 && length < sizeof command - 1) {
            command[length++] = static_cast<char>(c);
        } else {
            invalid = true; // Discard the remainder through the next line ending.
        }
    }
    pollBoardControls();
    pollNetworkCheck();
    pollDailyCheck();
    pollLcdStatus();
}
