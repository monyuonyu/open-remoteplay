#include "path_finder.h"

#include <algorithm>

namespace rp {
namespace {

constexpr uint32_t kStunMagic = 0x2112a442;
constexpr uint32_t kKnock = 0x06000000, kAnswer = 0x07000000;
constexpr size_t kSize = 88, kOurName = 4, kTheirName = 36, kOurId = 68, kTheirId = 70, kNumber = 75, kSeenAt = 80;
constexpr auto kAgain = std::chrono::milliseconds(250);
constexpr auto kPatience = std::chrono::seconds(12);
constexpr size_t kMaxPlaces = 24;

}  // namespace

Bytes stunRequest(const std::array<uint8_t, 12>& id) {
    Bytes p(20);
    put16(&p[0], 1);
    put32(&p[4], kStunMagic);
    std::copy(id.begin(), id.end(), p.begin() + 8);
    return p;
}

std::optional<Endpoint> stunAnswer(const uint8_t* p, size_t size, const std::array<uint8_t, 12>& id) {
    if (size < 20 || get16(p) != 0x0101 || get32(p + 4) != kStunMagic || !std::equal(id.begin(), id.end(), p + 8))
        return std::nullopt;
    std::optional<Endpoint> plain;
    size_t at = 20;
    const size_t end = std::min<size_t>(size, 20 + size_t{get16(p + 2)});
    while (at + 4 <= end) {
        const uint16_t type = get16(p + at);
        const size_t length = get16(p + at + 2);
        const uint8_t* const v = p + at + 4;
        if (at + 4 + length > end) break;
        if (length >= 8 && v[1] == 1) {
            if (type == 0x0020)  // disguised, since some routers "correct" addresses they recognise
                return Endpoint{get32(v + 4) ^ kStunMagic, static_cast<uint16_t>(get16(v + 2) ^ (kStunMagic >> 16))};
            if (type == 0x0001) plain = Endpoint{get32(v + 4), get16(v + 2)};
        }
        at += 4 + (length + 3) / 4 * 4;
    }
    return plain;
}

void PathFinder::start(const Side& ours, const Side& theirs, std::vector<Endpoint> places,
                       const std::array<uint8_t, 5>& knock, Clock::time_point now) {
    ours_ = ours;
    theirs_ = theirs;
    places_ = std::move(places);
    if (places_.size() > kMaxPlaces) places_.resize(kMaxPlaces);
    knock_ = knock;
    path_.reset();
    heard_ = failed_ = false;
    started_ = true;
    next_ = now;
    end_ = now + kPatience;
    tick(now);
}

void PathFinder::knockAt(const Endpoint& place) {
    Bytes p(kSize);
    put32(&p[0], kKnock);
    std::copy(ours_.name.begin(), ours_.name.end(), p.begin() + kOurName);
    std::copy(theirs_.name.begin(), theirs_.name.end(), p.begin() + kTheirName);
    put16(&p[kOurId], ours_.id);
    put16(&p[kTheirId], theirs_.id);
    std::copy(knock_.begin(), knock_.end(), p.begin() + kNumber);
    send(place, p.data(), p.size());
}

bool PathFinder::receive(const Endpoint& from, const uint8_t* p, size_t size) {
    if (!started_ || size != kSize) return false;
    const uint32_t type = get32(p);
    if (type != kKnock && type != kAnswer) return false;
    // Seen from the console, its own name comes first.
    if (!std::equal(theirs_.name.begin(), theirs_.name.end(), p + kOurName) ||
        !std::equal(ours_.name.begin(), ours_.name.end(), p + kTheirName))
        return true;
    if (type == kAnswer) {
        if (!path_ && std::equal(knock_.begin(), knock_.end(), p + kNumber)) path_ = from;
        return true;
    }
    heard_ = true;
    Bytes a(kSize);
    put32(&a[0], kAnswer);
    std::copy(ours_.name.begin(), ours_.name.end(), a.begin() + kOurName);
    std::copy(theirs_.name.begin(), theirs_.name.end(), a.begin() + kTheirName);
    put16(&a[kOurId], ours_.id);
    put16(&a[kTheirId], theirs_.id);
    std::copy_n(p + kNumber, knock_.size(), a.begin() + kNumber);
    // Where it came from, disguised with the two numbers.
    put32(&a[kSeenAt], from.address ^ (uint32_t{ours_.id} << 16 | theirs_.id));
    put16(&a[kSeenAt + 4], from.port ^ ours_.id);
    send(from, a.data(), a.size());
    // Its router may have picked a port that nobody could tell us of.
    if (!path_ && places_.size() < kMaxPlaces && std::find(places_.begin(), places_.end(), from) == places_.end()) {
        places_.push_back(from);
        knockAt(from);
    }
    return true;
}

void PathFinder::tick(Clock::time_point now) {
    if (!started_ || failed_ || path_) return;
    if (now >= end_) {
        failed_ = true;
        return;
    }
    if (now < next_) return;
    next_ = now + kAgain;
    for (const auto& place : places_) knockAt(place);
}

Clock::time_point PathFinder::deadline() const {
    return !started_ || failed_ || path_ ? Clock::time_point::max() : std::min(next_, end_);
}

}  // namespace rp
