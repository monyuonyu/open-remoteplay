#include "audio.h"

#include <opus.h>

#include <algorithm>
#include <stdexcept>

#include "log.h"

namespace rp {
namespace {
constexpr size_t kMaxMs = 70;     // more waiting than this is only delay
constexpr size_t kCushionMs = 20;  // what it takes to begin, and again after a gap
}  // namespace

AudioOutput::AudioOutput(const AudioFormat& format)
    : format_(format), pcm_(size_t{5760} * format.channels), ring_(size_t{format.rate} * format.channels / 2) {
    int error = 0;
    decoder_ = opus_decoder_create(static_cast<opus_int32>(format.rate), static_cast<int>(format.channels), &error);
    if (error != OPUS_OK) throw std::runtime_error(opus_strerror(error));
    open();
}

AudioOutput::~AudioOutput() {
    if (stream_) AAudioStream_close(stream_);
    opus_decoder_destroy(decoder_);
}

void AudioOutput::open() {
    AAudioStreamBuilder* b = nullptr;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return;
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(b, static_cast<int32_t>(format_.channels));
    AAudioStreamBuilder_setSampleRate(b, static_cast<int32_t>(format_.rate));
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setDataCallback(b, [](AAudioStream*, void* self, void* out, int32_t frames) {
        auto& a = *static_cast<AudioOutput*>(self);
        a.fill(static_cast<int16_t*>(out), static_cast<size_t>(frames) * a.format_.channels);
        return aaudio_data_callback_result_t{AAUDIO_CALLBACK_RESULT_CONTINUE};
    }, this);
    AAudioStreamBuilder_setErrorCallback(b, [](AAudioStream*, void* self, aaudio_result_t) {
        static_cast<AudioOutput*>(self)->lost_ = true;
    }, this);
    if (AAudioStreamBuilder_openStream(b, &stream_) == AAUDIO_OK) AAudioStream_requestStart(stream_);
    else RP_LOG("no sound");
    AAudioStreamBuilder_delete(b);
}

void AudioOutput::fill(int16_t* out, size_t samples) {
    const size_t at = read_.load(std::memory_order_relaxed);
    const size_t have = written_.load(std::memory_order_acquire) - at;
    if (!playing_ && have >= kCushionMs * format_.rate * format_.channels / 1000) playing_ = true;
    const size_t take = playing_ ? std::min(have, samples) : 0;
    for (size_t i = 0; i < take; ++i) out[i] = ring_[(at + i) % ring_.size()];
    std::fill(out + take, out + samples, int16_t{0});
    if (take < samples) playing_ = false;
    read_.store(at + take, std::memory_order_release);
}

void AudioOutput::submit(const uint8_t* packet, size_t size) {
    if (lost_.exchange(false)) {
        AAudioStream_close(stream_);
        stream_ = nullptr;
        open();
    }
    const int frames = opus_decode(decoder_, packet, static_cast<opus_int32>(size), pcm_.data(),
                                   packet ? 5760 : static_cast<int>(format_.samplesPerPacket), 0);
    if (frames <= 0) return;
    const size_t count = static_cast<size_t>(frames) * format_.channels;
    const size_t at = written_.load(std::memory_order_relaxed);
    const size_t waiting = at - read_.load(std::memory_order_acquire);
    if (waiting + count > kMaxMs * format_.rate * format_.channels / 1000) return;
    for (size_t i = 0; i < count; ++i) ring_[(at + i) % ring_.size()] = pcm_[i];
    written_.store(at + count, std::memory_order_release);
}

}  // namespace rp
