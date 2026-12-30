#pragma once
#include <SDL3/SDL.h>

#include <vector>

#include "rp/session.h"

struct OpusDecoder;

namespace rp {

class Audio {
public:
    explicit Audio(const AudioFormat& format);
    ~Audio();
    void submit(const uint8_t* packet, size_t size);  // null for a lost packet

private:
    AudioFormat format_;
    OpusDecoder* decoder_ = nullptr;
    SDL_AudioStream* stream_ = nullptr;
    std::vector<int16_t> pcm_;
};

}  // namespace rp
