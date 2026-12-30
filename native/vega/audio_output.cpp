#include "audio_output.h"

#include <apmf/process.h>
#include <apmf/ptr.h>
#include <opus.h>

#include <apmf/iface/com/amazon/apmf/IProcess.h>
#include <apmf/iface/com/amazon/kepler/audio/AudioAttributes.h>
#include <apmf/iface/com/amazon/kepler/audio/AudioConfig.h>
#include <apmf/iface/com/amazon/kepler/audio/AudioContentType.h>
#include <apmf/iface/com/amazon/kepler/audio/AudioFlags.h>
#include <apmf/iface/com/amazon/kepler/audio/AudioStreamTag.h>
#include <apmf/iface/com/amazon/kepler/audio/AudioUsage.h>
#include <apmf/iface/com/amazon/kepler/audio/ChannelMask.h>
#include <apmf/iface/com/amazon/kepler/audio/IAudioFocus.h>
#include <apmf/iface/com/amazon/kepler/audio/IAudioFocusAttributes.h>
#include <apmf/iface/com/amazon/kepler/audio/IAudioFocusAttributesBuilder.h>
#include <apmf/iface/com/amazon/kepler/audio/IAudioFocusSession.h>
#include <apmf/iface/com/amazon/kepler/audio/IAudioStream.h>
#include <apmf/iface/com/amazon/kepler/audio/IAudioStreamPlayback.h>
#include <apmf/iface/com/amazon/kepler/audio/IAudioStreamPlaybackBuilder.h>
#include <apmf/iface/com/amazon/kepler/audio/SampleFormat.h>
#include <apmf/iface/com/amazon/kepler/audio/SampleLayout.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#include "log.h"

namespace rp {
namespace {

namespace audio = apmf::iface::com::amazon::kepler::audio;

// Packets waiting beyond this many (10 ms each) are delay without use: the
// output has its own buffer. The TV's clock running slow would add them up.
constexpr size_t kMaxWaiting = 5;
constexpr size_t kTrimTo = 2;

}  // namespace

struct AudioOutput::Player {
    unsigned channels = 2, rate = 48000, packetFrames = 480;
    apmf::Ptr<audio::IAudioFocusSession> focus;
    apmf::Ptr<audio::IAudioStreamPlayback> output;
    OpusDecoder* decoder = nullptr;
    size_t block = 0;  // samples the output takes at a time

    std::mutex mutex;
    std::condition_variable condition;
    std::deque<Bytes> waiting;
    bool running = true;
    AudioTimes times;
    std::atomic<int64_t> framesWritten{0};
    std::thread thread;

    ~Player() {
        if (decoder) opus_decoder_destroy(decoder);
    }

