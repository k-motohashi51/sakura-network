#include <Arduino.h>
#include <string.h>

#include "arduino/lib/SPI/SPI.h"
#include "lcd_font.hpp"
#include "credential_store.hpp"
#include "lcd_status.hpp"
#include "network_check.hpp"

namespace {
constexpr int chipSelect = 10, dataCommand = 9, resetPin = 8;
constexpr int backlightPin = 6; // MSP2807 LED input, active high.
constexpr uint32_t standbyMs = 3 * 60 * 1000UL, sleepTransitionMs = 150;
constexpr int width = 320;
constexpr uint16_t background = 0x0842, heading = 0x1269, divider = 0x2249;
constexpr uint16_t white = 0xffff, muted = 0x9d55, cyan = 0x6e9d;
constexpr uint16_t green = 0x77d2, amber = 0xfda8;

enum Row { header, status, link, dhcp, ntp, dns, https, http, footer, rowCount };
constexpr int top[] = {0, 32, 78, 100, 122, 144, 166, 188, 210, 240};
constexpr const char *labels[] = {"LINK", "DHCP", "NTP", "DNS", "HTTPS", "HTTP"};
struct Caption { const char *text; uint16_t color; };

uint16_t pixels[width];
AccessReport::Detail painted[rowCount]{};
int currentRow, scanY;
uint16_t ink;
bool painting;
enum class Panel { on, standby, wakeRequested, starting };
Panel panel = Panel::on;
uint32_t lastActivity, sleepCommandAt, nextRefresh;

void command(uint8_t value, const uint8_t *data = nullptr, size_t count = 0)
{
    digitalWrite(chipSelect, LOW);
    digitalWrite(dataCommand, LOW);
    SPI.transfer(value);
    digitalWrite(dataCommand, HIGH);
    for (size_t i = 0; i < count; ++i) SPI.transfer(data[i]);
    digitalWrite(chipSelect, HIGH);
}

void initPanel()
{
    pinMode(chipSelect, OUTPUT);
    pinMode(dataCommand, OUTPUT);
    pinMode(resetPin, OUTPUT);
    digitalWrite(chipSelect, HIGH);
    digitalWrite(dataCommand, HIGH);
    SPI.begin();
    SPI.setClockDivider(SPI_CLOCK_DIV2);
    SPI.setBitOrder(MSBFIRST);
    SPI.setDataMode(SPI_MODE0);

    digitalWrite(resetPin, HIGH);
    delay(10);
    digitalWrite(resetPin, LOW);
    delay(20);
    digitalWrite(resetPin, HIGH);
    delay(150);
    command(0x01);
    delay(150);

    // ILI9341 sequence and landscape orientation used by sakura-minecraft.
    constexpr struct { uint8_t cmd, count, data[3]; } settings[] = {
        {0xc0, 1, {0x23}}, {0xc1, 1, {0x10}}, {0xc5, 2, {0x3e, 0x28}},
        {0xc7, 1, {0x86}}, {0x36, 1, {0x28}}, {0x3a, 1, {0x55}},
        {0xb1, 2, {0x00, 0x18}}, {0xb6, 3, {0x08, 0x82, 0x27}},
        {0xf2, 1, {0x00}}, {0x26, 1, {0x01}}
    };
    for (const auto &s : settings) command(s.cmd, s.data, s.count);
    command(0x11); // Sleep out
    delay(150);
    command(0x29); // Display on
    delay(50);

    const uint8_t columns[] = {0, 0, (width - 1) >> 8, (width - 1) & 255};
    command(0x2a, columns, sizeof columns);
}

void writeScanline(int y)
{
    const uint8_t page[] = {0, uint8_t(y), 0, uint8_t(y)};
    command(0x2b, page, sizeof page);
    command(0x2c);
    digitalWrite(chipSelect, LOW);
    for (uint16_t pixel : pixels) {
        SPI.transfer(pixel >> 8);
        SPI.transfer(pixel & 255);
    }
    digitalWrite(chipSelect, HIGH);
}

Caption caption(int row, const AccessReport &r)
{
    switch (row) {
    case header:
        switch (credentials::lastStatus()) {
        case credentials::Status::stored: return {"SAKURA NET   LOGIN SAVED", white};
        case credentials::Status::legacy: return {"SAKURA NET   RE-ENROLL", white};
        case credentials::Status::empty: return {"SAKURA NET   LOGIN EMPTY", white};
        default: return {"SAKURA NET   STORE ERROR", amber};
        }
    case status:
        switch (r.state) {
        case AccessState::untested: return {"READY", white};
        case AccessState::checking: return {"CHECKING", cyan};
        case AccessState::online:   return {"ONLINE", green};
        case AccessState::captive:  return {"CAPTIVE", amber};
        case AccessState::wouldLogin: return {"WOULD LOGIN", amber};
        case AccessState::unknown:  return {"UNKNOWN", amber};
        }
        break;
    case link: return {r.link, white};
    case dhcp: return {r.dhcp, white};
    case ntp:  return {ntpDisplay(), white};
    case dns:  return {r.dns, white};
    case https: return {r.https, white};
    case http: return {r.http, white};
    case footer: return {loginDisplay() ? loginDisplay() : "TAP CHECK  HOLD 2S LOGIN", muted};
    }
    return {"-", muted};
}

void textScanline(int x, const char *text, int scale, int localY, int height, uint16_t color)
{
    const int glyphY = localY - (height - 7 * scale) / 2;
    if (glyphY < 0 || glyphY >= 7 * scale) return;
    for (; *text && x + 5 * scale <= width; ++text, x += 6 * scale) {
        char c = *text;
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        const uint8_t bits = getGlyph(c)[glyphY / scale];
        for (int col = 0; col < 5; ++col) {
            if (bits & (0x10 >> col)) {
                for (int dx = 0; dx < scale; ++dx) pixels[x + col * scale + dx] = color;
            }
        }
    }
}

void drawLine()
{
    const int y = scanY - top[currentRow];
    const int height = top[currentRow + 1] - top[currentRow];
    const uint16_t fill = currentRow == header ? heading : y == height - 1 ? divider : background;
    for (auto &pixel : pixels) pixel = fill;
    const char *text = painted[currentRow];
    if (currentRow >= link && currentRow <= http) {
        textScanline(10, labels[currentRow - link], 2, y, height, muted);
        textScanline(82, text, strlen(text) <= 19 ? 2 : 1, y, height, ink);
    } else {
        textScanline(10, text, currentRow == status ? 4 : 2, y, height, ink);
    }
    writeScanline(scanY);
}
} // namespace

