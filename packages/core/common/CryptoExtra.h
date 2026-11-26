#ifndef APEX3_COMMON_CRYPTOEXTRA_H
#define APEX3_COMMON_CRYPTOEXTRA_H

#include "common/Encoding.h"
#include "common/Hmac.h"

#include <string>

#ifdef APEX3_WITH_TLS
#include <openssl/evp.h>
#include <openssl/rand.h>
#endif

namespace apex3 {
namespace cryptoextra {

// PBKDF2-HMAC-SHA256 as lowercase hex. Bounds keep a script from requesting an
// unbounded amount of work (and an unbounded allocation).
inline bool pbkdf2Hex(const std::string& password, const std::string& salt,
                      long long iterations, long long length, std::string& out) {
    if (iterations <= 0 || iterations > 1000000) return false;
    if (length <= 0 || length > 1024) return false;
    out = encoding::hexEncode(pbkdf2Sha256(
        password, salt, static_cast<int>(iterations),
        static_cast<std::size_t>(length)));
    return true;
}

// AES-256-GCM (also accepts 128/192-bit keys) with a fresh 12-byte IV. The
// returned hex string lays out IV || ciphertext || 16-byte tag, so decryption
// is a pure function of (payload, key). Both engines call this same helper,
// which keeps output byte-identical for a given key and plaintext.
inline bool aesGcmEncrypt(const std::string& plain, const std::string& keyHex,
                          std::string& outHex) {
#ifdef APEX3_WITH_TLS
    std::string key;
    if (!encoding::hexDecode(keyHex, key)) return false;
    if (key.size() != 16 && key.size() != 24 && key.size() != 32) return false;
    unsigned char iv[12];
    if (RAND_bytes(iv, 12) != 1) return false;

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    const EVP_CIPHER* cipher = key.size() == 16 ? EVP_aes_128_gcm()
                             : key.size() == 24 ? EVP_aes_192_gcm()
                                                : EVP_aes_256_gcm();
    std::string encrypted(plain.size() + 32, '\0');
    unsigned char tag[16];
    int first = 0;
    int second = 0;
    bool ok = false;
    do {
        if (EVP_EncryptInit_ex(ctx, cipher, NULL, NULL, NULL) != 1) break;
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, NULL) != 1) break;
        if (EVP_EncryptInit_ex(ctx, NULL, NULL,
                reinterpret_cast<const unsigned char*>(key.data()), iv) != 1) break;
        if (EVP_EncryptUpdate(ctx,
                reinterpret_cast<unsigned char*>(&encrypted[0]), &first,
                reinterpret_cast<const unsigned char*>(plain.data()),
                static_cast<int>(plain.size())) != 1) break;
        if (EVP_EncryptFinal_ex(ctx,
                reinterpret_cast<unsigned char*>(&encrypted[0]) + first,
                &second) != 1) break;
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tag) != 1) break;
        ok = true;
    } while (false);
    EVP_CIPHER_CTX_free(ctx);
    if (!ok) return false;

    std::string payload(reinterpret_cast<const char*>(iv), 12);
    payload.append(encrypted, 0, static_cast<std::size_t>(first + second));
    payload.append(reinterpret_cast<const char*>(tag), 16);
    outHex = encoding::hexEncode(payload);
    return true;
#else
    (void)plain; (void)keyHex; (void)outHex;
    return false;
#endif
}

inline bool aesGcmDecrypt(const std::string& payloadHex,
                          const std::string& keyHex, std::string& outPlain) {
#ifdef APEX3_WITH_TLS
    std::string key;
    std::string payload;
    if (!encoding::hexDecode(keyHex, key)) return false;
    if (!encoding::hexDecode(payloadHex, payload)) return false;
    if (key.size() != 16 && key.size() != 24 && key.size() != 32) return false;
    if (payload.size() < 28) return false; // 12-byte IV + 16-byte tag
    const EVP_CIPHER* cipher = key.size() == 16 ? EVP_aes_128_gcm()
                             : key.size() == 24 ? EVP_aes_192_gcm()
                                                : EVP_aes_256_gcm();
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    std::string decrypted(payload.size() - 28 + 32, '\0');
    int first = 0;
    int second = 0;
    bool ok = false;
    do {
        if (EVP_DecryptInit_ex(ctx, cipher, NULL, NULL, NULL) != 1) break;
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, NULL) != 1) break;
        if (EVP_DecryptInit_ex(ctx, NULL, NULL,
                reinterpret_cast<const unsigned char*>(key.data()),
                reinterpret_cast<const unsigned char*>(payload.data())) != 1) break;
        const std::size_t cipherBytes = payload.size() - 28;
        if (EVP_DecryptUpdate(ctx,
                reinterpret_cast<unsigned char*>(&decrypted[0]), &first,
                reinterpret_cast<const unsigned char*>(payload.data()) + 12,
                static_cast<int>(cipherBytes)) != 1) break;
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16,
                reinterpret_cast<void*>(
                    const_cast<char*>(payload.data() + 12 + cipherBytes))) != 1) break;
        if (EVP_DecryptFinal_ex(ctx,
                reinterpret_cast<unsigned char*>(&decrypted[0]) + first,
                &second) != 1) break;
        ok = true;
    } while (false);
    EVP_CIPHER_CTX_free(ctx);
    if (!ok) return false;
    outPlain.assign(decrypted, 0, static_cast<std::size_t>(first + second));
    return true;
#else
    (void)payloadHex; (void)keyHex; (void)outPlain;
    return false;
#endif
}

} // namespace cryptoextra
} // namespace apex3

#endif // APEX3_COMMON_CRYPTOEXTRA_H
