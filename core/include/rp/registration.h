#pragma once
#include <chrono>
#include <optional>
#include <string>
#include <string_view>

#include "rp/cipher.h"

namespace rp {

using AccountId = std::array<uint8_t, 8>;

// What the console gives a registered client. Keep it private: it is all
// anyone on the network needs to use the console.
struct Credentials {
    std::string registKey;  // as in buildWakeup()
    Block sessionKey{};
    std::array<uint8_t, 6> mac{};
    std::string name;
};

enum class RegisterError {
    None,
    BadPin,        // not 8 digits
    NoAnswer,      // the console isn't showing its number, or is unreachable
    ConnectionLost,
    Refused,       // see RegisterResult::reason
    BadReply,
};

struct RegisterResult {
    RegisterError error = RegisterError::None;
    uint32_t reason = 0;  // the console's own code when it refused
    Credentials credentials;
};

const char* describe(RegisterError error);

std::optional<uint32_t> parsePin(std::string_view text);  // spaces are allowed

struct RegisterRequest {
    Bytes body;
    Cipher cipher;  // reads the reply
};
RegisterRequest buildRegisterRequest(const AccountId& account, uint32_t pin);

// What registering takes when the console isn't at home: PSN has passed on
// two random blocks of ours and one of the console's.
struct RemoteSecrets {
    AccountId account{};
    Block ours{}, ours2{}, theirs{};
};
RegisterRequest buildRegisterRequest(const RemoteSecrets& secrets);
std::optional<Credentials> parseCredentials(std::string_view text);

// The console must be on and showing "Link Device".
RegisterResult registerWith(const std::string& address, const AccountId& account,
                            std::string_view pin, uint16_t port = 9295,
                            std::chrono::milliseconds timeout = std::chrono::seconds(5));

}  // namespace rp
