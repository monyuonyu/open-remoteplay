
#include <algorithm>
#include <random>
#include <string>
#include <thread>

#include "../src/net.h"
#include "../src/text.h"
#include "check.h"
#include "rp/language.h"
#include "rp/registration.h"

using namespace rp;

struct Vector {
    unsigned column;
    uint32_t pin;
    uint64_t counter;
    const char *nonce, *key, *masked, *iv, *plain, *sealed;
};
// Made with chiaki-ng's implementation, to compare against.
static const Vector kVectors[] = {
#include "cipher_vectors.inc"
};

static Block block(const char* hex) {
    const auto b = text::parseHex(hex);
    Block out{};
    CHECK(b && b->size() == out.size());
    if (b && b->size() == out.size()) std::copy(b->begin(), b->end(), out.begin());
    return out;
}

static const std::string kFields =
    "AP-Ssid: x\r\nPS5-Nickname: 居間\r\nPS5-Mac: 0a0b0c0d0e0f\r\n"
    "PS5-RegistKey: 31613262336334640000000000000000\r\nRP-KeyType: 2\r\n"
    "RP-Key: 000102030405060708090a0b0c0d0e0f\r\n";
static const AccountId kAccount = {1, 2, 3, 4, 5, 6, 7, 8};

enum class Act { Accept, Refuse, HangUp, Garbage };

