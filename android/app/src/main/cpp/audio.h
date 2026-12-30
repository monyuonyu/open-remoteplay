#pragma once
#include <aaudio/AAudio.h>

#include <atomic>
#include <vector>

#include "rp/session.h"

struct OpusDecoder;

namespace rp {

class AudioOutput {
public:
    explicit AudioOutput(const AudioFormat& format);
    ~AudioOutput();
    void submit(const uint8_t* packet, size_t size);  // null for a lost packet

private:
    void open();
    void fill(int16_t* out, size_t samples);
    AudioFormat format_;
    OpusDecoder* decoder_ = nullptr;
    AAudioStream* stream_ = nullptr;
    std::atomic<bool> lost_{false};  // the output went away, as headphones do
    std::vector<int16_t> pcm_;
    // From the session's thread to the output's, without locks.
    std::vector<int16_t> ring_;
    std::atomic<size_t> written_{0}, read_{0};
    bool playing_ = false;  // the output's thread only
};

}  // namespace rp
