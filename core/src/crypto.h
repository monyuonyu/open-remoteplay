// The few primitives the protocol needs, on top of Mbed TLS.
#pragma once
#include <memory>

#include "rp/cipher.h"

struct mbedtls_aes_context;
struct mbedtls_gcm_context;

namespace rp {

using Secret = std::array<uint8_t, 32>;

namespace crypto {

void random(uint8_t* out, size_t size);
Secret sha256(const uint8_t* data, size_t size);
Secret hmac(const uint8_t* key, size_t keySize, const uint8_t* data, size_t size);
bool equal(const uint8_t* a, const uint8_t* b, size_t size);  // in constant time
void cfb128(const Block& key, Block iv, const uint8_t* in, uint8_t* out, size_t size, bool encrypting);

class Aes {
public:
    explicit Aes(const Block& key);
    ~Aes();
    void encryptBlocks(uint8_t* data, size_t size);  // whole blocks, each on its own

private:
    std::unique_ptr<mbedtls_aes_context> context_;
};

// A GCM tag over data that isn't encrypted, cut to four bytes.
class Gmac {
public:
    Gmac();
    ~Gmac();
    void setKey(const Block& key);
    std::array<uint8_t, 4> tag(const Block& iv, const uint8_t* data, size_t size);

private:
    std::unique_ptr<mbedtls_gcm_context> context_;
};

}  // namespace crypto
}  // namespace rp