void initLcdStatus()
{
    pinMode(backlightPin, OUTPUT);
    digitalWrite(backlightPin, LOW);
    initPanel();
    digitalWrite(backlightPin, HIGH);
    lastActivity = millis();
    nextRefresh = lastActivity;
}

bool wakeLcdStatus(uint32_t now)
{
    lastActivity = now;
    if (panel == Panel::standby) panel = Panel::wakeRequested;
    return panel != Panel::on;
}

void pollLcdStatus()
{
    const uint32_t now = millis();
    if (networkCheckBusy()) wakeLcdStatus(now);
    // Let USB, the network and the scheduler run while the ILI9341 changes power mode.
    if (panel == Panel::wakeRequested || panel == Panel::starting) {
        if (now - sleepCommandAt < sleepTransitionMs) return;
        if (panel == Panel::wakeRequested) {
            command(0x11); // Sleep out
            sleepCommandAt = now;
            panel = Panel::starting;
        } else {
            command(0x29); // Display on
            memset(painted, 0, sizeof painted);
            currentRow = header;
            digitalWrite(backlightPin, HIGH);
            panel = Panel::on;
            Serial.println("LCD AWAKE");
        }
        return;
    }
    // One scanline per loop leaves USB, the button and the Ethernet stack time to run.
    if (!painting) {
        if (int32_t(now - nextRefresh) < 0) return;
        for (int checked = 0; checked < rowCount; ++checked) {
            Caption next = caption(currentRow, accessReport());
            if (!*next.text) next.text = "-";
            if (strcmp(next.text, painted[currentRow]) != 0) {
                if (wakeLcdStatus(now)) return;
                strcpy(painted[currentRow], next.text);
                ink = next.color;
                scanY = top[currentRow];
                painting = true;
                break;
            }
            currentRow = (currentRow + 1) % rowCount;
        }
        if (!painting) {
            nextRefresh = now + 20;
            if (panel == Panel::on && now - lastActivity >= standbyMs) {
                digitalWrite(backlightPin, LOW);
                command(0x28); // Display off
                command(0x10); // Sleep in
                sleepCommandAt = now;
                panel = Panel::standby;
                Serial.println("LCD STANDBY");
            }
            return;
        }
    }
    drawLine();
    if (++scanY == top[currentRow + 1]) {
        currentRow = (currentRow + 1) % rowCount;
        painting = false;
    }
}
