#pragma once
#include <cstdint>
#include <vector>

namespace rp {

// Looks for the least data that a game can still be played with, while it's
// being played. How much that is depends on the scene, so there's no number
// to write down. What tells is how long pictures take to arrive: the console
// leaves out those that it can't get out in time, and they take longer and
// longer before it comes to that.
//
// The console comes down quickly and goes up very slowly. So this feels its
// way down in small steps, stops short of trouble, and remembers where that
// was, for the next session to begin just above.
class Thrift {
public:
    explicit Thrift(unsigned fps) : fps_(fps) {}

    // Once a second: how long each picture took to arrive, in ms, how many never
    // did, and what the console allows itself, in kbit/s.
    void update(std::vector<double> arrivals, unsigned missing, unsigned target);

    unsigned limit() const { return limit_; }  // to hold the console to; 0 to leave it alone
    unsigned enough() const { return enough_; }  // the least that did, as far as is known
    bool stuck() const { return strained_ >= kPatience; }  // needs more than the console will give soon

private:
    static constexpr unsigned kPatience = 8;
    unsigned fps_, limit_ = 0, enough_ = 0, floor_ = 0;
    unsigned easy_ = 0, strained_ = 0, calm_ = 0;
};

}  // namespace rp
