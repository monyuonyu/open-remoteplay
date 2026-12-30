#pragma once
#include <algorithm>
#include <cstdint>

namespace rp {

// Remembers how much a line takes, for the best picture on it.
//
// The console sends every picture at the rate it's told the line has: the
// higher, the larger the large ones may be and the sooner they're all here,
// as long as nothing gets lost in those bursts. When something does it comes
// down by itself, quickly. Up again takes it many minutes, and above what it
// was told at the start it never goes. So the first session starts with the
// most there is, and each later one above what the last one came down to.
class Reach {
public:
    // Once a second: the pictures that came and those that never did, and what
    // the console allows itself, in kbit/s; 0 while it hasn't said.
    void update(unsigned came, unsigned lost, unsigned target) {
        came_ += came;
        lost_ += lost;
        if (target > 0) held_ = target;
        if (++seconds_ < kSeconds) return;
        if (held_ > 0) {
            const bool lossy = lost_ * 200 > came_ + lost_;  // then that is already more than enough
            next_ = std::clamp(lossy ? held_ : held_ / 2 * 3, kLowest, kHighest);
        }
        came_ = lost_ = 0;
        seconds_ = 0;
    }

    unsigned next() const { return next_; }  // kbit/s, or 0 while that's not known

    // Told of 300 Mbit/s and more, a PS5 sends sound but no picture. 250 works.
    static constexpr unsigned kLowest = 30000, kHighest = 240000;

private:
    static constexpr unsigned kSeconds = 30;
    unsigned next_ = 0, held_ = 0, seconds_ = 0;
    uint64_t came_ = 0, lost_ = 0;
};

}  // namespace rp