// Plays the console's part with the pin 01234567, on one port for UDP and TCP.
static RegisterResult against(Act act, const char* pin) {
    net::prepare();
    const net::Handle tcp = ::socket(AF_INET, SOCK_STREAM, 0), udp = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof a;
    CHECK(::bind(tcp, reinterpret_cast<sockaddr*>(&a), size) == 0);
    ::getsockname(tcp, reinterpret_cast<sockaddr*>(&a), &size);
    CHECK(::bind(udp, reinterpret_cast<sockaddr*>(&a), size) == 0);
    ::listen(tcp, 1);
    std::thread console([&] {
        char b[4096];
        sockaddr_in from{};
        socklen_t n = sizeof from;
        ::recvfrom(udp, b, sizeof b, 0, reinterpret_cast<sockaddr*>(&from), &n);
        CHECK(std::string(b, 4) == "SRC3");
        ::sendto(udp, "RES3", 5, 0, reinterpret_cast<sockaddr*>(&from), n);
        const net::Handle c = ::accept(tcp, nullptr, nullptr);
        std::string in;
        size_t at = std::string::npos, want = 0;
        while (at == std::string::npos || in.size() < at + want) {
            const auto got = ::recv(c, b, sizeof b, 0);
            if (got <= 0) break;
            in.append(b, static_cast<size_t>(got));
            if (at == std::string::npos && (at = in.find("\r\n\r\n")) != std::string::npos) {
                at += 4;
                text::eachField(std::string_view(in).substr(0, at), [&](auto k, auto v) {
                    if (k == "Content-Length") text::parseWhole(v, want);
                });
            }
        }
        const auto body = reinterpret_cast<const uint8_t*>(in.data()) + at;
        Block masked;
        std::copy_n(body + 0x191, 8, masked.begin());
        std::copy_n(body + 0xc7, 8, masked.begin() + 8);
        const auto cipher = Cipher::forRegistering(unmaskNonce(masked, body[0] >> 3),
                                                   body[0x18d] & 31, 1234567);
        const auto plain = cipher.decrypt(0, body + 0x1e0, want - 0x1e0);
        const std::string fields(plain.begin(), plain.end());
        std::string out;
        if (act == Act::Garbage) {
            out = "HTTP/1.1 200 OK\r\nContent-Length: 40\r\n\r\n" + std::string(40, 'x');
        } else if (act == Act::Refuse || fields.find("Np-AccountId: AQIDBAUGBwg=\r\n") == std::string::npos) {
            out = "HTTP/1.1 403 Forbidden\r\nRP-Application-Reason: 80108b09\r\n\r\n";
        } else if (act == Act::Accept) {
            const auto s = cipher.encrypt(0, reinterpret_cast<const uint8_t*>(kFields.data()), kFields.size());
            out = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(s.size()) + "\r\n\r\n" +
                  std::string(s.begin(), s.end());
        }
        for (size_t i = 0; i < out.size(); i += 50) {  // in pieces, as networks do
            net::send(c, out.data() + i, std::min<size_t>(50, out.size() - i));
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        net::closeHandle(c);
    });
    auto r = registerWith("127.0.0.1", kAccount, pin, ntohs(a.sin_port), std::chrono::seconds(2));
    console.join();
    net::closeHandle(tcp);
    net::closeHandle(udp);
    return r;
}

int main() {
    {
        CHECK(std::string(describe(RegisterError::BadPin)) == "Enter the number as eight digits");
        setLanguage(Language::Japanese);
        CHECK(std::string(describe(RegisterError::BadPin)) == "番号は8桁の数字で入れてください");
        setLanguage(Language::German);
        CHECK(std::string(describe(RegisterError::BadPin)) == "Gib die Nummer mit acht Ziffern ein");
        CHECK(std::string(say("Not in the table", "表にない")) == "Not in the table");
        const auto is = [](const char* name, Language wanted) {
            Language l{};
            return languageOf(name, l) && l == wanted;
        };
        CHECK(is("zh-Hant-HK", Language::ChineseTraditional) && is("zh_TW", Language::ChineseTraditional));
        CHECK(is("zh-CN", Language::ChineseSimplified) && is("zh-Hans-HK", Language::ChineseSimplified) && is("zh", Language::ChineseSimplified));
        CHECK(is("pt_BR", Language::Portuguese) && is("de", Language::German) && is("ko-KR", Language::Korean) && is("en-", Language::English));
        Language none{};
        CHECK(!languageOf("ru-RU", none) && !languageOf("", none));
        setLanguage(Language::English);
    }
    {
        // From far away, compared with chiaki-ng as well
        Block nonce, theirs, ours, ours2;
        for (unsigned i = 0; i < 16; ++i) {
            nonce[i] = static_cast<uint8_t>(i * 17 + 3);
            theirs[i] = static_cast<uint8_t>(i * 5 + 1);
            ours[i] = static_cast<uint8_t>(200 - i * 7);
            ours2[i] = static_cast<uint8_t>(i * i);
        }
        CHECK(Cipher::forRegisteringRemotely(nonce, 0, ours, ours2, theirs).key() == block("73cdc2cdc61c7c8106c289dc02d9e68d"));
        CHECK(maskNonceRemotely(nonce, 0) == block("576f62e497a92195daf33c4296621e5a"));
        CHECK(Cipher::forRegisteringRemotely(nonce, 31, ours, ours2, theirs).key() == block("4096991408d7d7f8b75bc0f7735bc8f2"));
        CHECK(maskNonceRemotely(nonce, 31) == block("56d2329cb0cc1a4a44269b497f447234"));
    }
    for (const auto& v : kVectors) {
        const auto nonce = block(v.nonce);
        const auto cipher = Cipher::forRegistering(nonce, v.column, v.pin);
        CHECK(cipher.key() == block(v.key));
        CHECK(maskNonce(nonce, v.column) == block(v.masked));
        CHECK(unmaskNonce(block(v.masked), v.column) == nonce);
        CHECK(cipher.iv(v.counter) == block(v.iv));
        const auto plain = *text::parseHex(v.plain), sealed = *text::parseHex(v.sealed);
        CHECK(cipher.encrypt(v.counter, plain.data(), plain.size()) == sealed);
        CHECK(cipher.decrypt(v.counter, sealed.data(), sealed.size()) == plain);
    }

    CHECK(parsePin("0123 4567") == 1234567u && parsePin("99999999") == 99999999u);
    CHECK(!parsePin("1234567") && !parsePin("123456789") && !parsePin("1234567a") && !parsePin("-1234567"));

    const auto ok = against(Act::Accept, "0123 4567");
    CHECK(ok.error == RegisterError::None);
    CHECK(ok.credentials.registKey == "1a2b3c4d" && ok.credentials.name == "居間");
    CHECK(ok.credentials.sessionKey[15] == 15 && ok.credentials.mac[0] == 10);
    const auto wrong = against(Act::Accept, "7654 3210");
    CHECK(wrong.error == RegisterError::Refused && wrong.reason == 0x80108b09);
    CHECK(against(Act::Refuse, "01234567").error == RegisterError::Refused);
    CHECK(against(Act::HangUp, "01234567").error == RegisterError::ConnectionLost);
    CHECK(against(Act::Garbage, "01234567").error == RegisterError::BadReply);
    CHECK(registerWith("127.0.0.1", kAccount, "12").error == RegisterError::BadPin);
    CHECK(registerWith("127.0.0.1", kAccount, "01234567", 9, std::chrono::milliseconds(300)).error ==
          RegisterError::NoAnswer);

    std::mt19937 random(1);
    for (int i = 0; i < 100000; ++i) {
        auto s = kFields;
        for (int k = 0; k < 4; ++k) s[random() % s.size()] = static_cast<char>(random());
        s.resize(random() % (s.size() + 1));
        parseCredentials(s);
    }
    return finish();
}