    void write(const int16_t* samples, size_t count) {
        try {
            // Blocks while the output is full, which sets the pace.
            const int bytes = output->write(apmf::detail::ArrayView<std::uint8_t const>(
                reinterpret_cast<const uint8_t*>(samples), count * sizeof *samples));
            framesWritten += bytes / static_cast<int>(channels * sizeof *samples);
        } catch (const std::exception& e) {
            log(std::string("audio: ") + e.what());
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    void loop() {
        nameThread("rp-audio");
        std::vector<int16_t> pcm, decoded(size_t{5760} * channels);
        const std::vector<int16_t> silence(block);
        int underruns = 0;
        write(silence.data(), silence.size());
        for (;;) {
            Bytes packet;
            {
                std::unique_lock<std::mutex> lock(mutex);
                condition.wait(lock, [&] { return !running || !waiting.empty(); });
                if (!running) return;
                if (waiting.size() > kMaxWaiting) {
                    times.dropped += static_cast<unsigned>(waiting.size() - kTrimTo);
                    waiting.erase(waiting.begin(), waiting.end() - kTrimTo);
                }
                packet = std::move(waiting.front());
                waiting.pop_front();
                if (packet.empty()) ++times.concealed;
                else ++times.played;
            }
            const int frames = opus_decode(decoder, packet.empty() ? nullptr : packet.data(),
                                           static_cast<opus_int32>(packet.size()), decoded.data(),
                                           static_cast<int>(packet.empty() ? packetFrames : 5760), 0);
            if (frames <= 0) continue;
            pcm.insert(pcm.end(), decoded.begin(),
                       decoded.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(frames) * channels));
            size_t at = 0;
            for (; pcm.size() - at >= block; at += block) {
                // After a gap, one block of silence gives it something to
                // play while the next packets come in.
                if (const int n = output->getUnderrunCount(); n != underruns) {
                    underruns = n;
                    write(silence.data(), silence.size());
                    const std::lock_guard<std::mutex> lock(mutex);
                    ++times.underruns;
                }
                write(pcm.data() + at, block);
            }
            pcm.erase(pcm.begin(), pcm.begin() + static_cast<std::ptrdiff_t>(at));
        }
    }
};

AudioOutput::AudioOutput(const AudioFormat& format) : player_(std::make_unique<Player>()) {
    auto& p = *player_;
    if (format.channels != 1 && format.channels != 2) throw std::runtime_error("audio channels");
    p.channels = format.channels;
    p.rate = format.rate;
    p.packetFrames = format.samplesPerPacket;
    int error = OPUS_OK;
    p.decoder = opus_decoder_create(static_cast<opus_int32>(p.rate), static_cast<int>(p.channels), &error);
    if (error != OPUS_OK) throw std::runtime_error(opus_strerror(error));

    const auto process = apmf::GetProcessObject();
    int session = -1;
    try {
        const auto focus = process->getComponent("/com.amazon.kepler.audiofocus")
                               .QueryInterface<audio::IAudioFocus>();
        p.focus = focus->makeAudioFocusSession();
        p.focus->requestAudioFocus(
            focus->makeAudioFocusAttributesBuilder()->usage(audio::AudioUsage::MEDIA)->build());
        session = p.focus->getSessionId();
    } catch (const std::exception& e) {
        log(std::string("audio focus: ") + e.what());
    }
    const auto streams = process->getComponent("/com.amazon.kepler.audiostream")
                             .QueryInterface<audio::IAudioStream>();
    audio::AudioConfig config{static_cast<int32_t>(p.rate), audio::SampleFormat::PCM_16_BIT,
                              p.channels == 2 ? audio::ChannelMask::MASK_STEREO
                                              : audio::ChannelMask::MASK_MONO,
                              audio::SampleLayout::INTERLEAVED};
    audio::AudioFlags flags{};
    flags.lowLatency = true;
    audio::AudioAttributes attributes{audio::AudioContentType::GAME, audio::AudioUsage::MEDIA, flags,
                                      audio::AudioStreamTag{""}};
    int32_t frames = 0, count = 0;
    try {
        streams->queryMinimumBufferInfo(config, attributes, &frames, &count);
    } catch (const std::exception& e) {
        log(std::string("audio buffer size: ") + e.what());
    }
    const auto builder = streams->makeAudioPlaybackBuilder();
    builder->audioConfig(config);
    builder->audioAttributes(attributes);
    if (frames > 0) builder->framesPerBuffer(frames);
    if (count > 0) builder->bufferCount(count);
    if (session >= 0) builder->audioFocusSessionId(session);
    p.output = builder->build();
    if (!p.output->initCheck()) throw std::runtime_error("audio output didn't start");
    p.block = static_cast<size_t>(std::max(p.output->getFramesPerBuffer(), 64)) * p.channels;
    p.output->start();
    log("audio started, " + std::to_string(p.output->getFramesPerBuffer()) + " x " +
        std::to_string(p.output->getBufferCount()) + " frames, latency " +
        std::to_string(p.output->getLatencyInMs()) + " ms");
    p.thread = std::thread([&p] { p.loop(); });
}

AudioOutput::~AudioOutput() {
    auto& p = *player_;
    {
        const std::lock_guard<std::mutex> lock(p.mutex);
        p.running = false;
    }
    p.condition.notify_one();
    if (p.thread.joinable()) p.thread.join();
    try {
        p.output->pause();
        p.output->flush();
        p.output->stop();
        if (p.focus) p.focus->releaseAudioFocus();
    } catch (const std::exception& e) {
        log(std::string("stopping audio: ") + e.what());
    }
}

void AudioOutput::submit(const uint8_t* packet, size_t size) {
    auto& p = *player_;
    {
        const std::lock_guard<std::mutex> lock(p.mutex);
        p.waiting.emplace_back(packet, packet + size);
    }
    p.condition.notify_one();
}

AudioTimes AudioOutput::takeTimes() {
    auto& p = *player_;
    const std::lock_guard<std::mutex> lock(p.mutex);
    auto t = p.times;
    t.queuedMs = static_cast<int>(p.waiting.size() * p.packetFrames * 1000 / p.rate);
    p.times = {};
    try {
        const auto waiting = p.framesWritten - p.output->getPresentedFrameCount();
        t.outputMs = static_cast<int>(waiting * 1000 / static_cast<int64_t>(p.rate));
    } catch (const std::exception&) {  // it can't tell just now
    }
    return t;
}

}  // namespace rp
