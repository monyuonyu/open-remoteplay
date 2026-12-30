#include "rp/registration.h"

#include <algorithm>
#include <cstring>
#include <thread>

#include "crypto.h"
#include "net.h"
#include "rp/language.h"
#include "text.h"

namespace rp {
namespace {

using net::Clock;
using net::Socket;

// The request starts with random filler. Two of its bytes say which columns of
// the console's tables were used, and the masked nonce is hidden in it in two
// halves. The encrypted fields follow.
constexpr size_t kFieldsAt = 0x1e0;
constexpr size_t kKeyColumnAt = 0x18d;
constexpr size_t kNonceColumnAt = 0;
constexpr size_t kNonceFirstHalfAt = 0x191;
constexpr size_t kNonceSecondHalfAt = 0xc7;
constexpr char kClientType[] = "dabfa2ec873de5839bee8d3f4c0239c4282c07c25c6077a2931afcf0adc0d34f";
constexpr size_t kMaxReply = 16384;

// The console listens for clients only while it shows its number, and answers
// this question only then.
bool isListening(const sockaddr_in& to, Clock::time_point deadline) {
    const Socket socket(SOCK_DGRAM);
    if (!socket.connect(to, deadline)) return false;
    while (Clock::now() < deadline) {
        net::send(socket.handle(), "SRC3", 5);
        if (!socket.waitFor(POLLIN, std::min(deadline, Clock::now() + std::chrono::milliseconds(500))))
            continue;
        char reply[256];
        const auto n = net::receive(socket.handle(), reply, sizeof reply);
        if (n >= 4 && std::memcmp(reply, "RES3", 4) == 0) return true;
        if (n < 0) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return false;
}

}  // namespace

const char* describe(RegisterError error) {
    switch (error) {
        case RegisterError::None: return say("Set up", "登録できました");
        case RegisterError::BadPin: return say("Enter the number as eight digits", "番号は8桁の数字で入れてください");
        case RegisterError::NoAnswer: return say("The PS5 isn't waiting for a device. Open its Link Device screen",
                                          "PS5 が登録を待っていません。「機器をリンク」の画面を開いてください");
        case RegisterError::ConnectionLost: return say("The connection to the PS5 was cut off",
                                          "PS5 との通信が途中で切れました");
        case RegisterError::Refused: return say("The PS5 refused. Check the number and the account",
                                          "PS5 に断られました。番号とアカウントを確かめてください");
        case RegisterError::BadReply: return say("The PS5's answer couldn't be read", "PS5 の返事を読めませんでした");
    }
    return "";
}

std::optional<uint32_t> parsePin(std::string_view text) {
    std::string digits;
    for (char c : text)
        if (c != ' ') digits += c;
    uint32_t pin = 0;
    if (digits.size() != 8 || !std::all_of(digits.begin(), digits.end(),
                                           [](char c) { return c >= '0' && c <= '9'; }) ||
        !text::parseWhole(std::string_view(digits), pin))
        return std::nullopt;
    return pin;
}

namespace {

template <typename Mask, typename MakeCipher>
RegisterRequest build(const AccountId& account, Mask mask, MakeCipher makeCipher) {
    Bytes body(kFieldsAt);
    crypto::random(body.data(), body.size());
    const auto nonce = randomBlock();
    const Block masked = mask(nonce, body[kNonceColumnAt] >> 3);
    std::copy_n(masked.begin(), 8, body.begin() + kNonceFirstHalfAt);
    std::copy_n(masked.begin() + 8, 8, body.begin() + kNonceSecondHalfAt);
    const Cipher cipher = makeCipher(nonce, body[kKeyColumnAt] & 31);

    const auto fields = std::string("Client-Type: ") + kClientType + "\r\nNp-AccountId: " +
                        text::toBase64(account.data(), account.size()) + "\r\n";
    const auto sealed =
        cipher.encrypt(0, reinterpret_cast<const uint8_t*>(fields.data()), fields.size());
    body.insert(body.end(), sealed.begin(), sealed.end());
    return {std::move(body), cipher};
}

}  // namespace

RegisterRequest buildRegisterRequest(const AccountId& account, uint32_t pin) {
    return build(account, maskNonce,
                 [&](const Block& nonce, unsigned column) { return Cipher::forRegistering(nonce, column, pin); });
}

RegisterRequest buildRegisterRequest(const RemoteSecrets& s) {
    return build(s.account, maskNonceRemotely, [&](const Block& nonce, unsigned column) {
        return Cipher::forRegisteringRemotely(nonce, column, s.ours, s.ours2, s.theirs);
    });
}

std::optional<Credentials> parseCredentials(std::string_view input) {
    Credentials c;
    bool haveRegistKey = false, haveKey = false, haveMac = false;
    text::eachField(input, [&](std::string_view key, std::string_view value) {
        if (key == "PS5-Nickname") {
            c.name = value;
        } else if (key == "PS5-RegistKey") {
            // Hexadecimal of text that is itself hexadecimal, padded with zeros.
            const auto bytes = text::parseHex(value);
            if (!bytes) return;
            c.registKey.assign(bytes->begin(), std::find(bytes->begin(), bytes->end(), 0));
            uint32_t number = 0;
            haveRegistKey = c.registKey.size() <= 8 &&
                            text::parseWhole(std::string_view(c.registKey), number, 16);
        } else if (key == "RP-Key") {
            const auto bytes = text::parseHex(value);
            haveKey = bytes && bytes->size() == c.sessionKey.size();
            if (haveKey) std::copy(bytes->begin(), bytes->end(), c.sessionKey.begin());
        } else if (key == "PS5-Mac") {
            const auto bytes = text::parseHex(value);
            haveMac = bytes && bytes->size() == c.mac.size();
            if (haveMac) std::copy(bytes->begin(), bytes->end(), c.mac.begin());
        }
    });
    if (!haveRegistKey || !haveKey || !haveMac) return std::nullopt;
    return c;
}

RegisterResult registerWith(const std::string& address, const AccountId& account,
                            std::string_view pinText, uint16_t port,
                            std::chrono::milliseconds timeout) {
    const auto fail = [](RegisterError e, uint32_t reason = 0) {
        return RegisterResult{e, reason, {}};
    };
    const auto pin = parsePin(pinText);
    if (!pin) return fail(RegisterError::BadPin);

    const auto to = net::parseAddress(address, port);
    if (!to || !isListening(*to, Clock::now() + timeout))
        return fail(RegisterError::NoAnswer);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));  // it isn't ready at once

