#include "thrift.h"

#include <algorithm>

namespace rp {
namespace {

constexpr double kEasy = 0.55, kStrained = 0.85;  // of the time between two pictures
constexpr unsigned kStep = 7;                     // per cent
constexpr unsigned kSure = 4;                     // easy seconds before the next step
constexpr unsigned kForget = 45;                  // calm seconds, after which what was too little may do again
constexpr unsigned kLowest = 700;

}  // namespace

void Thrift::update(std::vector<double> arrivals, unsigned missing, unsigned target) {
    if (target == 0 || arrivals.empty()) return;
    const auto at = arrivals.begin() + static_cast<std::ptrdiff_t>(arrivals.size() * 9 / 10);
    std::nth_element(arrivals.begin(), at, arrivals.end());
    const double load = *at * fps_ / 1000;
    // One picture can get lost on the way; several, or slow ones, are too little data.
    const bool strained = missing >= 2 || arrivals.size() * 10 < size_t{fps_} * 8 || load > kStrained;
    if (strained) {
        ++strained_;
        easy_ = calm_ = 0;
        limit_ = 0;
        floor_ = std::max(floor_, target + target / 8);
        enough_ = floor_;
        return;
    }
    strained_ = 0;
    if (enough_ == 0 || target < enough_) enough_ = target;
    if (++calm_ >= kForget) {
        calm_ = 0;
        floor_ -= floor_ / 12;
    }
    easy_ = load < kEasy ? easy_ + 1 : 0;
    if (easy_ < kSure) return;
    easy_ = 0;
    const unsigned next = target - target * kStep / 100;
    limit_ = next >= std::max(floor_, kLowest) ? next : 0;
}

}  // namespace rp
