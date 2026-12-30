#include "video.h"

#include <algorithm>
#include <chrono>
#include <stdexcept>

#include "log.h"

namespace rp {

VideoOutput::VideoOutput(ANativeWindow* window, const std::string& decoder, Codec codec, unsigned width, unsigned height, unsigned fps) {
    const char* const mime = codec == Codec::Hevc ? "video/hevc" : "video/avc";
    AMediaFormat* const format = AMediaFormat_new();
    AMediaFormat_setString(format, AMEDIAFORMAT_KEY_MIME, mime);
    AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_WIDTH, static_cast<int32_t>(width));
    AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_HEIGHT, static_cast<int32_t>(height));
    AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_FRAME_RATE, static_cast<int32_t>(fps));
    // Decoders that know these don't hold pictures back; others ignore them.
    AMediaFormat_setInt32(format, "low-latency", 1);
    AMediaFormat_setInt32(format, "priority", 0);
    AMediaFormat_setInt32(format, "vendor.qti-ext-dec-low-latency.enable", 1);
    const auto begin = [&](AMediaCodec* codec) {
        if (!codec) return false;
        if (AMediaCodec_configure(codec, format, window, nullptr, 0) == AMEDIA_OK && AMediaCodec_start(codec) == AMEDIA_OK) {
            codec_ = codec;
            return true;
        }
        AMediaCodec_delete(codec);
        return false;
    };
    // One that doesn't take this is no reason to do without a picture.
    const bool chosen = !decoder.empty() && begin(AMediaCodec_createCodecByName(decoder.c_str()));
    const bool ok = chosen || begin(AMediaCodec_createDecoderByType(mime));
    AMediaFormat_delete(format);
    if (!ok) throw std::runtime_error("the decoder didn't start");
    RP_LOG("decoder: %s", chosen ? decoder.c_str() : "any");
    thread_ = std::thread([this] { showPictures(); });
}

VideoOutput::~VideoOutput() {
    running_ = false;
    thread_.join();
    AMediaCodec_stop(codec_);
    AMediaCodec_delete(codec_);
}

bool VideoOutput::submit(const VideoFrame& f) {
    if (broken_) throw std::runtime_error("the decoder gave up");  // ends the session, which says so
    const auto index = AMediaCodec_dequeueInputBuffer(codec_, 12000);
    if (index < 0) {
        ++refused_;
        return false;
    }
    size_t room = 0;
    uint8_t* const to = AMediaCodec_getInputBuffer(codec_, static_cast<size_t>(index), &room);
    const size_t headers = f.keyframe ? headers_.size() : 0, size = headers + f.size;
    const bool fits = to && size <= room;
    if (fits) {
        std::copy_n(headers_.begin(), headers, to);
        std::copy_n(f.data, f.size, to + headers);
    }
    const auto time = std::chrono::duration_cast<std::chrono::microseconds>(f.firstPacket.time_since_epoch()).count();
    return AMediaCodec_queueInputBuffer(codec_, static_cast<size_t>(index), 0, fits ? size : 0,
                                        static_cast<uint64_t>(time), 0) == AMEDIA_OK && fits;
}

void VideoOutput::report(int64_t firstPacket) {
    const auto now = std::chrono::steady_clock::now();
    const double ms = double(std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count() -
                             firstPacket) / 1000;
    ++shown_;
    total_ += ms;
    worst_ = std::max(worst_, ms);
    const double seconds = std::chrono::duration<double>(now - since_).count();
    if (seconds < 5) return;
    RP_LOG("%.0f fps, first packet to screen %.1f ms (max %.1f), skipped %u, refused %u", shown_ / seconds,
           total_ / shown_, worst_, skipped_, refused_.exchange(0));
    shown_ = skipped_ = 0;
    total_ = worst_ = 0;
    since_ = now;
}

void VideoOutput::showPictures() {
    int failures = 0;  // in a row
    while (running_) {
        AMediaCodecBufferInfo info;
        auto newest = AMediaCodec_dequeueOutputBuffer(codec_, &info, 50000);
        if (newest < 0) {
            if (newest < AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
                if (failures == 0) RP_LOG("decoder: %zd", newest);
                if (++failures == 100) broken_ = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            } else {
                failures = 0;
            }
            continue;
        }
        failures = 0;
        // Of several, only the last matters.
        for (;;) {
            const auto next = AMediaCodec_dequeueOutputBuffer(codec_, &info, 0);
            if (next < 0) break;
            AMediaCodec_releaseOutputBuffer(codec_, static_cast<size_t>(newest), false);
            newest = next;
            ++skipped_;
        }
        AMediaCodec_releaseOutputBuffer(codec_, static_cast<size_t>(newest), true);
        report(info.presentationTimeUs);
    }
}

}  // namespace rp
