#include "stream_cipher.h"

#include <mbedtls/ecdh.h>
#include <mbedtls/ecp.h>

#include <algorithm>
#include <stdexcept>

namespace rp {
namespace {

// Packets are signed with a key that changes every so many positions.
constexpr uint64_t kSigningKeySpan = 45000;
constexpr uint64_t kSigningKeyStep = 44910;

void require(bool ok) {
    if (!ok) throw std::runtime_error("Mbed TLS failed");
}

int randomForMbed(void*, unsigned char* out, size_t size) {
    crypto::random(out, size);
    return 0;
}

// The console's counters are little-endian.
void addCounter(uint8_t* out, const Block& base, uint64_t add) {
    unsigned carry = 0;
    for (size_t i = 0; i < base.size(); ++i) {
        const unsigned sum = base[i] + static_cast<unsigned>(add & 0xff) + carry;
        out[i] = static_cast<uint8_t>(sum);
        carry = sum >> 8;
        add >>= 8;
    }
}

Block deriveSigningKey(const Block& base, const Block& iv, uint64_t index) {
    uint8_t in[32];
    std::copy(base.begin(), base.end(), in);
    addCounter(in + 16, iv, index * kSigningKeyStep);
    const auto digest = crypto::sha256(in, sizeof in);
    Block out;
    for (size_t i = 0; i < out.size(); ++i) out[i] = digest[i] ^ digest[i + 16];
    return out;
}

}  // namespace

struct KeyExchange::Impl {
    mbedtls_ecp_group group;
    mbedtls_mpi secret;
    mbedtls_ecp_point point;
    Impl() {
        mbedtls_ecp_group_init(&group);
        mbedtls_mpi_init(&secret);
        mbedtls_ecp_point_init(&point);
    }
    ~Impl() {
        mbedtls_ecp_group_free(&group);
        mbedtls_mpi_free(&secret);
        mbedtls_ecp_point_free(&point);
    }
};

KeyExchange::KeyExchange() : impl_(new Impl), public_(65) {
    size_t size = 0;
    require(mbedtls_ecp_group_load(&impl_->group, MBEDTLS_ECP_DP_SECP256K1) == 0 &&
            mbedtls_ecdh_gen_public(&impl_->group, &impl_->secret, &impl_->point, randomForMbed,
                                    nullptr) == 0 &&
            mbedtls_ecp_point_write_binary(&impl_->group, &impl_->point,
                                           MBEDTLS_ECP_PF_UNCOMPRESSED, &size, public_.data(),
                                           public_.size()) == 0 &&
            size == public_.size());
}

KeyExchange::~KeyExchange() = default;

Secret KeyExchange::sign(const Block& handshakeKey, const uint8_t* data, size_t size) {
    return crypto::hmac(handshakeKey.data(), handshakeKey.size(), data, size);
}

bool KeyExchange::finish(const Block& handshakeKey, const Bytes& theirKey,
                         const Bytes& theirSignature, Secret& out) const {
    const auto expected = sign(handshakeKey, theirKey.data(), theirKey.size());
    if (theirSignature.size() != expected.size() ||
        !crypto::equal(expected.data(), theirSignature.data(), expected.size()))
        return false;
    mbedtls_ecp_point theirs;
    mbedtls_mpi shared;
    mbedtls_ecp_point_init(&theirs);
    mbedtls_mpi_init(&shared);
    const bool ok =
        mbedtls_ecp_point_read_binary(&impl_->group, &theirs, theirKey.data(), theirKey.size()) == 0 &&
        mbedtls_ecp_check_pubkey(&impl_->group, &theirs) == 0 &&
        mbedtls_ecdh_compute_shared(&impl_->group, &shared, &theirs, &impl_->secret, randomForMbed,
                                    nullptr) == 0 &&
        mbedtls_mpi_write_binary(&shared, out.data(), out.size()) == 0;
    mbedtls_ecp_point_free(&theirs);
    mbedtls_mpi_free(&shared);
    return ok;
}

StreamCipher::StreamCipher(Direction direction, const Block& handshakeKey, const Secret& secret) {
    uint8_t label[21] = {1, direction, 0};
    std::copy(handshakeKey.begin(), handshakeKey.end(), label + 3);
    label[19] = 1;
    label[20] = 0;
    const auto digest = crypto::hmac(secret.data(), secret.size(), label, sizeof label);
    Block key;
    std::copy_n(digest.begin(), 16, key.begin());
    std::copy_n(digest.begin() + 16, 16, iv_.begin());
    signingBase_ = deriveSigningKey(key, iv_, 0);
    stream_ = std::make_unique<crypto::Aes>(key);
    signer_.setKey(signingBase_);
}

void StreamCipher::crypt(uint64_t position, uint8_t* data, size_t size) {
    uint8_t blocks[1024];
    size_t skip = static_cast<size_t>(position % 16);
    uint64_t counter = position / 16;
    while (size > 0) {
        const size_t take = std::min(size, sizeof blocks - skip);
        const size_t used = (skip + take + 15) / 16 * 16;
        for (size_t i = 0; i < used; i += 16) addCounter(blocks + i, iv_, counter++);
        stream_->encryptBlocks(blocks, used);
        for (size_t i = 0; i < take; ++i) data[i] ^= blocks[skip + i];
        data += take;
        size -= take;
        skip = 0;
    }
}

Block StreamCipher::signingKey(uint64_t index) const {
    return index == 0 ? signingBase_ : deriveSigningKey(signingBase_, iv_, index);
}

std::array<uint8_t, 4> StreamCipher::sign(uint64_t position, const uint8_t* packet, size_t size) {
    const uint64_t index = (position > 0 ? position - 1 : 0) / kSigningKeySpan;
    if (index != signingIndex_) {
        signer_.setKey(signingKey(index));
        signingIndex_ = index;
    }
    Block iv;
    addCounter(iv.data(), iv_, position / 16);
    return signer_.tag(iv, packet, size);
}

}  // namespace rp
