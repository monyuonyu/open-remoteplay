#include "video.h"

#include <SDL3/SDL.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
}

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <stdexcept>
#include <utility>

#include "rp/language.h"

namespace rp {
namespace {

constexpr size_t kMaxWaiting = 4;
constexpr unsigned kMaxWithout = 10;

constexpr AVHWDeviceType kDevices[] = {
#if defined(_WIN32)
    AV_HWDEVICE_TYPE_D3D11VA,
#elif defined(__APPLE__)
    AV_HWDEVICE_TYPE_VIDEOTOOLBOX,
#else
    AV_HWDEVICE_TYPE_VAAPI, AV_HWDEVICE_TYPE_VDPAU,
#endif
};

struct FreePacket { void operator()(AVPacket* p) const { av_packet_free(&p); } };

}  // namespace

void FreeFrame::operator()(AVFrame* f) const { av_frame_free(&f); }

Video::Video(Codec codec, std::function<void()> onPicture)
    : codec_(codec), onPicture_(std::move(onPicture)) {
    av_log_set_level(AV_LOG_ERROR);
    const bool software = std::getenv("RP_SOFTWARE") != nullptr;
    if ((software || !open(true)) && !open(false)) throw std::runtime_error(say("This computer can't decode the picture", "このパソコンでは映像を復号できません"));
    thread_ = std::thread([this] { loop(); });
}

Video::~Video() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        running_ = false;
    }
    condition_.notify_one();
    thread_.join();
    avcodec_free_context(&context_);
    av_buffer_unref(&device_);
}

bool Video::open(bool hardware) {
    const AVCodec* const decoder =
        avcodec_find_decoder(codec_ == Codec::Hevc ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
    if (!decoder) return false;
    const char* name = "CPU";
    AVPixelFormat format = AV_PIX_FMT_NONE;
    if (hardware) {
        for (const auto type : kDevices) {
            for (int i = 0; const auto* c = avcodec_get_hw_config(decoder, i); ++i)
                if (c->device_type == type && (c->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX))
                    format = c->pix_fmt;
            if (format != AV_PIX_FMT_NONE && av_hwdevice_ctx_create(&device_, type, nullptr, nullptr, 0) == 0) {
                name = av_hwdevice_get_type_name(type);
                break;
            }
            format = AV_PIX_FMT_NONE;
        }
        if (!device_) return false;
    }
    context_ = avcodec_alloc_context3(decoder);
    context_->flags |= AV_CODEC_FLAG_LOW_DELAY;
    context_->err_recognition |= AV_EF_EXPLODE;  // or it leaves out what it can't decode and says nothing
    if (device_) {
        context_->hw_device_ctx = av_buffer_ref(device_);
        context_->opaque = reinterpret_cast<void*>(static_cast<intptr_t>(format));
        context_->get_format = [](AVCodecContext* c, const AVPixelFormat* offered) {
            const auto wanted = static_cast<AVPixelFormat>(reinterpret_cast<intptr_t>(c->opaque));
            for (auto p = offered; *p != AV_PIX_FMT_NONE; ++p)
                if (*p == wanted) return wanted;
            // This card can't: the processor does it then.
            while (*offered != AV_PIX_FMT_NONE && av_pix_fmt_desc_get(*offered)->flags & AV_PIX_FMT_FLAG_HWACCEL) ++offered;
            return *offered;
        };
        context_->thread_count = 1;
    } else {
        // Threads that each take a picture would hold pictures back.
        context_->thread_type = FF_THREAD_SLICE;
        context_->thread_count = 0;
    }
    if (avcodec_open2(context_, decoder, nullptr) != 0) {
        avcodec_free_context(&context_);
        av_buffer_unref(&device_);
        return false;
    }
    SDL_Log("decoding with %s", name);
    return true;
}

void Video::setHeaders(const Bytes& headers) {
    const std::lock_guard<std::mutex> lock(mutex_);
    headers_ = headers;
}

bool Video::submit(const VideoFrame& frame) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (needsKeyframe_ && !frame.keyframe) return false;
        // Only this one goes: those that wait already count as shown, and the next are built on them.
        if (waiting_.size() >= kMaxWaiting) {
            if (++refused_ % 30 == 1) SDL_Log("decoding is behind: %u left out so far", refused_);
            return false;
        }
        needsKeyframe_ = false;
        Bytes data;
        if (frame.keyframe) data = headers_;
        data.insert(data.end(), frame.data, frame.data + frame.size);
        waiting_.push_back(std::move(data));
    }
    condition_.notify_one();
    return true;
}

Picture Video::take() {
    const std::lock_guard<std::mutex> lock(mutex_);
    return std::move(newest_);
}

void Video::loop() {
    for (;;) {
        Bytes data;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            condition_.wait(lock, [this] { return !running_ || !waiting_.empty(); });
            if (!running_) return;
            data = std::move(waiting_.front());
            waiting_.erase(waiting_.begin());
        }
        decode(data);
    }
}

void Video::giveUp(int error) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!needsKeyframe_) SDL_Log("a picture can't be decoded (%d); waiting for a whole one", error);
    needsKeyframe_ = true;
    without_ = 0;
    waiting_.clear();
}

void Video::decode(const Bytes& data) {
    const auto begin = std::chrono::steady_clock::now();
    const std::unique_ptr<AVPacket, FreePacket> packet(av_packet_alloc());
    // av_new_packet leaves the room after the data that the decoders need.
    if (!packet || av_new_packet(packet.get(), static_cast<int>(data.size())) != 0) return;
    std::copy(data.begin(), data.end(), packet->data);
    if (const int e = avcodec_send_packet(context_, packet.get()); e != 0) return giveUp(e);
    for (bool first = true;; first = false) {
        Picture picture(av_frame_alloc());
        if (!picture) return;
        if (const int e = avcodec_receive_frame(context_, picture.get()); e != 0) {
            if (e != AVERROR(EAGAIN) && e != AVERROR_EOF) return giveUp(e);
            // A console's stream gives a picture for every one that goes in.
            if (first && ++without_ >= kMaxWithout) giveUp(e);
            return;
        }
        without_ = 0;
        if (picture->hw_frames_ctx) {
            Picture copy(av_frame_alloc());
            if (!copy || av_hwframe_transfer_data(copy.get(), picture.get(), 0) != 0) return;
            av_frame_copy_props(copy.get(), picture.get());
            picture = std::move(copy);
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        decodeMs_ = decodeMs_ * 0.95 + ms * 0.05;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            newest_ = std::move(picture);
        }
        onPicture_();
    }
}

}  // namespace rp
