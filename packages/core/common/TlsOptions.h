#ifndef APEX3_COMMON_TLSOPTIONS_H
#define APEX3_COMMON_TLSOPTIONS_H

#include <mutex>
#include <string>

#ifdef APEX3_WITH_TLS
#include <openssl/ssl.h>
#endif

namespace apex3 {

// Process-wide TLS client posture, initialized from <security .../> in
// config.xml before any command runs. `minVersion` accepts "1.0".."1.3".
struct TlsOptions {
    std::string minVersion = "1.2";
    bool verifyPeer = true;
    bool verifyHost = true;
    std::string caFile;
};

namespace tls {

inline std::mutex& optionsMutex() {
    static std::mutex mutex;
    return mutex;
}

inline TlsOptions& optionsStorage() {
    static TlsOptions value;
    return value;
}

inline TlsOptions options() {
    std::lock_guard<std::mutex> lock(optionsMutex());
    return optionsStorage();
}

inline void setOptions(const TlsOptions& value) {
    std::lock_guard<std::mutex> lock(optionsMutex());
    optionsStorage() = value;
}

#ifdef APEX3_WITH_TLS

inline bool applyMinVersion(SSL_CTX* ctx, const std::string& minVersion,
                            std::string& error) {
    const std::string value = minVersion.empty() ? std::string("1.2") : minVersion;
#if OPENSSL_VERSION_NUMBER >= 0x10101000L
    int version = TLS1_2_VERSION;
    if (value == "1.0") version = TLS1_VERSION;
    else if (value == "1.1") version = TLS1_1_VERSION;
    else if (value == "1.2") version = TLS1_2_VERSION;
#if defined(TLS1_3_VERSION)
    else if (value == "1.3") version = TLS1_3_VERSION;
#endif
    else {
        error = "unsupported tls-min value: " + value;
        return false;
    }
    SSL_CTX_set_min_proto_version(ctx, version);
#else
    // OpenSSL 1.0.x fallback: disable everything below the requested version.
    long disabled = SSL_OP_NO_SSLv2 | SSL_OP_NO_SSLv3;
    if (value == "1.0") {
        // nothing further
    } else if (value == "1.1" || value == "1.2" || value == "1.3") {
        disabled |= SSL_OP_NO_TLSv1;
        if (value == "1.2" || value == "1.3") disabled |= SSL_OP_NO_TLSv1_1;
#if defined(SSL_OP_NO_TLSv1_2)
        if (value == "1.3") disabled |= SSL_OP_NO_TLSv1_2;
#endif
    } else {
        error = "unsupported tls-min value: " + value;
        return false;
    }
    SSL_CTX_set_options(ctx, disabled);
#endif
    return true;
}

// Applies trust-store, peer and hostname verification to a client context.
// Hostname checking uses SSL_set1_host(), so SNI alone can never be mistaken
// for certificate validation.
inline bool applyClientVerification(SSL_CTX* ctx, SSL* ssl,
                                    const TlsOptions& options,
                                    const std::string& host,
                                    std::string& error) {
    if (!options.caFile.empty()) {
        if (SSL_CTX_load_verify_locations(ctx, options.caFile.c_str(), NULL) != 1) {
            error = "cannot load TLS CA file: " + options.caFile;
            return false;
        }
    } else {
        SSL_CTX_set_default_verify_paths(ctx);
    }
    SSL_CTX_set_verify(ctx, options.verifyPeer ? SSL_VERIFY_PEER
                                              : SSL_VERIFY_NONE,
                       NULL);
    if (options.verifyPeer && options.verifyHost && !host.empty()) {
#if OPENSSL_VERSION_NUMBER >= 0x10100000L
        if (SSL_set1_host(ssl, host.c_str()) != 1) {
            error = "cannot set TLS hostname verification for: " + host;
            return false;
        }
#else
        X509_VERIFY_PARAM* param = SSL_get0_param(ssl);
        X509_VERIFY_PARAM_set_hostflags(param, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
        if (X509_VERIFY_PARAM_set1_host(param, host.c_str(), 0) != 1) {
            error = "cannot set TLS hostname verification for: " + host;
            return false;
        }
#endif
    }
    return true;
}

#endif // APEX3_WITH_TLS

} // namespace tls
} // namespace apex3

#endif // APEX3_COMMON_TLSOPTIONS_H
