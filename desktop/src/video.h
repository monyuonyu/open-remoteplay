#pragma once
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "rp/session.h"

struct AVBufferRef;
struct AVCodecContext;
struct AVFrame;

namespace rp {

struct FreeFrame { void operator()(AVFrame* f) const; };
using Picture = std::unique_ptr<AVFrame, FreeFrame>;

// Decodes on a thread of its own, on the graphics hardware where it can, and
// keeps only the newest picture.
class Video {
public:
    Video(Codec codec, std::function<void()> onPicture);
    ~Video();
    void setHeaders(const Bytes& headers);
    bool submit(const VideoFrame& frame);  // false when decoding fell behind
    Picture take();
    double decodeMs() const { return decodeMs_; }

private:
    bool open(bool hardware);
    void loop();
    void decode(const Bytes& data);

    const Codec codec_;
    const std::function<void()> onPicture_;
    AVCodecContext* context_ = nullptr;
    AVBufferRef* device_ = nullptr;
    std::atomic<double> decodeMs_{0};

    std::mutex mutex_;
    std::condition_variable condition_;
    std::vector<Bytes> waiting_;
    Bytes headers_;
    Picture newest_;
    bool running_ = true, failed_ = false;
    std::thread thread_;
};

}  // namespace rp
