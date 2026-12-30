#pragma once
#include <memory>

#include "crypto.h"

namespace rp {

// The client's half of the key exchange: secp256k1, signed with a key that
// only this client and the console know.
class KeyExchange {
public:
    KeyExchange();
    ~KeyExchange();
    const Bytes& publicKey() const { return public_; }
    static Secret sign(const Block& handshakeKey, const uint8_t* data, size_t size);
    // False when the console's key is invalid or its signature is wrong.
    bool finish(const Block& handshakeKey, const Bytes& theirKey, const Bytes& theirSignature,
                Secret& out) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    Bytes public_;
};

// One direction of the stream. Data is encrypted and packets are signed by
// their position in an endless key stream.
class StreamCipher {
public:
    enum Direction : uint8_t { ToConsole = 2, FromConsole = 3 };
    StreamCipher(Direction direction, const Block& handshakeKey, const Secret& secret);

    void crypt(uint64_t position, uint8_t* data, size_t size);  // encrypts and decrypts
    std::array<uint8_t, 4> sign(uint64_t position, const uint8_t* packet, size_t size);

private:
    Block signingKey(uint64_t index) const;

    Block iv_{}, signingBase_{};
    uint64_t signingIndex_ = 0;
    std::unique_ptr<crypto::Aes> stream_;
    crypto::Gmac signer_;
};

}  // namespace rp
