#include "crypto.h"

#include <mbedtls/aes.h>
#include <mbedtls/constant_time.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>
#include <mbedtls/sha256.h>
#if defined(_WIN32)
#include <windows.h>
// after windows.h
#include <bcrypt.h>
#elif defined(__linux__) && !defined(__ANDROID__)  // Android has getrandom only from 9
#include <sys/random.h>
#else
#include <stdlib.h>
#endif

#include <cerrno>
#include <stdexcept>
#include <string>

namespace rp::crypto {
namespace {

void check(int result) {
    if (result != 0) throw std::runtime_error("Mbed TLS error " + std::to_string(result));
}

}  // namespace

void random(uint8_t* out, size_t size) {
#if defined(_WIN32)
    if (::BCryptGenRandom(nullptr, out, static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw std::runtime_error("no random numbers");
#elif defined(__linux__) && !defined(__ANDROID__)  // Android has getrandom only from 9
    while (size > 0) {
        const auto n = ::getrandom(out, size, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) throw std::runtime_error("no random numbers");
        out += n;
        size -= static_cast<size_t>(n);
    }
#else
    ::arc4random_buf(out, size);
#endif
}

Secret sha256(const uint8_t* data, size_t size) {
    Secret out;
    check(mbedtls_sha256(data, size, out.data(), 0));
    return out;
}

Secret hmac(const uint8_t* key, size_t keySize, const uint8_t* data, size_t size) {
    Secret out;
    check(mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, keySize, data, size,
                          out.data()));
    return out;
}

bool equal(const uint8_t* a, const uint8_t* b, size_t size) {
    return mbedtls_ct_memcmp(a, b, size) == 0;
}

void cfb128(const Block& key, Block iv, const uint8_t* in, uint8_t* out, size_t size,
            bool encrypting) {
    mbedtls_aes_context context;
    mbedtls_aes_init(&context);
    size_t offset = 0;
    int result = mbedtls_aes_setkey_enc(&context, key.data(), 128);
    if (result == 0)
        result = mbedtls_aes_crypt_cfb128(&context,
                                          encrypting ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT,
                                          size, &offset, iv.data(), in, out);
    mbedtls_aes_free(&context);
    check(result);
}

Aes::Aes(const Block& key) : context_(std::make_unique<mbedtls_aes_context>()) {
    mbedtls_aes_init(context_.get());
    check(mbedtls_aes_setkey_enc(context_.get(), key.data(), 128));
}
Aes::~Aes() { mbedtls_aes_free(context_.get()); }
void Aes::encryptBlocks(uint8_t* data, size_t size) {
    for (size_t i = 0; i + 16 <= size; i += 16)
        check(mbedtls_aes_crypt_ecb(context_.get(), MBEDTLS_AES_ENCRYPT, data + i, data + i));
}

Gmac::Gmac() : context_(std::make_unique<mbedtls_gcm_context>()) {
    mbedtls_gcm_init(context_.get());
}
Gmac::~Gmac() { mbedtls_gcm_free(context_.get()); }
void Gmac::setKey(const Block& key) {
    check(mbedtls_gcm_setkey(context_.get(), MBEDTLS_CIPHER_ID_AES, key.data(), 128));
}
std::array<uint8_t, 4> Gmac::tag(const Block& iv, const uint8_t* data, size_t size) {
    std::array<uint8_t, 4> out;
    check(mbedtls_gcm_crypt_and_tag(context_.get(), MBEDTLS_GCM_ENCRYPT, 0, iv.data(), iv.size(),
                                    data, size, nullptr, nullptr, out.size(), out.data()));
    return out;
}

}  // namespace rp::crypto
