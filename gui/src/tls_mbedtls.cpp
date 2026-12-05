// tls_mbedtls.cpp - tls.h の mbedTLS 実装
#include "tls.h"

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#endif
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#endif

namespace tls {
namespace {

std::mutex g_mtx;
bool g_ready = false;
mbedtls_x509_crt g_ca;
mbedtls_entropy_context g_entropy;
mbedtls_ctr_drbg_context g_drbg;

std::string ssl_err(int ret)
{
    char buf[128];
    mbedtls_strerror(ret, buf, sizeof(buf));
    char out[192];
    std::snprintf(out, sizeof(out), "%s (-0x%04x)", buf, (unsigned)-ret);
    return out;
}

bool read_whole_file(const char *path, std::string *out)
{
    FILE *f = std::fopen(path, "rb");
    if (!f)
        return false;
    char buf[8192];
    size_t n;
    out->clear();
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
        out->append(buf, n);
    std::fclose(f);
    return true;
}

// PEM バンドルを証明書ごとに読み込む。バンドル全体を一括で
// mbedtls_x509_crt_parse に渡すと、途中に解釈できない証明書が
// あるとそこで止まって残りが読み込まれないことがあるため
// (macOS の /etc/ssl/cert.pem で実測)、1 枚ずつ読んで
// 失敗したものだけを飛ばす。
int parse_pem_bundle(const std::string &pem)
{
    int count = 0;
    const std::string begin = "-----BEGIN CERTIFICATE-----";
    const std::string end = "-----END CERTIFICATE-----";
    size_t pos = 0;
    while ((pos = pem.find(begin, pos)) != std::string::npos) {
        size_t e = pem.find(end, pos);
        if (e == std::string::npos)
            break;
        e += end.size();
        std::string one = pem.substr(pos, e - pos) + "\n";
        if (mbedtls_x509_crt_parse(&g_ca,
                                   (const unsigned char *)one.c_str(),
                                   one.size() + 1) == 0)
            count++;
        pos = e;
    }
    return count;
}

// CA 証明書を読み込む。SSL_CERT_FILE があれば最優先。
// 戻り値: 読み込めた証明書の枚数
int load_ca()
{
    int count = 0;
    const char *env = std::getenv("SSL_CERT_FILE");
    std::string pem;
    if (env && read_whole_file(env, &pem) && !pem.empty())
        return parse_pem_bundle(pem);
#ifdef _WIN32
    HCERTSTORE store = CertOpenSystemStoreA(0, "ROOT");
    if (store) {
        PCCERT_CONTEXT ctx = nullptr;
        while ((ctx = CertEnumCertificatesInStore(store, ctx)) != nullptr) {
            if (mbedtls_x509_crt_parse_der(
                    &g_ca, ctx->pbCertEncoded, ctx->cbCertEncoded) == 0)
                count++;
        }
        CertCloseStore(store, 0);
    }
#elif defined(__APPLE__)
    // macOS の /etc/ssl/cert.pem はシステムの信頼ストアより古いことが
    // ある (SSL.com TLS ECC Root CA 2022 が無く example.com の検証に
    // 失敗した実測あり) ため、Security フレームワークの
    // 信頼アンカーを正とする。ファイル側は補助として併読する。
    CFArrayRef anchors = nullptr;
    if (SecTrustCopyAnchorCertificates(&anchors) == errSecSuccess &&
        anchors) {
        CFIndex n = CFArrayGetCount(anchors);
        for (CFIndex i = 0; i < n; i++) {
            SecCertificateRef cert = (SecCertificateRef)
                CFArrayGetValueAtIndex(anchors, i);
            CFDataRef der = SecCertificateCopyData(cert);
            if (der) {
                if (mbedtls_x509_crt_parse_der(
                        &g_ca, CFDataGetBytePtr(der),
                        (size_t)CFDataGetLength(der)) == 0)
                    count++;
                CFRelease(der);
            }
        }
        CFRelease(anchors);
    }
    if (read_whole_file("/etc/ssl/cert.pem", &pem) && !pem.empty())
        count += parse_pem_bundle(pem);
#else
    static const char *paths[] = {
        "/etc/ssl/certs/ca-certificates.crt",   // Debian / Ubuntu
        "/etc/ssl/cert.pem",                    // macOS / Alpine
        "/etc/pki/tls/certs/ca-bundle.crt",     // RHEL 系
        "/etc/ssl/certs/ca-bundle.crt",
    };
    for (const char *p : paths) {
        if (read_whole_file(p, &pem) && !pem.empty())
            count += parse_pem_bundle(pem);
    }
#endif
    return count;
}

bool global_init(std::string *err)
{
    std::lock_guard<std::mutex> lk(g_mtx);
    if (g_ready)
        return true;
    mbedtls_x509_crt_init(&g_ca);
    mbedtls_entropy_init(&g_entropy);
    mbedtls_ctr_drbg_init(&g_drbg);
    psa_crypto_init();
    int r = mbedtls_ctr_drbg_seed(&g_drbg, mbedtls_entropy_func, &g_entropy,
                                  nullptr, 0);
    if (r != 0) {
        *err = "TLS RNG seed failed: " + ssl_err(r);
        return false;
    }
    if (load_ca() == 0) {
        *err = "no CA certificates loaded";
        return false;
    }
    g_ready = true;
    return true;
}

// ---- BIO (plat ソケット越しの送受信) ----

struct Bio {
    plat::sock_t s;
    uint64_t deadline;          // plat::now_ms() 基準
};

bool bio_expired(const Bio *b) { return plat::now_ms() > b->deadline; }

int bio_send(void *ctx, const unsigned char *buf, size_t len)
{
    Bio *b = (Bio *)ctx;
    if (bio_expired(b))
        return MBEDTLS_ERR_SSL_TIMEOUT;
    int n = plat::send_data(b->s, buf, (int)len);
    if (n == -2)
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    if (n < 0)
        return MBEDTLS_ERR_NET_SEND_FAILED;
    return n;
}

int bio_recv(void *ctx, unsigned char *buf, size_t len)
{
    Bio *b = (Bio *)ctx;
    if (bio_expired(b))
        return MBEDTLS_ERR_SSL_TIMEOUT;
    int n = plat::recv_data(b->s, buf, (int)len);
    if (n == -2)
        return MBEDTLS_ERR_SSL_WANT_READ;
    if (n == 0)
        return MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
    if (n < 0)
        return MBEDTLS_ERR_NET_RECV_FAILED;
    return n;
}

// ノンブロッキング接続の完了待ち
bool wait_connect(plat::sock_t s, uint64_t deadline, std::string *err)
{
    for (;;) {
        if (plat::writable(s, 50)) {
            if (plat::socket_error(s) == 0)
                return true;
            *err = "connect refused";
            return false;
        }
        if (plat::now_ms() > deadline) {
            *err = "connect timed out";
            return false;
        }
    }
}

} // namespace

struct Session {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    Bio bio;
    bool live = false;
};

// ---------------- 接続 (プロキシ対応) ----------------

bool tunnel_connect(plat::sock_t s, uint32_t ip_be,
                    const std::string &hostname, uint16_t port,
                    int timeout_ms, std::string *err)
{
    uint64_t deadline = plat::now_ms() + (uint64_t)timeout_ms;
    const char *proxy = std::getenv("https_proxy");
    if (!proxy || !*proxy)
        proxy = std::getenv("HTTPS_PROXY");
    if (!proxy || !*proxy) {
        int r = plat::connect_ex(s, ip_be, port);
        if (r == 0)
            return true;
        if (r < 0) {
            *err = "connect failed";
            return false;
        }
        return wait_connect(s, deadline, err);
    }

    // http://[user[:pass]@]host[:port] を分解する (資格情報は記録しない)
    std::string p = proxy;
    auto scheme = p.find("://");
    if (scheme != std::string::npos)
        p = p.substr(scheme + 3);
    std::string cred_b64;
    auto at = p.rfind('@');
    if (at != std::string::npos) {
        std::string ui = p.substr(0, at);
        p = p.substr(at + 1);
        // 資格情報を Base64 化する (値そのものはログに出さない)
        static const char T[] =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (size_t i = 0; i < ui.size(); i += 3) {
            int rem = (int)ui.size() - (int)i;
            uint32_t v = (uint8_t)ui[i] << 16;
            if (rem > 1)
                v |= (uint8_t)ui[i + 1] << 8;
            if (rem > 2)
                v |= (uint8_t)ui[i + 2];
            cred_b64 += T[(v >> 18) & 63];
            cred_b64 += (rem > 1) ? T[(v >> 12) & 63] : '=';
            cred_b64 += (rem > 2) ? T[(v >> 6) & 63] : '=';
            cred_b64 += (rem > 2) ? T[v & 63] : '=';
        }
    }
    auto slash = p.find('/');
    if (slash != std::string::npos)
        p = p.substr(0, slash);
    std::string phost = p;
    uint16_t pport = 3128;
    auto colon = p.rfind(':');
    if (colon != std::string::npos) {
        phost = p.substr(0, colon);
        pport = (uint16_t)std::atoi(p.c_str() + colon + 1);
    }
    bool ok = false;
    uint32_t pip = plat::resolve_ipv4(phost, &ok);
    if (!ok) {
        *err = "proxy host not resolvable";
        return false;
    }
    int r = plat::connect_ex(s, pip, pport);
    if (r < 0) {
        *err = "proxy connect failed";
        return false;
    }
    if (r == 1 && !wait_connect(s, deadline, err))
        return false;

    std::string target = hostname.empty()
        ? std::to_string((ip_be >> 24) & 255) + "." +
              std::to_string((ip_be >> 16) & 255) + "." +
              std::to_string((ip_be >> 8) & 255) + "." +
              std::to_string(ip_be & 255)
        : hostname;
    std::string req = "CONNECT " + target + ":" + std::to_string(port) +
                      " HTTP/1.1\r\nHost: " + target + ":" +
                      std::to_string(port) + "\r\n";
    if (!cred_b64.empty())
        req += "Proxy-Authorization: Basic " + cred_b64 + "\r\n";
    req += "\r\n";
    size_t sent = 0;
    while (sent < req.size()) {
        int n = plat::send_data(s, (const uint8_t *)req.data() + sent,
                                (int)(req.size() - sent));
        if (n == -2) {
            if (plat::now_ms() > deadline) {
                *err = "proxy CONNECT timed out";
                return false;
            }
            plat::sleep_ms(5);
            continue;
        }
        if (n <= 0) {
            *err = "proxy CONNECT send failed";
            return false;
        }
        sent += (size_t)n;
    }
    std::string resp;
    while (resp.find("\r\n\r\n") == std::string::npos) {
        if (resp.size() > 16384) {
            *err = "proxy response too large";
            return false;
        }
        uint8_t buf[1024];
        int n = plat::recv_data(s, buf, sizeof(buf));
        if (n == -2) {
            if (plat::now_ms() > deadline) {
                *err = "proxy CONNECT timed out";
                return false;
            }
            plat::sleep_ms(5);
            continue;
        }
        if (n <= 0) {
            *err = "proxy closed during CONNECT";
            return false;
        }
        resp.append((const char *)buf, (size_t)n);
    }
    if (resp.find(" 200 ") == std::string::npos &&
        resp.compare(0, 9, "HTTP/1.1 200") != 0 &&
        resp.compare(0, 9, "HTTP/1.0 200") != 0) {
        *err = "proxy CONNECT refused";
        return false;
    }
    return true;
}

// ---------------- ハンドシェイク ----------------

Session *handshake(plat::sock_t s, const std::string &hostname,
                   int timeout_ms, Info *info, std::string *err)
{
    if (!global_init(err))
        return nullptr;
    Session *ss = new Session();
    mbedtls_ssl_init(&ss->ssl);
    mbedtls_ssl_config_init(&ss->conf);
    ss->bio.s = s;
    ss->bio.deadline = plat::now_ms() + (uint64_t)timeout_ms;

    int r = mbedtls_ssl_config_defaults(&ss->conf, MBEDTLS_SSL_IS_CLIENT,
                                        MBEDTLS_SSL_TRANSPORT_STREAM,
                                        MBEDTLS_SSL_PRESET_DEFAULT);
    if (r != 0) {
        *err = "TLS config failed: " + ssl_err(r);
        close(ss);
        return nullptr;
    }
    mbedtls_ssl_conf_authmode(&ss->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&ss->conf, &g_ca, nullptr);
    mbedtls_ssl_conf_rng(&ss->conf, mbedtls_ctr_drbg_random, &g_drbg);
    r = mbedtls_ssl_setup(&ss->ssl, &ss->conf);
    if (r != 0) {
        *err = "TLS setup failed: " + ssl_err(r);
        close(ss);
        return nullptr;
    }
    if (!hostname.empty())
        mbedtls_ssl_set_hostname(&ss->ssl, hostname.c_str());
    mbedtls_ssl_set_bio(&ss->ssl, &ss->bio, bio_send, bio_recv, nullptr);

    while ((r = mbedtls_ssl_handshake(&ss->ssl)) != 0) {
        if (r != MBEDTLS_ERR_SSL_WANT_READ &&
            r != MBEDTLS_ERR_SSL_WANT_WRITE) {
            uint32_t flags = mbedtls_ssl_get_verify_result(&ss->ssl);
            char vbuf[256] = "";
            if (flags != 0)
                mbedtls_x509_crt_verify_info(vbuf, sizeof(vbuf), "  ",
                                             flags);
            *err = "TLS handshake failed: " + ssl_err(r) +
                   (flags != 0 ? std::string(" (verify: ") + vbuf + ")" : "");
            close(ss);
            return nullptr;
        }
        if (bio_expired(&ss->bio)) {
            *err = "TLS handshake timed out";
            close(ss);
            return nullptr;
        }
        plat::sleep_ms(5);
    }
    ss->live = true;

    if (info) {
        info->version = mbedtls_ssl_get_version(&ss->ssl);
        const char *cs = mbedtls_ssl_get_ciphersuite(&ss->ssl);
        info->cipher = cs ? cs : "";
        info->verified = mbedtls_ssl_get_verify_result(&ss->ssl) == 0;
        const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&ss->ssl);
        if (peer) {
            char buf[256];
            if (mbedtls_x509_dn_gets(buf, sizeof(buf), &peer->subject) > 0)
                info->subject = buf;
            if (mbedtls_x509_dn_gets(buf, sizeof(buf), &peer->issuer) > 0)
                info->issuer = buf;
            char dbuf[32];
            std::snprintf(dbuf, sizeof(dbuf), "%04d-%02d-%02d",
                          peer->valid_to.year, peer->valid_to.mon,
                          peer->valid_to.day);
            info->expires = dbuf;
        }
    }
    return ss;
}

