#include <Arduino.h>
#include <stdio.h>

#include "arp.hpp"
#include "dhcp_packet.hpp"
#include "dns.hpp"
#include "http_response.hpp"
#include "network_check.hpp"
#include "portal_login.hpp"
#include "sntp.hpp"
#include "credential_store.hpp"
#include "site_config.hpp"
#include "mbedtls/platform_util.h"
#include "tcp_probe.hpp"
#include "tls_probe.hpp"

extern "C" {
#include "arduino/lib/Ethernet/utility/driver/r_ether.h"
}

namespace {

// Locally administered unicast address for this board on the router's LAN.
constexpr uint8_t mac[] = {0x02, 0x53, 0x41, 0x4b, 0x2a, 0x71};
constexpr uint32_t pollLinkMs = 100;
constexpr uint32_t linkStableMs = 500;
constexpr uint32_t linkTimeoutMs = 8000;
constexpr uint32_t retryMs = 4000;
constexpr uint32_t replyTimeoutMs = 10000;

enum class Phase { idle, link, offer, ack, startDns, arp, dns, ntp, startPreviewStep, connecting, handshake, httpWrite, httpRead, peerClose, tlsClose, closing, startPlainProbe };
Phase phase = Phase::idle;
AccessReport report{};
AccessReport::Detail *activeDetail; // Null outside a check or once its last result is recorded.
enum class Link { unobserved, down, settling, up };
Link link = Link::unobserved;
bool opened, checkOnLinkUp;
uint32_t linkUpSince, lastOpenAttempt = 0u - retryMs;
uint32_t lastLinkCheck, phaseStarted, dhcpStarted, lastSend, xid;
dhcp::Reply offer, lease;
arp::Peer nextHop;
dns::Query query;
constexpr unsigned timeHostCount = site::maxNtp;
unsigned timeHost = timeHostCount;
bool timeAttempted;
const char *ntpCaption = "-";
sntp::Cookie ntpCookie;
wire::Endpoint udpPeer;
Phase afterArp;
enum class Target { portalPage, form, previewForm, post, externalTls, externalHttp };
enum class Preview { off, firstProbe, secondProbe, form };
Preview preview = Preview::off;
AccessReport::Detail previewError{};
enum class Login { idle, precheck, scheduledCheck, form, input, post, recheck };
Login login = Login::idle;
bool useStoredLogin;
const char *loginCaption;
bool nextLoginStep, formReady, postStarted, postConfirmed;
uint32_t inputStarted;
portal::Form form;
char page[12 * 1024];
char postBody[1536];
size_t postSize;

Target target;
http::Signal signal;
bool peerNotified;
constexpr char probeHost[] = "firefox-portal-detection.com";

bool external() { return target == Target::externalTls || target == Target::externalHttp; }
bool readingForm() { return target == Target::form || target == Target::previewForm; }
const char *host() { return external() ? probeHost : site::host(); }
uint16_t peerPort() { return target == Target::externalHttp ? 80 : 443; }

char request[512];
size_t requestSize, sent;
uint8_t readBuffer[512];
http::Response response;
uint16_t clientPort;
uint32_t queryNonce, tcpAddress;

bool checkingTcp()
{
    return phase >= Phase::connecting; // All later phases own the T4 connection.
}

bool exchangingUdp()
{
    return phase == Phase::arp || phase == Phase::dns || phase == Phase::ntp;
}

void clearLoginData()
{
    mbedtls_platform_zeroize(postBody, sizeof postBody);
    postSize = 0;
    mbedtls_platform_zeroize(&form, sizeof form);
    mbedtls_platform_zeroize(page, sizeof page);
    mbedtls_platform_zeroize(readBuffer, sizeof readBuffer);
}

void endLogin(const char *line)
{
    if (!strcmp(line, "LOGIN DONE"))
        loginCaption = !postConfirmed ? "LOGIN UNCONFIRMED" : report.state == AccessState::online ? "LOGIN OK" : "CHECK UNCONFIRMED";
    else if (!strcmp(line, "LOGIN SKIP already-online")) loginCaption = "ALREADY ONLINE";
    else loginCaption = line;
    clearLoginData();
    useStoredLogin = false;
    nextLoginStep = false;
    login = Login::idle;
    Serial.println(line);
}

void scheduleLogin(Login stage)
{
    login = stage;
    if (stage == Login::form) loginCaption = "GET LOGIN FORM";
    if (stage == Login::post) loginCaption = "SENDING LOGIN";
    if (stage == Login::recheck) loginCaption = "VERIFYING ACCESS";
    nextLoginStep = true; // Start after the current DMA frame and T4 connection are released.
}

void queueStoredSubmission()
{
    postSize = credentials::encode(form, postBody, sizeof postBody);
    if (!postSize) return endLogin("LOGIN FAIL saved-data");
    mbedtls_platform_zeroize(&form, sizeof form);
    scheduleLogin(Login::post);
}

void detail(const char *text, const char *reason = nullptr)
{
    if (!activeDetail) return;
    snprintf(*activeDetail, sizeof *activeDetail, "%s%s%s", text, reason ? " " : "", reason ? reason : "");
}

void addressDetail(uint32_t address)
{
    if (!activeDetail) return;
    snprintf(*activeDetail, sizeof *activeDetail, "%u.%u.%u.%u",
             unsigned(address >> 24), unsigned((address >> 16) & 255),
             unsigned((address >> 8) & 255), unsigned(address & 255));
}

void reportAccess(AccessState outcome, const char *line)
{
    report.state = outcome;
    Serial.println(line);
}

// Keep the first cause when socket shutdown produces additional messages.
void rememberPreviewError(const char *error, const char *reason = nullptr)
{
    if (preview == Preview::off || previewError[0]) return;
    snprintf(previewError, sizeof previewError, "%s%s%s", error, reason ? " " : "", reason ? reason : "");
}

void endPreview(AccessState outcome, const char *reason)
{
    const bool scheduled = login == Login::scheduledCheck;
    const bool fetchedForm = preview == Preview::form;
    Serial.print(scheduled ? "SCHEDULE " : "PREVIEW ");
    report.state = outcome;
    if (outcome == AccessState::unknown) {
        rememberPreviewError(reason);
        loginCaption = previewError;
        Serial.print("UNKNOWN ");
        Serial.println(previewError);
    } else {
        loginCaption = scheduled ? nullptr : "PREVIEW ONLY";
        if (scheduled && outcome == AccessState::online) loginCaption = "ALREADY ONLINE";
        Serial.println(outcome == AccessState::online ? "ONLINE" : "WOULD LOGIN");
    }
    preview = Preview::off;
    login = Login::idle;
    // Only the timer may use this verified form. PREVIEW always discards it.
    if (scheduled && outcome == AccessState::wouldLogin) {
        const auto status = credentials::lastStatus();
        if (status == credentials::Status::stored) return queueStoredSubmission();
        if (status != credentials::Status::empty) return endLogin("LOGIN FAIL saved-data");
        Serial.println("SCHEDULE SKIP no-saved-login");
        loginCaption = "NO SAVED LOGIN";
    }
    if (fetchedForm) clearLoginData();
}

void stopNetwork()
{
    activeDetail = nullptr;
    if (checkingTcp()) {
        tcp::stop();
        tls::freeConnection();
    }
    phase = Phase::idle;
}

void finish(const char *result)
{
    if (result) detail(result);
    const bool hadPeer = checkingTcp();
    stopNetwork();
    if (result) Serial.println(result);
    if (target == Target::previewForm) {
        if (formReady && !previewError[0]) return endPreview(AccessState::wouldLogin, nullptr);
        return endPreview(AccessState::unknown, result ? result : "PORTAL FAIL");
    }
    if (target == Target::portalPage) return;
    if (target == Target::form) {
        if (!formReady) return endLogin("LOGIN FAIL form");
        if (useStoredLogin) return queueStoredSubmission();
        loginCaption = "WAITING FOR USB";
        login = Login::input;
        inputStarted = millis();
        Serial.println("LOGIN READY credentials");
        return;
    }
    if (target == Target::post) {
        clearLoginData();
        if (!postStarted) return endLogin("LOGIN FAIL before-post");
        Serial.println(postConfirmed ? "LOGIN OK" : "LOGIN UNCONFIRMED response");
        return scheduleLogin(Login::recheck);
    }
    if (target == Target::externalTls && signal == http::Signal::noContent) {
        reportAccess(AccessState::online, "ACCESS ONLINE https-204");
        if (preview != Preview::off) return endPreview(AccessState::online, nullptr);
        if (login == Login::precheck) return endLogin("LOGIN SKIP already-online");
    } else if (preview != Preview::off && (!hadPeer || previewError[0])) {
        return endPreview(AccessState::unknown, result ? result : "PROBE FAIL");
    } else if (target == Target::externalTls && hadPeer && g_ether_TransferEnableFlag == ETHER_FLAG_ON) {
        // The TLS probe did not establish connectivity. Look for an explicit portal signal on port 80.
        target = Target::externalHttp;
        activeDetail = &report.http;
        detail("WAIT");
        signal = http::Signal::unknown;
        phase = Phase::startPlainProbe;
        return;
    } else if (preview != Preview::off) {
        preview = preview == Preview::firstProbe ? Preview::secondProbe : Preview::form;
        phase = Phase::startPreviewStep; // Release the RX descriptor before opening the next connection.
        return;
    } else if (target == Target::externalHttp && signal == http::Signal::portalRedirect) {
        reportAccess(AccessState::captive, "ACCESS CAPTIVE portal-redirect");
    } else if (target == Target::externalHttp && signal == http::Signal::authRequired) {
        reportAccess(AccessState::captive, "ACCESS CAPTIVE http-511");
    } else {
        reportAccess(AccessState::unknown, "ACCESS UNKNOWN");
    }
    if (login == Login::precheck) {
        if (useStoredLogin && credentials::inspect() != credentials::Status::stored)
            return endLogin("LOGIN FAIL no-saved-login");
        scheduleLogin(Login::form);
    }
    if (login == Login::recheck) endLogin("LOGIN DONE");
}

void printAddress(uint32_t address)
{
    for (int shift = 24; shift >= 0; shift -= 8) {
        if (shift != 24) Serial.print('.');
        Serial.print(uint8_t(address >> shift), DEC);
    }
}

void printDhcpOption(uint32_t address)
{
    if (address) printAddress(address);
    else Serial.print("none");
}

void resumeAfterNtp(const char *caption)
{
    ntpCaption = caption;
    timeHost = timeHostCount;
    phase = Phase::startDns;
}

void udpFailure(const char *reason)
{
    if (timeHost == timeHostCount) return finish(reason);
    Serial.print(site::ntp(timeHost));
    Serial.print("  ");
    Serial.println(reason);
    if (++timeHost < timeHostCount && *site::ntp(timeHost)) {
        phase = Phase::startDns;
        return;
    }
    Serial.println("NTP FAIL no-time");
    resumeAfterNtp("FAILED");
}

void sendCurrent(uint32_t now)
{
    void *buffer = nullptr;
    uint16_t capacity = 0;
    const int32_t rc = R_ETHER_Write_ZC2_GetBuf(0, &buffer, &capacity);
    if (rc == R_ETHER_ERROR_TACT) return; // A previous frame still owns the TX descriptor.
    if (rc == R_ETHER_OK) {
        uint8_t *frame = static_cast<uint8_t *>(buffer);
        size_t size = 0;
        if (phase == Phase::arp) {
            size = arp::write(frame, capacity, arp::request, mac, lease.address, nextHop);
        } else if (phase == Phase::dns || phase == Phase::ntp) {
            if (capacity >= wire::udpPayloadOffset) {
                uint8_t *payload = frame + wire::udpPayloadOffset;
                const size_t room = capacity - wire::udpPayloadOffset;
                const size_t n = phase == Phase::ntp ? sntp::writeRequest(payload, room, ntpCookie)
                                                     : dns::writeQuery(payload, room, query);
                if (n) size = wire::writeUdpHeader(frame, n, mac, nextHop.mac,
                                                   {lease.address, clientPort}, udpPeer);
            }
        } else {
            size = dhcp::buildRequest(frame, capacity, mac, xid, phase == Phase::ack ? &offer : nullptr,
                                      (now - dhcpStarted) / 1000);
        }
        if (size && R_ETHER_Write_ZC2_SetBuf(0, size) == R_ETHER_OK) {
            lastSend = now;
            return;
        }
    }
    if (exchangingUdp()) udpFailure(afterArp == Phase::ntp ? "NTP FAIL tx" : "DNS FAIL tx");
    else finish("DHCP FAIL tx");
}

void refreshQueryId()
{
    // Mix observed ACK/response timing across runs. Each new question gets its own ID and port.
    queryNonce += uint32_t(micros()) + 0x9e3779b9u;
    queryNonce ^= queryNonce << 13;
    queryNonce ^= queryNonce >> 17;
    queryNonce ^= queryNonce << 5;
    query.id = uint16_t(queryNonce);
    clientPort = 49152 + ((queryNonce >> 16) & 0x3fff);
}

void startUdp(wire::Endpoint peer, Phase protocol, uint32_t now)
{
    udpPeer = peer;
    afterArp = protocol;
    if (peer.ip == lease.gateway || (lease.mask && ((lease.address ^ peer.ip) & lease.mask) == 0)) {
        nextHop.ip = peer.ip;
    } else {
        if (!lease.mask) return udpFailure(protocol == Phase::dns ? "DNS FAIL no-subnet-mask" : "NTP FAIL no-subnet-mask");
        if (!lease.gateway) return udpFailure(protocol == Phase::dns ? "DNS FAIL no-gateway" : "NTP FAIL no-gateway");
        nextHop.ip = lease.gateway;
    }
    phase = Phase::arp;
    phaseStarted = now;
    lastSend = now - retryMs;
}

void startDns(uint32_t now)
{
    if (preview != Preview::off && timeHost == timeHostCount) {
        rtc::Utc utc;
        const auto status = rtc::read(utc);
        if (status != rtc::Status::ok) return finish(status == rtc::Status::unset ? "TLS FAIL time-unset" : "TLS FAIL rtc");
    }
    const char *name = timeHost < timeHostCount ? site::ntp(timeHost) : host();
    if (external() && timeHost == timeHostCount) {
        activeDetail = &report.dns;
        detail("WAIT");
    }
    if (!lease.dns) return udpFailure("DNS FAIL no-server");
    Serial.print("DNS WAIT  server=");
    printAddress(lease.dns);
    Serial.print("  host=");
    Serial.println(name);
    strcpy(query.name, name);
    query.aliases = 0;
    refreshQueryId();
    startUdp({lease.dns, 53}, Phase::dns, now);
}

void printTcpPeer(const char *label)
{
    Serial.print(label);
    printAddress(tcpAddress);
    Serial.print(':');
    Serial.println(peerPort());
}

void closeConnection(uint32_t now)
{
    phase = Phase::closing;
    phaseStarted = now;
    const auto rc = tcp::close();
    if (rc != tcp::Result::pending) finish(rc == tcp::Result::ok ? "TCP CLOSED" : "TCP FAIL close");
}

void tlsFailure(const char *reason, uint32_t now)
{
    if (phase == Phase::handshake) rememberPreviewError("TLS FAIL", reason);
    detail("TLS FAIL", reason);
    activeDetail = nullptr;
    Serial.print("TLS FAIL ");
    Serial.print(reason);
    if (tls::code()) {
        Serial.print(" code=");
        Serial.print(tls::code());
    }
    Serial.println();
    closeConnection(now);
}

void startHttp(uint32_t now)
{
    detail("GET");
    const char *path = external() ? "/generate_204" : target == Target::portalPage ? "/cgi-bin/start?nocheck=1" : "/cgi-bin/start";
    int n;
    if (target == Target::post) {
        n = snprintf(request, sizeof request, "POST %s HTTP/1.1\r\nHost: %s\r\n"
                     "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: %u\r\n"
                     "Accept: text/html\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
                     portal::submitPath, site::host(), static_cast<unsigned>(postSize));
    } else {
        n = snprintf(request, sizeof request, "GET %s HTTP/1.1\r\nHost: %s\r\nAccept: %s\r\n"
                     "Accept-Encoding: identity\r\nConnection: close\r\n\r\n", path, host(),
                     external() ? "*/*" : "text/html");
    }
    if (n <= 0 || static_cast<size_t>(n) >= sizeof request) return finish("HTTP FAIL request");
    requestSize = static_cast<size_t>(n);
    sent = 0;
    if (readingForm()) response.reset(http::Expect::loginPage, page, sizeof page);
    else if (target == Target::post) response.reset(http::Expect::loginResult, page, sizeof page);
    else if (external()) response.reset(http::Expect::connectivity, nullptr, 0, site::host(), site::redirectAlias());
    else response.reset();
    phase = Phase::httpWrite;
    phaseStarted = now;
    Serial.print(target == Target::post ? "HTTP WAIT  POST " : "HTTP WAIT  GET ");
    Serial.println(target == Target::post ? portal::submitPath : path);
}

void pollHandshake(uint32_t now)
{
    if (tcp::poll(now) == tcp::Result::ioError) return finish("TLS FAIL ethernet");
    const auto step = tls::handshake();
    if (step == tls::Step::wait) return;
    if (step == tls::Step::failed) return tlsFailure(tls::error(), now);
    Serial.print("TLS OK    ");
    Serial.print(host());
    Serial.print("  TLSv1.2  peak_alloc=");
    Serial.println(static_cast<unsigned long>(tls::peakBytes()));
    startHttp(now);
}

void httpIoFailure(const char *operation, uint32_t now)
{
    if (target == Target::previewForm) rememberPreviewError("HTTP FAIL", operation);
    detail("HTTP FAIL", operation);
    activeDetail = nullptr;
    Serial.print("HTTP FAIL ");
    Serial.print(operation);
    if (target != Target::externalHttp) {
        Serial.print(" code=");
        Serial.print(tls::code());
    }
    Serial.println();
    closeConnection(now);
}

void pollHttp(uint32_t now)
{
    if (tcp::poll(now) == tcp::Result::ioError) return finish("HTTP FAIL ethernet");
    if (phase == Phase::httpWrite) {
        const bool body = sent >= requestSize;
        const size_t offset = body ? sent - requestSize : sent;
        const uint8_t *data = reinterpret_cast<const uint8_t *>(body ? postBody : request) + offset;
        const size_t pending = (body ? postSize : requestSize) - offset;
        if (target == Target::post) postStarted = true;
        const bool plain = target == Target::externalHttp;
        const int n = plain ? tcp::send(data, pending) : tls::write(data, pending);
        if (n == (plain ? tcp::wouldBlock : tls::wouldBlock)) return;
        if (n <= 0) return httpIoFailure("write", now);
        sent += n;
        if (sent == requestSize + (target == Target::post ? postSize : 0)) {
            if (target == Target::post) {
                mbedtls_platform_zeroize(postBody, sizeof postBody);
                postSize = 0;
            }
            phase = Phase::httpRead;
        }
        return;
    }

    const bool plain = target == Target::externalHttp;
    const int n = plain ? tcp::receive(readBuffer, sizeof readBuffer) : tls::read(readBuffer, sizeof readBuffer);
    if (n == (plain ? tcp::wouldBlock : tls::wouldBlock)) return;
    if (n < 0) return httpIoFailure("read", now);
    const unsigned previousStatus = response.status();
    if (n) response.feed(readBuffer, n);
    else response.endOfStream();
    if (previousStatus != response.status()) {
        Serial.print("HTTP STATUS ");
        Serial.println(response.status());
    }
    if (response.error()) {
        if (target == Target::previewForm) rememberPreviewError("HTTP FAIL", response.error());
        detail("HTTP FAIL", response.error());
        activeDetail = nullptr;
        Serial.print("HTTP FAIL ");
        Serial.println(response.error());
    } else if (!response.complete()) {
        return;
    } else if (readingForm() || target == Target::post) {
        if (readingForm()) {
            formReady = portal::readForm(page, form);
            if (!formReady) rememberPreviewError("FORM MISMATCH");
        } else postConfirmed = portal::confirmed(page);
        mbedtls_platform_zeroize(page, sizeof page);
        mbedtls_platform_zeroize(readBuffer, sizeof readBuffer);
    } else if (target == Target::portalPage) {
        Serial.print("HTTP OK    page=lock-and-key  bytes=");
        Serial.println(static_cast<unsigned long>(response.bodyBytes()));
    } else {
        signal = response.signal();
        if (activeDetail) {
            snprintf(*activeDetail, sizeof *activeDetail, "HTTP %u%s", unsigned(response.status()),
                     signal == http::Signal::portalRedirect ? " PORTAL REDIRECT" : "");
            activeDetail = nullptr; // Closing the socket must preserve the measured HTTP result.
        }
    }
    if (plain) return closeConnection(now);
    // With Connection: close the server can send its alert immediately after the 204.
    phase = signal == http::Signal::noContent ? Phase::peerClose : Phase::tlsClose;
    phaseStarted = now;
}

void logCloseError(const char *label)
{
    Serial.print(label);
    Serial.print(tls::code());
    if (tcp::lastIoCode()) {
        Serial.print(" t4=");
        Serial.print(tcp::lastIoCode());
    }
    Serial.println();
}

void pollPeerClose(uint32_t now)
{
    if (tcp::poll(now) == tcp::Result::ioError) return finish("TLS FAIL ethernet");
    const int n = tls::read(readBuffer, sizeof readBuffer);
    if (n == tls::wouldBlock) return;
    if (n > 0) {
        signal = http::Signal::unknown;
        activeDetail = &report.https;
        detail("HTTP FAIL unexpected-body");
        activeDetail = nullptr;
        Serial.println("HTTP FAIL unexpected-body");
    } else if (n < 0) {
        logCloseError("TLS CLOSE  peer-alert-unconfirmed code=");
        return closeConnection(now);
    } else {
        peerNotified = true;
        Serial.println("TLS CLOSE  peer-notified");
    }
    phase = Phase::tlsClose;
    phaseStarted = now;
}

void pollTlsClose(uint32_t now)
{
    if (tcp::poll(now) == tcp::Result::ioError) return finish("TLS FAIL ethernet");
    const auto step = tls::closeNotify();
    if (step == tls::Step::failed) {
        if (!peerNotified) return tlsFailure(tls::error(), now);
        logCloseError("TLS CLOSE  reply-unconfirmed code=");
        return closeConnection(now);
    }
    if (step == tls::Step::ok) {
        if (peerNotified) Serial.println("TLS CLOSE  reply-sent");
        closeConnection(now);
    }
}

void handleTcpResult(tcp::Result result, uint32_t now)
{
    if (result == tcp::Result::pending) return;
    if (result == tcp::Result::ioError) return finish("TCP FAIL ethernet");
    if (phase == Phase::connecting) {
        if (result == tcp::Result::refused) return finish("TCP FAIL refused");
        if (result != tcp::Result::ok) return finish("TCP FAIL connect");
        printTcpPeer("TCP OK    ");
        if (target == Target::externalHttp) return startHttp(now);
        phase = Phase::handshake;
        phaseStarted = now;
        detail("TLS HANDSHAKE");
        Serial.println("TLS WAIT");
        const char *error = tls::begin(host());
        if (error) tlsFailure(error, now);
        return;
    }
    finish(result == tcp::Result::ok ? "TCP CLOSED" : "TCP FAIL close");
}

void startTcp(uint32_t address, uint32_t now)
{
    if (external()) {
        activeDetail = target == Target::externalTls ? &report.https : &report.http;
        detail("TCP CONNECT");
    }
    tcpAddress = address;
    printTcpPeer("TCP WAIT  ");
    if (!lease.mask) return finish("TCP FAIL no-subnet-mask");
    if (!lease.gateway && ((address ^ lease.address) & lease.mask))
        return finish("TCP FAIL no-gateway");
    phase = Phase::connecting;
    phaseStarted = now;
    handleTcpResult(tcp::connect(mac, lease.address, lease.mask, lease.gateway,
                                 address, peerPort(), queryNonce, now), now);
}

void startNtp(uint32_t address, uint32_t now)
{
    uint8_t random[sizeof ntpCookie + 2];
    if (!tls::randomBytes(random, sizeof random)) {
        Serial.println("NTP FAIL rng");
        return resumeAfterNtp("RNG FAIL");
    }
    memcpy(ntpCookie, random, sizeof ntpCookie);
    clientPort = 49152 + (wire::read16(random + sizeof ntpCookie) & 0x3fff);
    Serial.print("NTP WAIT  ");
    Serial.println(site::ntp(timeHost));
    startUdp({address, 123}, Phase::ntp, now);
}

void handleNtp(const wire::Datagram &packet)
{
    rtc::Utc utc;
    switch (sntp::readReply(packet.data, packet.size, ntpCookie, utc)) {
    case sntp::Reply::ignore: return;
    case sntp::Reply::unavailable: return udpFailure("NTP FAIL server-time");
    case sntp::Reply::time: break;
    }
    if (!rtc::set(utc)) {
        Serial.println("NTP FAIL rtc");
        return resumeAfterNtp("RTC FAIL");
    }
    Serial.print("NTP OK    ");
    Serial.print(site::ntp(timeHost));
    Serial.print("  unix=");
    Serial.println(static_cast<unsigned long>(rtc::toUnix(utc)));
    resumeAfterNtp("SYNCED");
}

void handleUdpFrame(const uint8_t *frame, size_t size, uint32_t now)
{
    arp::Peer peer;
    arp::Operation op;
    if (arp::read(frame, size, mac, lease.address, op, peer)) {
        if (op == arp::request) {
            void *buffer = nullptr;
            uint16_t capacity = 0;
            if (R_ETHER_Write_ZC2_GetBuf(0, &buffer, &capacity) == R_ETHER_OK) {
                const size_t n = arp::write(static_cast<uint8_t *>(buffer), capacity, arp::reply,
                                            mac, lease.address, peer);
                if (n) R_ETHER_Write_ZC2_SetBuf(0, n);
            }
        } else if (phase == Phase::arp && peer.ip == nextHop.ip) {
            nextHop = peer;
            phase = afterArp;
            phaseStarted = now;
            lastSend = now - retryMs;
        }
        return;
    }
    wire::Datagram packet{};
    if (phase == Phase::arp || size < 14 || memcmp(frame, mac, 6) ||
        !wire::readUdp(frame, size, packet) || packet.from.ip != udpPeer.ip ||
        packet.from.port != udpPeer.port || packet.to.ip != lease.address || packet.to.port != clientPort) return;
    if (phase == Phase::ntp) return handleNtp(packet);
    dns::Answer answer{};
    switch (dns::readAnswer(packet.data, packet.size, query, answer)) {
    case dns::Result::ignore: return;
    case dns::Result::address:
        Serial.print("DNS OK    ");
        Serial.print(timeHost < timeHostCount ? site::ntp(timeHost) : host());
        Serial.print(" -> ");
        printAddress(answer.address);
        Serial.println();
        if (timeHost < timeHostCount) return startNtp(answer.address, now);
        addressDetail(answer.address);
        startTcp(answer.address, now);
        return;
    case dns::Result::followAlias:
        refreshQueryId();
        lastSend = now - retryMs;
        return;
    case dns::Result::noAddress: return udpFailure("DNS FAIL no-A");
    case dns::Result::truncated: return udpFailure("DNS FAIL truncated");
    case dns::Result::invalid: return udpFailure("DNS FAIL invalid-response");
    case dns::Result::serverError:
        if (activeDetail) snprintf(*activeDetail, sizeof *activeDetail, "DNS FAIL RCODE %u", unsigned(answer.rcode));
        Serial.print("DNS FAIL rcode=");
        Serial.print(answer.rcode, DEC);
        Serial.println();
        if (timeHost < timeHostCount) return udpFailure("DNS FAIL server");
        rememberPreviewError("DNS FAIL server");
        return finish(nullptr);
    }
}

void handleReply(const dhcp::Reply &reply, uint32_t now)
{
    if (phase == Phase::offer) {
        if (reply.type == dhcp::Message::offer && reply.address != 0) {
            offer = reply;
            phase = Phase::ack;
            phaseStarted = now;
            lastSend = now - retryMs;
        }
        return;
    }
    if (reply.server != offer.server) return;
    if (reply.type == dhcp::Message::nak) {
        finish("DHCP FAIL nak");
    } else if (reply.type == dhcp::Message::ack && reply.address == offer.address) {
        Serial.print("DHCP OK  ip=");
        printAddress(reply.address);
        Serial.print("  gateway=");
        printDhcpOption(reply.gateway);
        Serial.print("  dns=");
        printDhcpOption(reply.dns);
        Serial.println();
        lease = reply;
        if (external()) addressDetail(lease.address);
        activeDetail = nullptr;
        rtc::Utc utc;
        if (!timeAttempted && lease.dns && rtc::read(utc) == rtc::Status::unset) {
            timeAttempted = true;
            if (*site::ntp(0)) {
                timeHost = 0;
                ntpCaption = "WAIT";
            } else {
                Serial.println("NTP SKIP no-server");
                ntpCaption = "NO SERVER";
            }
        }
        startDns(now);
    }
}

bool openEthernet(uint32_t now)
{
    if (opened) return true;
    lastOpenAttempt = now;
    opened = R_ETHER_Open_ZC2(0, mac) == R_ETHER_OK;
    lastLinkCheck = now - pollLinkMs;
    return opened;
}

void onLinkDown()
{
    checkOnLinkUp = false;
    Serial.println("LINK DOWN");
    if (checkingTcp()) Serial.println("TCP FAIL link-down");
    else if (timeHost < timeHostCount) {
        Serial.println("NTP FAIL link-down");
        ntpCaption = "LINK DOWN";
        timeHost = timeHostCount;
    } else if (exchangingUdp()) Serial.println("DNS FAIL link-down");
    else if (phase == Phase::offer || phase == Phase::ack) Serial.println("DHCP FAIL link-down");

    stopNetwork();
    report = {};
    strcpy(report.link, "DOWN");
    if (preview != Preview::off) return endPreview(AccessState::unknown, "LINK DOWN");
    loginCaption = nullptr;
    reportAccess(AccessState::unknown, "ACCESS UNKNOWN");
    if (login != Login::idle) {
        if (login == Login::post && !nextLoginStep && postStarted)
            Serial.println(postConfirmed ? "LOGIN OK" : "LOGIN UNCONFIRMED response");
        endLogin("LOGIN FAIL link-down");
    }
}

void pollLink(uint32_t now)
{
    if (now - lastLinkCheck < pollLinkMs) return;
    lastLinkCheck = now;
    const bool carrier = R_Ether_CheckLink_ZC(0) == R_ETHER_OK;
    if (carrier != bool(g_ether_TransferEnableFlag)) {
        g_ether_LchngFlag = carrier ? ETHER_FLAG_ON_LINK_ON : ETHER_FLAG_ON_LINK_OFF;
        R_ETHER_LinkProcess();
    }

    if (!carrier || g_ether_TransferEnableFlag != ETHER_FLAG_ON) {
        if (link != Link::down) {
            link = Link::down;
            onLinkDown();
        }
    } else if (link == Link::down || link == Link::unobserved) {
        link = Link::settling;
        linkUpSince = now;
    } else if (link == Link::settling && now - linkUpSince >= linkStableMs) {
        link = Link::up;
        checkOnLinkUp = true;
        Serial.println("LINK UP");
    }
}

void beginNetwork(Target next)
{
    target = next;
    if (!external() && !*site::host()) return finish("PORTAL FAIL not-configured");
    if (login == Login::idle && preview == Preview::off) loginCaption = nullptr;
    activeDetail = nullptr;
    if (external()) {
        report = {};
        report.state = AccessState::checking;
        activeDetail = &report.link;
        detail("WAIT");
    }
    peerNotified = false;
    signal = http::Signal::unknown;
    Serial.println("LINK WAIT");
    phaseStarted = millis();
    if (!openEthernet(phaseStarted)) return finish("LINK FAIL init");
    phase = Phase::link;
}

void advanceLogin()
{
    nextLoginStep = false;
    if (login == Login::form) {
        formReady = false;
        beginNetwork(Target::form);
    } else if (login == Login::post) {
        // Reconnect to the portal peer that supplied the form. TLS verifies the hostname again.
        target = Target::post;
        peerNotified = postConfirmed = postStarted = false;
        startTcp(tcpAddress, millis());
    } else if (login == Login::recheck) {
        beginNetwork(Target::externalTls);
    }
}
} // namespace

