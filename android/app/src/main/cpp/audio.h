#pragma once
#include <aaudio/AAudio.h>

#include <atomic>
#include <vector>

#include "../../../../../common/audio_ring.h"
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
    AudioFormat format_;
    OpusDecoder* decoder_ = nullptr;
    AAudioStream* stream_ = nullptr;
    std::atomic<bool> lost_{false};  // the output went away, as headphones do
    std::vector<int16_t> pcm_;
    AudioRing ring_;
};

}  // namespace rp
