#include "tls_probe.hpp"
#include "rtc_clock.hpp"
#include "tcp_probe.hpp"
#include "seed_store.hpp"
#include "isrg_root_x1.hpp"

#include "mbedtls/hmac_drbg.h"
#include "mbedtls/memory_buffer_alloc.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/ssl.h"

namespace {
alignas(8) unsigned char arena[64 * 1024];
mbedtls_hmac_drbg_context drbg;
mbedtls_ssl_context ssl;
mbedtls_ssl_config conf;
mbedtls_x509_crt root;
seedStore::Status rng = seedStore::Status::error;
uint32_t bootGeneration;
int lastCode;
const char *failure;
bool verified;

bool pending(int rc)
{
    return rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE;
}

void loadRandom()
{
    uint8_t seed[32]{};
    rng = seedStore::advance(seed, bootGeneration);
    if (rng == seedStore::Status::ready &&
        mbedtls_hmac_drbg_seed_buf(&drbg, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
                                   seed, sizeof seed) != 0)
        rng = seedStore::Status::error;
    mbedtls_platform_zeroize(seed, sizeof seed);
}

int sendRecord(void *, const unsigned char *data, size_t size)
{
    const int n = tcp::send(data, size);
    if (n == tcp::wouldBlock) return MBEDTLS_ERR_SSL_WANT_WRITE;
    return n <= 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : n;
}

int receiveRecord(void *, unsigned char *data, size_t size)
{
    const int n = tcp::receive(data, size);
    if (n == tcp::wouldBlock) return MBEDTLS_ERR_SSL_WANT_READ;
    return n < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : n;
}

int requireDnsSan(void *, mbedtls_x509_crt *cert, int depth, uint32_t *flags)
{
    // Mbed TLS matches the DNS SAN itself. Disallow the legacy CN-only fallback.
    if (depth == 0 && !cert->subject_alt_names.buf.p) *flags |= MBEDTLS_X509_BADCERT_CN_MISMATCH;
    return 0;
}

const char *describeError(int rc)
{
    const uint32_t flags = mbedtls_ssl_get_verify_result(&ssl);
    if (flags != UINT32_MAX) {
        if (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH) return "hostname";
        if (flags & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)) return "certificate-time";
        if (flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED) return "untrusted";
        if (flags) return "certificate";
    }
    return rc == MBEDTLS_ERR_SSL_ALLOC_FAILED ? "memory" : "handshake";
}
}

namespace tls {
void init()
{
    mbedtls_memory_buffer_alloc_init(arena, sizeof arena);
    mbedtls_hmac_drbg_init(&drbg);
    if (seedFlash::init()) loadRandom();
}

const char *randomStatus()
{
    switch (rng) {
    case seedStore::Status::ready: return "ready";
    case seedStore::Status::unprovisioned: return "unprovisioned";
    case seedStore::Status::occupied: return "flash-occupied";
    default: return "flash-error";
    }
}
uint32_t generation() { return bootGeneration; }

bool randomBytes(uint8_t *data, size_t size)
{
    return rng == seedStore::Status::ready && mbedtls_hmac_drbg_random(&drbg, data, size) == 0;
}

bool provision(const uint8_t seed[32])
{
    if (rng != seedStore::Status::unprovisioned) return false;
    rng = seedStore::provision(seed);
    if (rng == seedStore::Status::ready) loadRandom();
    return rng == seedStore::Status::ready;
}

const char *begin(const char *hostname)
{
    verified = false;
    lastCode = 0;
    rtc::Utc utc;
    const auto clock = rtc::read(utc);
    if (clock == rtc::Status::unset) return "time-unset";
    if (clock != rtc::Status::ok) return "rtc";
    if (rng != seedStore::Status::ready) return randomStatus();
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&root);
    failure = nullptr;
    lastCode = mbedtls_x509_crt_parse_der_nocopy(&root, isrgRootX1, sizeof isrgRootX1);
    if (lastCode) return "ca";
    lastCode = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                            MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (lastCode) return "config";
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_verify(&conf, requireDnsSan, nullptr);
    mbedtls_ssl_conf_ca_chain(&conf, &root, nullptr);
    mbedtls_ssl_conf_rng(&conf, mbedtls_hmac_drbg_random, &drbg);
    lastCode = mbedtls_ssl_setup(&ssl, &conf);
    if (lastCode) return "setup";
    lastCode = mbedtls_ssl_set_hostname(&ssl, hostname);
    if (lastCode) return "hostname-setup";
    mbedtls_ssl_set_bio(&ssl, nullptr, sendRecord, receiveRecord, nullptr);
    return nullptr;
}

Step handshake()
{
    // One TLS state transition per sketch-loop turn. WANT_* retains the T4 buffer.
    const int rc = mbedtls_ssl_handshake_step(&ssl);
    if (pending(rc)) return Step::wait;
    if (rc != 0) {
        lastCode = rc;
        failure = describeError(rc);
        return Step::failed;
    }
    if (!mbedtls_ssl_is_handshake_over(&ssl)) return Step::wait;
    if (mbedtls_ssl_get_verify_result(&ssl) != 0) {
        lastCode = MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
        failure = describeError(lastCode);
        return Step::failed;
    }
    verified = true;
    return Step::ok;
}

Step closeNotify()
{
    const int rc = mbedtls_ssl_close_notify(&ssl);
    if (pending(rc)) return Step::wait;
    if (!rc) return Step::ok;
    lastCode = rc;
    failure = "close";
    return Step::failed;
}

static int transferResult(int rc)
{
    if (pending(rc)) return wouldBlock;
    if (rc > 0) return rc;
    lastCode = rc ? rc : MBEDTLS_ERR_SSL_CONN_EOF;
    return ioError;
}

int write(const uint8_t *data, size_t size)
{
    if (!verified) return ioError;
    return transferResult(mbedtls_ssl_write(&ssl, data, size));
}

int read(uint8_t *data, size_t size)
{
    if (!verified) return ioError;
    const int rc = mbedtls_ssl_read(&ssl, data, size);
    if (rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
    return transferResult(rc);
}
const char *error() { return failure; }
int code() { return lastCode; }
size_t peakBytes()
{
    size_t bytes, blocks;
    mbedtls_memory_buffer_alloc_max_get(&bytes, &blocks);
    return bytes;
}
void freeConnection()
{
    verified = false;
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&root);
}
}
