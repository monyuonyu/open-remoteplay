#include "line_watch.h"

#include <array>

namespace rp {
namespace {

constexpr auto kRemembered = std::chrono::seconds(5);
constexpr double kFull = 45, kClear = 20;  // ms
constexpr unsigned kSlowDown = 10;         // per cent
constexpr unsigned kSlowDownGently = 4;
constexpr unsigned kHarmless = 3;          // per cent: it adds spare data, but doesn't slow down
// Below 2 Mbit/s the console leaves out whole pictures. The next step down
// from here would get there; what the radio loses needs the spare data more.
constexpr unsigned kLeast = 2500, kLeastLossy = 2050;

}  // namespace

void LineWatch::update(double roundTrip, uint64_t came, uint64_t lost, unsigned target, Clock::time_point now) {
    if (roundTrip > 0) trips_.push_back({now, roundTrip});
    // The shortest trip of late is the one that didn't have to wait. An old
    // one says nothing about a phone that has moved on to another mast: what
    // doesn't get shorter by sending less is the way itself.
    while (trips_.size() > 3 && trips_.front().at < now - kRemembered) trips_.pop_front();
    if (trips_.size() >= 3) {
        const auto shortest = std::min_element(trips_.begin(), trips_.end(),
                                               [](const Trip& a, const Trip& b) { return a.ms < b.ms; });
        // The middle one of three, since a single late answer is only jitter.
        std::array<double, 3> last;
        for (size_t i = 0; i < 3; ++i) last[i] = trips_[trips_.size() - 1 - i].ms;
        std::sort(last.begin(), last.end());
        queue_ = last[1] - shortest->ms;
        full_ = queue_ > (full_ ? kClear : kFull);
    }
    const auto all = came + lost;
    const bool tooMuch = limit_ > 0 && target > limit_;
    // Close to where it should get, only a little at a time.
    const auto share = !full_ && tooMuch && target < limit_ + limit_ / 4 ? kSlowDownGently : kSlowDown;
    report_ = full_ || tooMuch ? std::max<uint64_t>(all * share / 100, 1) : quiet_ ? 0 : lost;
    if (tooMuch) return;
    if (target > 0 && target < (full_ ? kLeast : kLeastLossy))
        report_ = std::min(report_, full_ ? 0 : all * kHarmless / 100);
}

}  // namespace rp
