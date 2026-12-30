#pragma once
#include <charconv>
#include <optional>
#include <string>
#include <string_view>

#include "rp/cipher.h"

namespace rp::text {

inline std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

template <typename T>
bool parseWhole(std::string_view s, T& out, int base = 10) {
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), out, base);
    return error == std::errc{} && end == s.data() + s.size() && !s.empty();
}

// Calls handle(key, value) for each "key: value" line.
template <typename F>
void eachField(std::string_view s, F handle) {
    while (!s.empty()) {
        const auto end = s.find('\n');
        const auto line = s.substr(0, end);
        const auto colon = line.find(':');
        if (colon != std::string_view::npos)
            handle(trim(line.substr(0, colon)), trim(line.substr(colon + 1)));
        if (end == std::string_view::npos) break;
        s.remove_prefix(end + 1);
    }
}

inline std::optional<int> parseHttp(std::string_view reply) {
    int status = 0;
    if (reply.substr(0, 9) != "HTTP/1.1 " || !parseWhole(reply.substr(9, 3), status))
        return std::nullopt;
    return status;
}

inline std::optional<Bytes> parseHex(std::string_view s) {
    if (s.size() % 2) return std::nullopt;
    Bytes out(s.size() / 2);
    for (size_t i = 0; i < out.size(); ++i)
        if (!parseWhole(s.substr(i * 2, 2), out[i], 16)) return std::nullopt;
    return out;
}

inline std::string toBase64(const uint8_t* data, size_t size) {
    constexpr char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < size; i += 3) {
        const uint32_t v = uint32_t{data[i]} << 16 | (i + 1 < size ? uint32_t{data[i + 1]} << 8 : 0) |
                           (i + 2 < size ? data[i + 2] : 0);
        out += k[v >> 18 & 63];
        out += k[v >> 12 & 63];
        out += i + 1 < size ? k[v >> 6 & 63] : '=';
        out += i + 2 < size ? k[v & 63] : '=';
    }
    return out;
}

inline std::string toBase64(const Bytes& b) { return toBase64(b.data(), b.size()); }

inline std::optional<Bytes> parseBase64(std::string_view s) {
    while (!s.empty() && s.back() == '=') s.remove_suffix(1);
    Bytes out;
    uint32_t bits = 0;
    unsigned count = 0;
    for (const char c : s) {
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26
                    : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) return std::nullopt;
        bits = bits << 6 | static_cast<uint32_t>(v);
        if ((count += 6) >= 8) out.push_back(static_cast<uint8_t>(bits >> (count -= 8)));
    }
    return out;
}

inline std::string toHex(std::string_view s) {
    std::string out;
    for (const char c : s) {
        out += "0123456789abcdef"[static_cast<uint8_t>(c) >> 4];
        out += "0123456789abcdef"[c & 15];
    }
    return out;
}

}  // namespace rp::text
