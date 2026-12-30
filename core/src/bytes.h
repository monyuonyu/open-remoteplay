// Big-endian numbers, sequence numbers that wrap around, and just enough of
// Protocol Buffers for the console's messages.
#pragma once
#include <cstdint>
#include <functional>
#include <string_view>

#include "rp/cipher.h"

namespace rp {

inline uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
inline uint32_t get32(const uint8_t* p) { return uint32_t{get16(p)} << 16 | get16(p + 2); }
inline void put16(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 8);
    p[1] = static_cast<uint8_t>(v);
}
inline void put32(uint8_t* p, uint32_t v) {
    put16(p, v >> 16);
    put16(p + 2, v);
}

// How far a is ahead of b.
inline int distance(uint16_t a, uint16_t b) { return static_cast<int16_t>(a - b); }
inline int64_t distance(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b); }

namespace pb {

class Writer {
public:
    Writer& number(unsigned field, uint64_t value) {
        varint(uint64_t{field} << 3);
        varint(value);
        return *this;
    }
    Writer& bytes(unsigned field, const uint8_t* data, size_t size) {
        varint(uint64_t{field} << 3 | 2);
        varint(size);
        out_.insert(out_.end(), data, data + size);
        return *this;
    }
    Writer& bytes(unsigned field, std::string_view s) {
        return bytes(field, reinterpret_cast<const uint8_t*>(s.data()), s.size());
    }
    Writer& message(unsigned field, const Writer& inner) {
        return bytes(field, inner.out_.data(), inner.out_.size());
    }
    const Bytes& data() const { return out_; }

private:
    void varint(uint64_t v) {
        for (; v >= 0x80; v >>= 7) out_.push_back(static_cast<uint8_t>(v | 0x80));
        out_.push_back(static_cast<uint8_t>(v));
    }
    Bytes out_;
};

struct Field {
    unsigned id = 0;
    uint64_t number = 0;         // when it's a number
    const uint8_t* data = nullptr;  // when it's bytes
    size_t size = 0;
};

// Calls handle for each field. False when the data is malformed.
template <typename F>
bool read(const uint8_t* p, size_t size, F handle) {
    const uint8_t* const end = p + size;
    const auto varint = [&](uint64_t& v) {
        v = 0;
        for (unsigned shift = 0; shift < 64 && p < end; shift += 7) {
            v |= uint64_t{*p & 0x7fu} << shift;
            if (!(*p++ & 0x80)) return true;
        }
        return false;
    };
    while (p < end) {
        uint64_t key = 0;
        Field f;
        if (!varint(key)) return false;
        f.id = static_cast<unsigned>(key >> 3);
        switch (key & 7) {
            case 0:
                if (!varint(f.number)) return false;
                break;
            case 2:
                if (!varint(f.number) || f.number > static_cast<uint64_t>(end - p)) return false;
                f.data = p;
                f.size = static_cast<size_t>(f.number);
                p += f.size;
                break;
            case 1:
            case 5: {
                const ptrdiff_t skip = (key & 7) == 1 ? 8 : 4;
                if (end - p < skip) return false;
                p += skip;
                break;
            }
            default: return false;
        }
        handle(f);
    }
    return true;
}

}  // namespace pb
}  // namespace rp