const AccessReport &accessReport() { return report; }
AccessState accessState() { return report.state; }
const char *loginDisplay() { return loginCaption; }
const char *ntpDisplay() { return ntpCaption; }
bool networkCheckBusy() { return phase != Phase::idle || login != Login::idle || preview != Preview::off; }

void startNetworkCheck(Check check)
{
    if (networkCheckBusy()) {
        if (check == Check::loginPreview) Serial.println("PREVIEW BUSY");
        else Serial.println(check == Check::portalPage ? "RUN BUSY" : check == Check::internetAccess ? "CHECK BUSY" : "LOGIN BUSY");
        return;
    }
    timeAttempted = false;
    if (check == Check::loginPreview || check == Check::scheduledLogin) {
        preview = Preview::firstProbe;
        previewError[0] = 0;
        if (check == Check::scheduledLogin) login = Login::scheduledCheck;
        loginCaption = check == Check::scheduledLogin ? "SCHEDULE 1/2" : "PREVIEW 1/2";
        Serial.println(check == Check::scheduledLogin ? "SCHEDULE PROBE 1/2" : "PREVIEW CHECK 1/2");
    }
    if (check == Check::manualLogin || check == Check::storedLogin) {
        useStoredLogin = check == Check::storedLogin;
        loginCaption = "CHECK BEFORE LOGIN";
        login = Login::precheck;
        Serial.println("LOGIN CHECK");
    }
    beginNetwork(check == Check::portalPage ? Target::portalPage : Target::externalTls);
}

