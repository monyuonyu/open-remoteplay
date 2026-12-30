#include "reference.h"

#include <vector>

namespace rp {
namespace {

enum NalType { TrailingLast = 9, SequenceParameters = 33, PictureParameters = 34 };

// Bits of a NAL unit, without the bytes put in to keep start codes unique.
class Bits {
public:
    Bits(const uint8_t* p, const uint8_t* end) : p_(p), end_(end) {}
    uint32_t get(unsigned count) {
        uint32_t v = 0;
        while (count-- > 0) v = v << 1 | bit();
        return v;
    }
    void skip(unsigned count) {
        while (count-- > 0) bit();
    }
    uint32_t golomb() {
        unsigned zeros = 0;
        while (ok_ && bit() == 0)
            if (++zeros > 31) ok_ = false;
        return ok_ ? (uint32_t{1} << zeros) - 1 + get(zeros) : 0;
    }
    bool ok() const { return ok_; }
    bool aligned() const { return left_ == 0; }
    const uint8_t* position() const { return p_; }  // when aligned

private:
    uint32_t bit() {
        if (left_ == 0) {
            if (p_ < end_ && zeros_ >= 2 && *p_ == 3) {
                ++p_;
                zeros_ = 0;
            }
            if (p_ >= end_) {
                ok_ = false;
                return 0;
            }
            current_ = *p_++;
            zeros_ = current_ == 0 ? zeros_ + 1 : 0;
            left_ = 8;
        }
        return current_ >> --left_ & 1u;
    }
    const uint8_t *p_, *end_;
    uint8_t current_ = 0;
    unsigned left_ = 0, zeros_ = 0;
    bool ok_ = true;
};

class BitWriter {
public:
    void put(uint32_t value, unsigned count) {  // at most 32
        while (count-- > 0) {
            current_ = static_cast<uint8_t>(current_ << 1 | (value >> count & 1));
            if (++used_ == 8) flush();
        }
    }
    void golomb(uint32_t value) {
        const uint64_t coded = uint64_t{value} + 1;
        unsigned length = 0;
        while (coded >> (length + 1)) ++length;
        put(0, length);
        put(static_cast<uint32_t>(coded >> 1), length);
        put(coded & 1, 1);
    }
    // Ends as a slice header does: a one, then zeros up to a whole byte.
    Bytes finish() {
        put(1, 1);
        while (used_ != 0) put(0, 1);
        return std::move(out_);
    }

private:
    void flush() {
        if (zeros_ >= 2 && current_ <= 3) {
            out_.push_back(3);
            zeros_ = 0;
        }
        out_.push_back(current_);
        zeros_ = current_ == 0 ? zeros_ + 1 : 0;
        current_ = 0;
        used_ = 0;
    }
    Bytes out_;
    uint8_t current_ = 0;
    unsigned used_ = 0, zeros_ = 0;
};

// Where the content of the next unit begins whose type `wanted` accepts.
template <typename F>
std::optional<size_t> findUnit(const Bytes& data, size_t from, F wanted) {
    for (size_t i = from; i + 5 < data.size(); ++i)
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1 && wanted(data[i + 3] >> 1 & 63))
            return i + 5;
    return std::nullopt;
}
Bits bitsAt(const Bytes& data, size_t at) {
    return {data.data() + at, data.data() + data.size()};
}

}  // namespace

void PictureRepair::setHeaders(const Bytes& headers, Codec codec) {
    orderBits_.reset();
    if (codec != Codec::Hevc) return;
    const auto spsAt = findUnit(headers, 0, [](int type) { return type == SequenceParameters; });
    const auto ppsAt = findUnit(headers, 0, [](int type) { return type == PictureParameters; });
    if (!spsAt || !ppsAt) return;
    auto sps = bitsAt(headers, *spsAt), pps = bitsAt(headers, *ppsAt);
    sps.skip(4);
    const auto layers = sps.get(3);
    sps.skip(1 + 96);  // profile and level
    sps.golomb();
    const auto chroma = sps.golomb();
    if (chroma == 3) sps.skip(1);
    sps.golomb();  // width
    sps.golomb();  // height
    if (sps.get(1))
        for (int i = 0; i < 4; ++i) sps.golomb();
    sps.golomb();  // bit depths
    sps.golomb();
    const auto bits = sps.golomb() + 4;

    // Things that would put more fields before the ones repair() reads.
    pps.golomb();
    pps.golomb();
    const bool plain = pps.get(1) == 0 /* no dependent slices */ && pps.get(1) == 0 /* no output flag */ &&
                       pps.get(3) == 0 /* no extra bits */;
    if (sps.ok() && pps.ok() && plain && layers == 0 && bits <= 16) orderBits_ = bits;
}

bool PictureRepair::repair(Bytes& frame, const Decoded& decoded) const {
    if (!orderBits_) return false;
    const auto isSlice = [](int type) { return type <= TrailingLast; };
    const auto at = findUnit(frame, 0, isSlice);
    if (!at || findUnit(frame, *at, isSlice)) return false;  // one slice to a picture

    auto in = bitsAt(frame, *at);
    BitWriter out;
    const auto copy = [&](unsigned count) {
        const auto v = in.get(count);
        out.put(v, count);
        return v;
    };
    const auto copyGolomb = [&] {
        const auto v = in.golomb();
        out.golomb(v);
        return v;
    };
    if (copy(1) == 0) return false;  // the first slice of the picture
    copyGolomb();                    // which picture parameters
    if (copyGolomb() != 1) return false;  // a P slice
    copy(*orderBits_);
    if (copy(1)) return false;  // the list is spelled out here, not in the headers

    // The pictures to keep, each by how far it is behind the one before.
    const auto count = in.golomb(), after = in.golomb();
    if (count == 0 || count > 16 || after != 0) return false;
    struct Kept {
        unsigned back;
        bool used;
    };
    std::vector<Kept> kept;
    unsigned back = 0;
    for (uint32_t i = 0; i < count; ++i) {
        back += in.golomb() + 1;
        const bool used = in.get(1);
        if (decoded(back)) kept.push_back({back, used});
        else if (used) return false;  // built on a picture that's missing
    }
    if (!in.ok()) return false;
    if (kept.size() == count) return true;

    out.golomb(static_cast<uint32_t>(kept.size()));
    out.golomb(0);
    back = 0;
    for (const auto& k : kept) {
        out.golomb(k.back - back - 1);
        out.put(k.used, 1);
        back = k.back;
    }
    if (copy(1)) return false;  // it doesn't change the number of references
    copy(1);                    // cabac_init_flag
    copyGolomb();               // merge candidates
    copyGolomb();               // quantiser
    // If this is really where the header ends, that's visible.
    if (in.get(1) != 1) return false;
    while (!in.aligned())
        if (in.get(1) != 0) return false;
    if (!in.ok()) return false;

    const auto header = out.finish();
    Bytes fixed;
    fixed.reserve(frame.size());
    fixed.insert(fixed.end(), frame.begin(), frame.begin() + static_cast<ptrdiff_t>(*at));
    fixed.insert(fixed.end(), header.begin(), header.end());
    fixed.insert(fixed.end(), in.position(), static_cast<const uint8_t*>(frame.data() + frame.size()));
    frame = std::move(fixed);
    return true;
}

}  // namespace rp