int send(Session *ss, const uint8_t *data, int len)
{
    if (!ss || !ss->live)
        return -1;
    ss->bio.deadline = plat::now_ms() + 3000;
    int r = mbedtls_ssl_write(&ss->ssl, data, (size_t)len);
    if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
        return -2;
    if (r < 0)
        return -1;
    return r;
}

int recv(Session *ss, uint8_t *buf, int len)
{
    if (!ss || !ss->live)
        return -1;
    ss->bio.deadline = plat::now_ms() + 3000;
    int r = mbedtls_ssl_read(&ss->ssl, buf, (size_t)len);
    if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
        return -2;
    if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == 0)
        return 0;
    if (r < 0)
        return -1;
    return r;
}

int pending(Session *ss)
{
    if (!ss || !ss->live)
        return 0;
    return (int)mbedtls_ssl_get_bytes_avail(&ss->ssl);
}

int try_recv(Session *ss, uint8_t *buf, int len)
{
    if (!ss || !ss->live)
        return -1;
    // ほぼ待たない。届いているレコードは mbedTLS が内部で処理し、
    // アプリデータが無ければ WANT_READ が返る (TLS 1.3 のセッション
    // チケット等のアプリデータでないレコードはここで吸収される)。
    ss->bio.deadline = plat::now_ms() + 2;
    int r = mbedtls_ssl_read(&ss->ssl, buf, (size_t)len);
    if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE ||
        r == MBEDTLS_ERR_SSL_TIMEOUT)
        return -2;
    if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == 0)
        return 0;
    if (r < 0)
        return -1;
    return r;
}

void close(Session *ss)
{
    if (!ss)
        return;
    mbedtls_ssl_free(&ss->ssl);
    mbedtls_ssl_config_free(&ss->conf);
    delete ss;
}

} // namespace tls
