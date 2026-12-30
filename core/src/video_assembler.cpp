#include "video_assembler.h"

#include <algorithm>

#include "bytes.h"
#include "erasure.h"

namespace rp {
namespace {

// Packets that arrive out of order do so within a few milliseconds.
constexpr auto kPatience = std::chrono::milliseconds(8);
constexpr size_t kMaxPending = 4;
constexpr size_t kMaxUnits = 2048;  // as many as a packet can say; the first keyframe of a fast stream has hundreds
constexpr size_t kMaxUnitSize = 1500;
constexpr int kMaxJump = 1000;

}  // namespace

VideoAssembler::Pending* VideoAssembler::find(const VideoPacket& p, Clock::time_point now) {
    auto at = pending_.begin();
    while (at != pending_.end() && distance(at->index, p.frame) < 0) ++at;
    if (at != pending_.end() && at->index == p.frame) return &*at;

    // A data unit starts with how much shorter it is than a full unit.
    const size_t sources = p.units - p.parities;
    const size_t unitSize = p.size + (p.unit < sources ? get16(p.data) : 0);
    if (unitSize > kMaxUnitSize) return nullptr;
    Pending f;
    f.index = p.frame;
    f.profile = p.profile;
    f.sources = sources;
    f.parities = p.parities;
    f.unitSize = unitSize;
    f.stride = (unitSize + 15) / 16 * 16;
    f.present.resize(p.units);
    f.units.resize(p.units * f.stride);
    f.firstPacket = now;
    return &*pending_.insert(at, std::move(f));
}

void VideoAssembler::push(const VideoPacket& p, Clock::time_point now) {
    if (p.size < 2 || p.units == 0 || p.units > kMaxUnits || p.unit >= p.units ||
        p.parities >= p.units)
        return;
    if (!next_) next_ = p.frame;
    const int ahead = distance(p.frame, *next_);
    if (ahead < 0 || ahead > kMaxJump) return;
    auto* const f = find(p, now);
    if (!f || f->present.size() != p.units || f->parities != p.parities || f->present[p.unit] ||
        p.size > f->unitSize)
        return;
    std::copy_n(p.data, p.size, f->units.begin() + static_cast<ptrdiff_t>(p.unit * f->stride));
    f->present[p.unit] = true;
    ++f->have;
    if (p.unit < f->sources) ++f->haveSources;
    drain(now);
}

bool VideoAssembler::deliver(Pending& f) {
    const bool damaged = f.haveSources < f.sources;
    if (damaged && !restore(f.units.data(), f.unitSize, f.stride, f.sources, f.parities, f.present))
        return false;
    size_t size = 0;
    for (size_t i = 0; i < f.sources; ++i) {
        const uint8_t* const unit = f.units.data() + i * f.stride;
        const size_t shorter = get16(unit);
        if (shorter + 2 > f.unitSize) return false;
        const size_t length = f.unitSize - shorter - 2;
        std::copy_n(unit + 2, length, f.units.data() + size);
        size += length;
    }
    f.units.resize(size);
    if (onFrame) onFrame({f.index, f.profile, std::move(f.units), damaged, f.firstPacket});
    return true;
}

std::optional<Clock::time_point> VideoAssembler::deadline() const {
    // The wait starts when newer data shows that something is missing.
    if (pending_.empty() || !next_) return std::nullopt;
    if (pending_.front().index != *next_) return pending_.front().firstPacket + kPatience;
    if (pending_.size() > 1) return pending_[1].firstPacket + kPatience;
    return std::nullopt;
}

void VideoAssembler::drain(Clock::time_point now) {
    while (!pending_.empty()) {
        auto& front = pending_.front();
        if (front.index == *next_ && front.complete()) {
            const auto index = front.index;
            next_ = static_cast<uint16_t>(index + 1);
            auto frame = std::move(front);
            pending_.pop_front();
            if (!deliver(frame) && onLost) onLost(index, index);
            continue;
        }
        const auto due = deadline();
        if (!due || (now < *due && pending_.size() < kMaxPending)) return;
        const uint16_t first = *next_;
        if (front.index == first) pending_.pop_front();
        const uint16_t resume = pending_.empty() ? static_cast<uint16_t>(first + 1)
                                                 : pending_.front().index;
        next_ = resume;
        if (onLost) onLost(first, static_cast<uint16_t>(resume - 1));
    }
}

}  // namespace rp
