#pragma once
#include <memory>

#include "rp/session.h"

namespace rp {

struct AudioTimes {
    unsigned played = 0, concealed = 0, dropped = 0, underruns = 0;
    int queuedMs = 0;
    int outputMs = -1;  // waiting in the output itself
};

// Decodes Opus and plays it, keeping only as much waiting as it takes to
// play without gaps.
class AudioOutput {
public:
    explicit AudioOutput(const AudioFormat& format);
    ~AudioOutput();
    void submit(const uint8_t* packet, size_t size);  // null for a lost packet
    AudioTimes takeTimes();

private:
    struct Player;
    std::unique_ptr<Player> player_;
};

}  // namespace rp
