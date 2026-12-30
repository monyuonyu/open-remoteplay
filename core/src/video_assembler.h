#pragma once
#include <chrono>
#include <deque>
#include <functional>
#include <optional>
#include <vector>

#include "rp/cipher.h"

namespace rp {

using Clock = std::chrono::steady_clock;

struct VideoPacket {
    uint16_t frame = 0;
    unsigned unit = 0;
    unsigned units = 0;     // in the frame, parity included
    unsigned parities = 0;
    unsigned profile = 0;   // which of the announced resolutions
    const uint8_t* data = nullptr;
    size_t size = 0;
};

struct AssembledFrame {
    uint16_t index = 0;
    unsigned profile = 0;
    Bytes data;
    bool restored = false;  // from parity units
    Clock::time_point firstPacket{};
};

// Puts packets back together into frames, in order, without waiting any
// longer than it has to: a frame goes out as soon as enough of it has
// arrived, and one that's stuck is given up shortly after newer data shows up.
class VideoAssembler {
public:
    std::function<void(AssembledFrame&&)> onFrame;
    std::function<void(uint16_t first, uint16_t last)> onLost;

    void push(const VideoPacket& packet, Clock::time_point now);
    void tick(Clock::time_point now) { drain(now); }
    std::optional<Clock::time_point> deadline() const;

private:
    struct Pending {
        uint16_t index = 0;
        unsigned profile = 0;
        size_t sources = 0, parities = 0, unitSize = 0, stride = 0;
        size_t haveSources = 0, have = 0;
        std::vector<bool> present;
        Bytes units;
        Clock::time_point firstPacket{};
        bool complete() const { return have >= sources && sources > 0; }
    };
    Pending* find(const VideoPacket& packet, Clock::time_point now);
    void drain(Clock::time_point now);
    bool deliver(Pending& frame);

    std::deque<Pending> pending_;
    std::optional<uint16_t> next_;
};

}  // namespace rp
