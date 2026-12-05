// tls.h - TLS クライアント (mbedTLS) の薄いラッパ
//
// hfsnet の TLS ソケット (SOCK_STREAM_TLS) の実処理を担当する。
// 証明書検証は OS の CA ストア (Windows) または標準の PEM バンドル
// (Linux / macOS) で行う。SSL_CERT_FILE があればそれを優先する。
// https_proxy 環境変数があれば CONNECT トンネル越しに接続する
// (Python 版 hfsnethost.py の TLS 実装と挙動を揃えてある)。
#pragma once

#include "platform.h"

#include <cstdint>
#include <string>

namespace tls {

struct Info {
    std::string version;        // 例: "TLSv1.3"
    std::string cipher;         // 例: "TLS1-3-AES-256-GCM-SHA384"
    std::string subject;        // 証明書の subject (1 行)
    std::string issuer;         // 証明書の issuer (1 行)
    std::string expires;        // 有効期限 "YYYY-MM-DD" (UTC)
    bool verified = false;
};

struct Session;                 // 不透明ハンドル

// TCP 接続を行う。https_proxy があればプロキシへつないで
// CONNECT トンネルを開く (名前解決はプロキシ側)。無ければ ip_be へ
// 直接つなぐ。timeout_ms は全体の上限。成功で true。
bool tunnel_connect(plat::sock_t s, uint32_t ip_be,
                    const std::string &hostname, uint16_t port,
                    int timeout_ms, std::string *err);

// 接続済みソケットに対して TLS ハンドシェイクを行う。
// hostname が空でなければ SNI と証明書のホスト名照合に使う。
// 成功で Session を返し info に交渉結果が入る。失敗は nullptr。
Session *handshake(plat::sock_t s, const std::string &hostname,
                   int timeout_ms, Info *info, std::string *err);

// 戻り値: >=0 = バイト数 (recv の 0 は正常な切断), -1 = エラー,
//         -2 = 今はできない (WANT_READ / WANT_WRITE)
int send(Session *ss, const uint8_t *data, int len);
int recv(Session *ss, uint8_t *buf, int len);
int try_recv(Session *ss, uint8_t *buf, int len);  // 待たずに読む試み (受信可能量の判定用)
int pending(Session *ss);       // 復号済みで未読のバイト数
void close(Session *ss);        // TLS の後片付け (ソケット自体は閉じない)

} // namespace tls
