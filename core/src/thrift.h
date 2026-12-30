#pragma once
#include <deque>

namespace rp {

// Looks for the least data that a game can still be played with, while it's
// being played. How much that is depends on the scene and on the line, so
// there's no number to write down.
//
// What tells is the share of pictures that never came, over some seconds: the
// console fits the size of the pictures to what it allows itself, but sound
// and spare data stay the same, and below some point it begins to leave
// pictures out. How long they take to arrive says nothing: that's about the
// same whatever the limit is.
//
// The console comes down quickly and goes up very slowly. So this feels its
// way down in small steps, stops at the first sign, and remembers where that
// was, for the next session to begin just above.
class Thrift {
public:
    // `floor` is what was found the last time, or 0.
    explicit Thrift(unsigned floor = 0) : enough_(floor), floor_(floor) {}

    // Once a second: the pictures that came and those that never did, and what
    // the console allows itself, in kbit/s.
    void update(unsigned came, unsigned lost, unsigned target);

    unsigned limit() const { return limit_; }  // to hold the console to; 0 to leave it alone
    unsigned enough() const { return enough_; }  // the least that did, as far as is known
    bool stuck() const { return strained_ >= kPatience; }  // needs more than the console will give soon

private:
    static constexpr unsigned kPatience = 12;
    struct Second { unsigned came, lost; };
    std::deque<Second> seconds_;
    unsigned limit_ = 0, enough_, floor_;
    unsigned strained_ = 0, calm_ = 0;
};

}  // namespace rp
