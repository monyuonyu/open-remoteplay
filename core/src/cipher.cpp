#include "rp/cipher.h"

#include <algorithm>
#include <stdexcept>

#include "crypto.h"
#include "ps5_tables.h"

namespace rp {
namespace {

constexpr uint8_t kIvKey[16] = {0x46, 0x46, 0x87, 0xb3, 0x49, 0xca, 0x8c, 0xe8,
                                0x59, 0xc5, 0x27, 0x0f, 0x5d, 0x7a, 0x69, 0xd6};
constexpr unsigned kColumns = 32;

void checkColumn(unsigned column) {
    if (column >= kColumns) throw std::out_of_range("table column");
}

}  // namespace

Block randomBlock() {
    Block b;
    crypto::random(b.data(), b.size());
    return b;
}

Cipher Cipher::forRegistering(const Block& nonce, unsigned column, uint32_t pin) {
    checkColumn(column);
    Block key;
    for (size_t i = 0; i < key.size(); ++i) key[i] = ps5::kRegisterKeyTable[i * kColumns + column];
    for (size_t i = 0; i < 4; ++i) key[12 + i] ^= static_cast<uint8_t>(pin >> (24 - 8 * i));
    return {key, nonce};
}

Cipher Cipher::forRegisteringRemotely(const Block& nonce, unsigned column, const Block& ours,
                                      const Block& ours2, const Block& theirs) {
    checkColumn(column);
    const auto mixed = Cipher(ours, ours2).encrypt(0, theirs.data(), theirs.size());
    Block key;
    for (size_t i = 0; i < key.size(); ++i) key[i] = ps5::kRemoteKeyTable[i * kColumns + column] ^ mixed[i];
    return {key, nonce};
}

Cipher Cipher::forSession(const Block& theirs, const Block& sessionKey) {
    constexpr size_t kRow = 0x70;
    const uint8_t* const nonceRow = ps5::kSessionNonceTable + (theirs[0] >> 3) * kRow;
    const uint8_t* const keyRow = ps5::kSessionKeyTable + (theirs[7] >> 3) * kRow;
    Block key, nonce;
    for (size_t i = 0; i < key.size(); ++i) {
        nonce[i] = static_cast<uint8_t>((theirs[i] - 0x2d - i) ^ nonceRow[i]);
        key[i] = static_cast<uint8_t>((sessionKey[i] + 0x18 + i) ^ theirs[i] ^ keyRow[i]);
    }
    return {key, nonce};
}

Block Cipher::iv(uint64_t counter) const {
    uint8_t message[24];
    std::copy(nonce_.begin(), nonce_.end(), message);
    for (size_t i = 0; i < 8; ++i) message[16 + i] = static_cast<uint8_t>(counter >> (56 - 8 * i));
    const auto digest = crypto::hmac(kIvKey, sizeof kIvKey, message, sizeof message);
    Block out;
    std::copy_n(digest.begin(), out.size(), out.begin());
    return out;
}

Bytes Cipher::run(uint64_t counter, const uint8_t* data, size_t size, bool encrypting) const {
    Bytes out(size);
    if (size > 0) crypto::cfb128(key_, iv(counter), data, out.data(), size, encrypting);
    return out;
}

Bytes Cipher::encrypt(uint64_t counter, const uint8_t* data, size_t size) const {
    return run(counter, data, size, true);
}

Bytes Cipher::decrypt(uint64_t counter, const uint8_t* data, size_t size) const {
    return run(counter, data, size, false);
}

Block maskNonce(const Block& nonce, unsigned column) {
    checkColumn(column);
    Block out;
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<uint8_t>((nonce[i] ^ ps5::kRegisterNonceTable[i * kColumns + column]) -
                                      0x2d + i);
    return out;
}

Block maskNonceRemotely(const Block& nonce, unsigned column) {
    checkColumn(column);
    Block out;
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<uint8_t>(nonce[i] - i + 0x2b) ^ ps5::kRemoteNonceTable[i * kColumns + column];
    return out;
}

Block unmaskNonce(const Block& masked, unsigned column) {
    checkColumn(column);
    Block out;
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<uint8_t>((masked[i] + 0x2d - i) ^
                                      ps5::kRegisterNonceTable[i * kColumns + column]);
    return out;
}

}  // namespace rp