    const auto request = buildRegisterRequest(account, *pin);
    // The second line looks like a mistake, but it's what Sony's client sends.
    const auto head = "POST /sie/ps5/rp/sess/rgst HTTP/1.1\r\n HTTP/1.1\r\nHOST: " + address +
                      "\r\nUser-Agent: remoteplay Windows\r\nConnection: close\r\nContent-Length: " +
                      std::to_string(request.body.size()) + "\r\nRP-Version: 1.0\r\n\r\n";
    const auto deadline = Clock::now() + timeout;
    const Socket socket(SOCK_STREAM);
    if (!socket.connect(*to, deadline) || !socket.sendAll(head.data(), head.size(), deadline) ||
        !socket.sendAll(request.body.data(), request.body.size(), deadline))
        return fail(RegisterError::ConnectionLost);

    std::string body;
    const auto reply = socket.readHeader(body, deadline);
    if (!reply) return fail(RegisterError::ConnectionLost);
    const auto answer = text::parseHttp(*reply);
    if (!answer) return fail(RegisterError::BadReply);
    uint32_t reason = 0;
    size_t bodySize = 0;
    text::eachField(*reply, [&](std::string_view key, std::string_view value) {
        if (key == "Content-Length" && !text::parseWhole(value, bodySize)) bodySize = 0;
        if (key == "RP-Application-Reason") text::parseWhole(value, reason, 16);
    });
    if (*answer != 200) return fail(RegisterError::Refused, reason);
    if (bodySize == 0 || bodySize > kMaxReply) return fail(RegisterError::BadReply);
    while (body.size() < bodySize) {
        char buffer[2048];
        const auto n = socket.read(buffer, sizeof buffer, deadline);
        if (n == 0) return fail(RegisterError::ConnectionLost);
        body.append(buffer, n);
    }
    const auto plain = request.cipher.decrypt(
        0, reinterpret_cast<const uint8_t*>(body.data()), bodySize);
    auto credentials =
        parseCredentials({reinterpret_cast<const char*>(plain.data()), plain.size()});
    if (!credentials) return fail(RegisterError::BadReply);
    return {RegisterError::None, 0, std::move(*credentials)};
}

}  // namespace rp
