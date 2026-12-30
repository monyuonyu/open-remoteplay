#include "audio.h"

#include <opus.h>

#include <stdexcept>

namespace rp {
namespace {
// More than this waiting is only delay. After a gap, a little silence first
// gives the next packets time to come in.
constexpr int kMaxQueuedMs = 60, kCushionMs = 15;
}  // namespace

Audio::Audio(const AudioFormat& format) : format_(format), pcm_(size_t{5760} * format.channels) {
    int error = 0;
    decoder_ = opus_decoder_create(static_cast<opus_int32>(format.rate), static_cast<int>(format.channels), &error);
    if (error != OPUS_OK) throw std::runtime_error(opus_strerror(error));
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "256");
    const SDL_AudioSpec spec{SDL_AUDIO_S16, static_cast<int>(format.channels), static_cast<int>(format.rate)};
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (stream_) SDL_ResumeAudioStreamDevice(stream_);
    else SDL_Log("no sound: %s", SDL_GetError());
}

Audio::~Audio() {
    if (stream_) SDL_DestroyAudioStream(stream_);
    if (decoder_) opus_decoder_destroy(decoder_);
}

void Audio::submit(const uint8_t* packet, size_t size) {
    if (!stream_) return;
    const int frames = opus_decode(decoder_, packet, static_cast<opus_int32>(size), pcm_.data(),
                                   packet ? 5760 : static_cast<int>(format_.samplesPerPacket), 0);
    if (frames <= 0) return;
    const int perMs = static_cast<int>(format_.rate * format_.channels * sizeof(int16_t) / 1000);
    const int queued = SDL_GetAudioStreamQueued(stream_);
    if (queued > kMaxQueuedMs * perMs) return;
    if (queued == 0) {
        const std::vector<uint8_t> silence(static_cast<size_t>(kCushionMs * perMs));
        SDL_PutAudioStreamData(stream_, silence.data(), static_cast<int>(silence.size()));
    }
    SDL_PutAudioStreamData(stream_, pcm_.data(),
                           frames * static_cast<int>(format_.channels * sizeof(int16_t)));
}

}  // namespace rp
