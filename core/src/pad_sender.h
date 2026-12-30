#pragma once
#include <array>
#include <deque>
#include <optional>

#include "rp/session.h"

namespace rp {

// Turns the state of the controller into the two kinds of packets the console
// takes: where the sticks are, and what changed on the buttons. Neither is
// acknowledged, so the last button packet is repeated a few times: a lost
// release would leave the button held down.
class PadSender {
public:
    using Clock = std::chrono::steady_clock;
    enum : uint8_t { HistoryPacket = 1, StatePacket = 6 };
    struct Packet {
        uint8_t type = 0;
        uint16_t sequence = 0;
        uint8_t extraCount = 0;  // entries less one
        Bytes payload;
    };

    void set(const PadState& pad);
    std::optional<Packet> next(Clock::time_point now);  // call until it gives nothing
    Clock::time_point deadline() const;

private:
    static constexpr size_t kRepeated = 8;  // older events sent along with new ones
    static constexpr size_t kMaxEvents = 24;
    static constexpr std::chrono::milliseconds kRepeats[] = {
        std::chrono::milliseconds(20), std::chrono::milliseconds(50),
        std::chrono::milliseconds(100), std::chrono::milliseconds(200)};
    static constexpr std::chrono::milliseconds kStateInterval{200};
    void event(std::initializer_list<uint8_t> bytes);

    PadState pad_;
    uint8_t fingerIds_[2] = {0, 0};
    uint8_t nextFinger_ = 0;
    bool sticksMoved_ = true;
    uint16_t stateSequence_ = 0;
    Clock::time_point stateSent_{};
    std::deque<Bytes> events_;  // newest first
    size_t fresh_ = 0;
    uint16_t eventCount_ = 0;
    Packet last_;
    Clock::time_point lastSent_{};
    size_t repeats_ = std::size(kRepeats);
};

}  // namespace rp
