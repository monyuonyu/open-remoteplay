#include "video.h"

#include <algorithm>
#include <chrono>
#include <stdexcept>

#include "log.h"

namespace rp {

VideoOutput::VideoOutput(ANativeWindow* window, Codec codec, unsigned width, unsigned height, unsigned fps) {
    const char* const mime = codec == Codec::Hevc ? "video/hevc" : "video/avc";
    codec_ = AMediaCodec_createDecoderByType(mime);
    if (!codec_) throw std::runtime_error("no decoder");
    AMediaFormat* const format = AMediaFormat_new();
    AMediaFormat_setString(format, AMEDIAFORMAT_KEY_MIME, mime);
    AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_WIDTH, static_cast<int32_t>(width));
    AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_HEIGHT, static_cast<int32_t>(height));
    AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_FRAME_RATE, static_cast<int32_t>(fps));
    // Decoders that know these don't hold pictures back; others ignore them.
    AMediaFormat_setInt32(format, "low-latency", 1);
    AMediaFormat_setInt32(format, "priority", 0);
    AMediaFormat_setInt32(format, "vendor.qti-ext-dec-low-latency.enable", 1);
    const bool ok = AMediaCodec_configure(codec_, format, window, nullptr, 0) == AMEDIA_OK &&
                    AMediaCodec_start(codec_) == AMEDIA_OK;
    AMediaFormat_delete(format);
    if (!ok) {
        AMediaCodec_delete(codec_);
        throw std::runtime_error("the decoder didn't start");
    }
    thread_ = std::thread([this] { showPictures(); });
}

VideoOutput::~VideoOutput() {
    running_ = false;
    thread_.join();
    AMediaCodec_stop(codec_);
    AMediaCodec_delete(codec_);
}

bool VideoOutput::submit(const VideoFrame& f) {
    const auto index = AMediaCodec_dequeueInputBuffer(codec_, 12000);
    if (index < 0) return false;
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

void VideoOutput::showPictures() {
    while (running_) {
        AMediaCodecBufferInfo info;
        auto newest = AMediaCodec_dequeueOutputBuffer(codec_, &info, 50000);
        if (newest < 0) {
            if (newest < AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
                RP_LOG("decoder: %zd", newest);
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            continue;
        }
        // Of several, only the last matters.
        for (;;) {
            const auto next = AMediaCodec_dequeueOutputBuffer(codec_, &info, 0);
            if (next < 0) break;
            AMediaCodec_releaseOutputBuffer(codec_, static_cast<size_t>(newest), false);
            newest = next;
        }
        AMediaCodec_releaseOutputBuffer(codec_, static_cast<size_t>(newest), true);
    }
}

}  // namespace rp
