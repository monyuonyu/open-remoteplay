#include "thrift.h"

#include <algorithm>

namespace rp {
namespace {

constexpr size_t kLooking = 5;       // seconds
constexpr unsigned kEasy = 3, kStrained = 9;  // per cent of the pictures; a radio loses one now and then
constexpr unsigned kHopeless = 18;   // per cent: it won't get better by itself soon
constexpr unsigned kStep = 4;        // per cent
// Going too low costs many seconds of stumbling, and one step lower saves but a
// little. So it takes this many calm seconds to try a bit below what was too little.
constexpr unsigned kForget = 180;
constexpr unsigned kLowest = 800;

}  // namespace

void Thrift::update(unsigned came, unsigned lost, unsigned target) {
    if (target == 0 || came + lost == 0) return;
    seconds_.push_back({came, lost});
    if (seconds_.size() > kLooking) seconds_.pop_front();
    unsigned all = 0, missing = 0;
    for (const auto& s : seconds_) {
        all += s.came + s.lost;
        missing += s.lost;
    }
    if (missing * 100 > all * kStrained && seconds_.size() >= 3) {
        strained_ = missing * 100 > all * kHopeless ? strained_ + 1 : 0;
        calm_ = 0;
        limit_ = 0;
        floor_ = std::max(floor_, target + target / 10);
        enough_ = floor_;
        return;
    }
    strained_ = 0;
    enough_ = enough_ == 0 ? target : std::max(std::min(target, enough_), floor_);
    if (++calm_ >= kForget) {
        calm_ = 0;
        floor_ -= floor_ / 25;
    }
    if (seconds_.size() < kLooking) return;
    if (missing * 100 > all * kEasy) {
        limit_ = 0;  // some do go missing: no further for now
        return;
    }
    const unsigned next = target - target * kStep / 100;
    if (limit_ && target > limit_) return;  // still on the way
    // The console goes past where it's told to stop, by some per cent.
    limit_ = next >= std::max(floor_ + floor_ / 25, kLowest) ? next : 0;
    seconds_.clear();
}

}  // namespace rp
