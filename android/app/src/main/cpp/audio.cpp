#include "audio.h"

#include <opus.h>

#include <stdexcept>

#include "log.h"

namespace rp {

AudioOutput::AudioOutput(const AudioFormat& format)
    : format_(format), pcm_(size_t{5760} * format.channels), ring_(format.rate, format.channels) {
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
        a.ring_.read(static_cast<size_t>(frames) * a.format_.channels,
                     [out](size_t i, int16_t v) { static_cast<int16_t*>(out)[i] = v; });
        return aaudio_data_callback_result_t{AAUDIO_CALLBACK_RESULT_CONTINUE};
    }, this);
    AAudioStreamBuilder_setErrorCallback(b, [](AAudioStream*, void* self, aaudio_result_t) {
        static_cast<AudioOutput*>(self)->lost_ = true;
    }, this);
    if (AAudioStreamBuilder_openStream(b, &stream_) == AAUDIO_OK) AAudioStream_requestStart(stream_);
    else RP_LOG("no sound");
    AAudioStreamBuilder_delete(b);
}

void AudioOutput::submit(const uint8_t* packet, size_t size) {
    if (lost_.exchange(false)) {
        AAudioStream_close(stream_);
        stream_ = nullptr;
        open();
    }
    const int frames = opus_decode(decoder_, packet, static_cast<opus_int32>(size), pcm_.data(),
                                   packet ? 5760 : static_cast<int>(format_.samplesPerPacket), 0);
    if (frames > 0) ring_.write(pcm_.data(), static_cast<size_t>(frames) * format_.channels);
}

}  // namespace rp
