#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rp {

using Block = std::array<uint8_t, 16>;
using Bytes = std::vector<uint8_t>;

Block randomBlock();

// The cipher of a PS5's control traffic: AES-128 in CFB mode, where message
// number `counter` gets its own IV, derived from the nonce.
class Cipher {
public:
    Cipher(const Block& key, const Block& nonce) : key_(key), nonce_(nonce) {}

    // Registering: the key depends on the number shown on the console. `column`
    // (0 to 31) picks the constants to mix in.
    static Cipher forRegistering(const Block& nonce, unsigned column, uint32_t pin);

    // The same from far away: `ours` and `ours2` went to the console through PSN,
    // and `theirs` came back the same way.
    static Cipher forRegisteringRemotely(const Block& nonce, unsigned column, const Block& ours,
                                         const Block& ours2, const Block& theirs);

    // Connecting: from the nonce the console sent and the key from registering.
    static Cipher forSession(const Block& consoleNonce, const Block& sessionKey);

    Bytes encrypt(uint64_t counter, const uint8_t* data, size_t size) const;
    Bytes decrypt(uint64_t counter, const uint8_t* data, size_t size) const;
    Block iv(uint64_t counter) const;
    const Block& key() const { return key_; }

private:
    Bytes run(uint64_t counter, const uint8_t* data, size_t size, bool encrypting) const;
    Block key_;
    Block nonce_;
};

// How the nonce travels in a registration request, and back.
Block maskNonce(const Block& nonce, unsigned column);
Block maskNonceRemotely(const Block& nonce, unsigned column);
Block unmaskNonce(const Block& masked, unsigned column);

}  // namespace rp
