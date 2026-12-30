#include "pad_sender.h"

#include <algorithm>

#include "bytes.h"

namespace rp {
namespace {

struct ButtonCode {
    uint32_t button;
    uint8_t code;
    uint8_t pressedCode;  // 0: the code stays the same and a third byte says how far
};
constexpr ButtonCode kCodes[] = {
    {Cross, 0x88, 0},       {Circle, 0x89, 0},       {Square, 0x8a, 0},
    {Triangle, 0x8b, 0},    {Left, 0x82, 0},         {Right, 0x83, 0},
    {Up, 0x80, 0},          {Down, 0x81, 0},         {L1, 0x84, 0},
    {R1, 0x85, 0},          {L3, 0x8f, 0xaf},        {R3, 0x90, 0xb0},
    {Options, 0x8c, 0xac},  {Create, 0x8d, 0xad},    {Touchpad, 0x91, 0xb1},
    {Home, 0x8e, 0xae},
};
constexpr uint8_t kL2 = 0x86, kR2 = 0x87;

// A controller lying still: no rotation, gravity along y, facing forward.
Bytes statePayload(const PadState& pad) {
    Bytes p(28);
    p[0] = 0xa0;
    const uint16_t motion[] = {0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x9999, 0x7fff};
    for (size_t i = 0; i < std::size(motion); ++i) {  // these are little-endian
        p[1 + 2 * i] = static_cast<uint8_t>(motion[i]);
        p[2 + 2 * i] = static_cast<uint8_t>(motion[i] >> 8);
    }
    const uint32_t facing = 3 << 1 | 255u << 3 | 255u << 12 | 255u << 21;
    for (size_t i = 0; i < 4; ++i) p[13 + i] = static_cast<uint8_t>(facing >> (8 * i));
    put16(&p[17], static_cast<uint16_t>(pad.leftX));
    put16(&p[19], static_cast<uint16_t>(pad.leftY));
    put16(&p[21], static_cast<uint16_t>(pad.rightX));
    put16(&p[23], static_cast<uint16_t>(pad.rightY));
    p[27] = 1;
    return p;
}

}  // namespace

void PadSender::event(std::initializer_list<uint8_t> bytes) {
    events_.emplace_front(bytes);
    if (events_.size() > kMaxEvents) events_.pop_back();
    ++fresh_;
    ++eventCount_;
}

void PadSender::set(const PadState& pad) {
    const auto buttons = [&](bool pressed) {
        const auto changed = pad.buttons ^ pad_.buttons;
        for (const auto& c : kCodes) {
            if (!(changed & c.button) || ((pad.buttons & c.button) != 0) != pressed) continue;
            if (c.pressedCode) event({0x80, pressed ? c.pressedCode : c.code});
            else event({0x80, c.code, static_cast<uint8_t>(pressed ? 0xff : 0)});
        }
    };
    // Releases come before fingers and presses after, so that a click on the
    // touchpad always happens under a finger.
    buttons(false);
    for (size_t i = 0; i < 2; ++i) {
        const auto &now = pad.fingers[i], &before = pad_.fingers[i];
        if (now == before) continue;
        if (now.down && !before.down) fingerIds_[i] = nextFinger_++ & 0x7f;  // a new touch
        const auto& at = now.down ? now : before;
        const unsigned x = std::min<unsigned>(at.x, 1919), y = std::min<unsigned>(at.y, 1078);
        event({static_cast<uint8_t>(now.down ? 0xd0 : 0xc0), fingerIds_[i], static_cast<uint8_t>(x >> 4),
               static_cast<uint8_t>((x & 15) << 4 | y >> 8), static_cast<uint8_t>(y)});
    }
    buttons(true);
    if (pad.l2 != pad_.l2) event({0x80, kL2, pad.l2});
    if (pad.r2 != pad_.r2) event({0x80, kR2, pad.r2});
    if (!pad.sameSticks(pad_)) sticksMoved_ = true;
    pad_ = pad;
}

std::optional<PadSender::Packet> PadSender::next(Clock::time_point now) {
    if (fresh_ > 0) {
        const size_t count = std::min(events_.size(), std::max(fresh_, kRepeated));
        Packet p{HistoryPacket, static_cast<uint16_t>(eventCount_ - 1),
                 static_cast<uint8_t>(count - 1), {}};
        for (size_t i = 0; i < count; ++i)
            p.payload.insert(p.payload.end(), events_[i].begin(), events_[i].end());
        events_.resize(std::min(events_.size(), kRepeated));
        fresh_ = 0;
        last_ = p;
        lastSent_ = now;
        repeats_ = 0;
        return p;
    }
    if (repeats_ < std::size(kRepeats) && now >= lastSent_ + kRepeats[repeats_]) {
        ++repeats_;
        return last_;
    }
    if (sticksMoved_ || now >= stateSent_ + kStateInterval) {
        sticksMoved_ = false;
        stateSent_ = now;
        return Packet{StatePacket, stateSequence_++, 0, statePayload(pad_)};
    }
    return std::nullopt;
}

PadSender::Clock::time_point PadSender::deadline() const {
    auto due = stateSent_ + kStateInterval;
    if (repeats_ < std::size(kRepeats)) due = std::min(due, lastSent_ + kRepeats[repeats_]);
    return due;
}

}  // namespace rp