void submitLoginData(const char *payload)
{
    if (login != Login::input) { Serial.println("LOGIN FAIL not-ready"); return; }
    if (millis() - inputStarted >= 120000) return endLogin("LOGIN FAIL expired");
    postSize = portal::encodeSubmission(form, payload, postBody, sizeof postBody);
    if (!postSize) return endLogin("LOGIN FAIL input");
    mbedtls_platform_zeroize(&form, sizeof form);
    scheduleLogin(Login::post);
}

void cancelLogin()
{
    if (login == Login::input) endLogin("LOGIN CANCELLED");
}

void pollNetworkCheck()
{
    const uint32_t now = millis();
    if (!opened && now - lastOpenAttempt >= retryMs && !openEthernet(now) &&
        report.state == AccessState::untested) {
        strcpy(report.link, "LINK FAIL init");
        reportAccess(AccessState::unknown, "ACCESS UNKNOWN");
    }
    if (opened) pollLink(now);
    if (phase == Phase::startPreviewStep) {
        const bool scheduled = login == Login::scheduledCheck;
        if (preview == Preview::secondProbe) {
            loginCaption = scheduled ? "SCHEDULE 2/2" : "PREVIEW 2/2";
            Serial.println(scheduled ? "SCHEDULE PROBE 2/2" : "PREVIEW CHECK 2/2");
            beginNetwork(Target::externalTls);
        } else {
            loginCaption = "CHECKING PORTAL";
            Serial.println(scheduled ? "SCHEDULE GET FORM" : "PREVIEW GET FORM");
            formReady = false;
            beginNetwork(Target::previewForm);
        }
        return;
    }
    if (nextLoginStep) { advanceLogin(); return; }
    if (login == Login::input && now - inputStarted >= 120000) endLogin("LOGIN FAIL expired");
    if (checkOnLinkUp && !networkCheckBusy()) {
        Serial.println("AUTO CHECK link-up");
        timeAttempted = false;
        beginNetwork(Target::externalTls);
    }
    if (phase == Phase::idle) return;
    // A USB TIME command can set the clock while UDP is waiting for a response.
    if (timeHost < timeHostCount) {
        rtc::Utc utc;
        if (rtc::read(utc) == rtc::Status::ok) resumeAfterNtp("USB TIME");
    }
    if (phase == Phase::startDns) return startDns(now);
    if (phase == Phase::link) {
        if (link != Link::up) {
            if (link == Link::down && (external() || preview != Preview::off)) onLinkDown();
            else if (now - phaseStarted >= linkTimeoutMs) finish("LINK TIMEOUT");
            return;
        }
        if (external()) {
            checkOnLinkUp = false; // A manual or LOGIN precheck on this link also satisfies the edge.
            detail("UP");
            activeDetail = &report.dhcp;
            detail("WAIT");
        }
        Serial.println("LINK OK");
        Serial.println("DHCP WAIT");
        xid += uint32_t(micros()) + 1;
        dhcpStarted = phaseStarted = now;
        phase = Phase::offer;
        lastSend = now - retryMs;
        sendCurrent(now);
        return;
    }
    if (phase == Phase::startPlainProbe) return startTcp(tcpAddress, now);
    if (phase == Phase::handshake) {
        if (now - phaseStarted >= 30000) finish("TLS TIMEOUT");
        else pollHandshake(now);
        return;
    }
    if (phase == Phase::httpWrite || phase == Phase::httpRead) {
        if (now - phaseStarted >= 30000) finish("HTTP TIMEOUT");
        else pollHttp(now);
        return;
    }
    if (phase == Phase::peerClose) {
        if (now - phaseStarted >= replyTimeoutMs) {
            Serial.println("TLS TIMEOUT peer-close");
            closeConnection(now); // Cancels the pending nonblocking receive.
        } else pollPeerClose(now);
        return;
    }
    if (phase == Phase::tlsClose) {
        if (now - phaseStarted >= replyTimeoutMs) finish("TLS TIMEOUT close");
        else pollTlsClose(now);
        return;
    }
    if (checkingTcp()) {
        if (now - phaseStarted >= replyTimeoutMs)
            finish(phase == Phase::connecting ? "TCP TIMEOUT connect" : "TCP TIMEOUT close");
        else
            handleTcpResult(tcp::poll(now), now);
        return;
    }
    if (now - phaseStarted >= (timeHost < timeHostCount ? 3500u : replyTimeoutMs)) {
        if (exchangingUdp()) {
            if (afterArp == Phase::ntp) udpFailure(phase == Phase::arp ? "NTP TIMEOUT arp" : "NTP TIMEOUT");
            else udpFailure(phase == Phase::arp ? "DNS TIMEOUT arp" : "DNS TIMEOUT");
        }
        else finish(phase == Phase::offer ? "DHCP TIMEOUT offer" : "DHCP TIMEOUT ack");
        return;
    }
    void *frame = nullptr;
    const int32_t size = R_ETHER_Read_ZC2(0, &frame);
    if (size > 0) {
        const uint8_t *bytes = static_cast<const uint8_t *>(frame);
        if (exchangingUdp()) {
            handleUdpFrame(bytes, size, now);
        } else {
            dhcp::Reply reply{};
            if (dhcp::readReply(bytes, size, mac, xid, reply)) handleReply(reply, now);
        }
        R_ETHER_Read_ZC2_BufRelease(0);
    } else if (size < 0) {
        if (exchangingUdp()) udpFailure(afterArp == Phase::ntp ? "NTP FAIL rx" : "DNS FAIL rx");
        else finish("DHCP FAIL rx");
    }
    if ((exchangingUdp() || phase == Phase::offer || phase == Phase::ack) && now - lastSend >= retryMs)
        sendCurrent(now);
}
