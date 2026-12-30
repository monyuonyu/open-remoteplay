#pragma once
#include <algorithm>
#include <cstdint>

namespace rp {

// Finds how fast a line is, for the best picture on it: what to tell the
// console the next time.
//
// The console sends every picture at the rate it's told the line has. So more
// makes large pictures larger and all of them sooner, as long as nothing gets
// lost in those bursts. It comes down by itself when something does, but
// doesn't go above what it was told at the start. Only a new session can.
class Reach {
public:
    explicit Reach(unsigned began) : began_(began), next_(began) {}

    // Once a second: the pictures that came and those that never did, the data
    // they took and what the console allows itself, both in kbit/s.
    void update(unsigned came, unsigned lost, unsigned used, unsigned target) {
        came_ += came;
        lost_ += lost;
        used_ += used;
        lowest_ = std::min(lowest_, target);
        if (++seconds_ < kSeconds) return;
        const auto all = came_ + lost_;
        if (lost_ * 200 > all) {  // more than one in 200
            next_ = std::max(kLowest, began_ / 3 * 2);
            lossy_ = true;
        } else if (!lossy_ && lost_ * 1000 <= all && used_ / kSeconds >= kWorthIt && lowest_ >= began_ / 5 * 4) {
            next_ = std::min(kHighest, began_ / 2 * 3);
        }
        came_ = lost_ = used_ = 0;
        seconds_ = 0;
        lowest_ = ~0u;
    }

    unsigned next() const { return next_; }  // kbit/s

    // Told of 300 Mbit/s and more, a PS5 sends sound but no picture. 250 works.
    static constexpr unsigned kLowest = 30000, kHighest = 240000;

private:
    static constexpr unsigned kSeconds = 60;
    static constexpr unsigned kWorthIt = 8000;  // kbit/s: a menu that hardly moves proves nothing
    unsigned began_, next_, seconds_ = 0, lowest_ = ~0u;
    uint64_t came_ = 0, lost_ = 0, used_ = 0;
    bool lossy_ = false;
};

}  // namespace rp
