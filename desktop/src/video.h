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
    // False when it isn't taken: decoding is behind, or an earlier one couldn't be decoded. After that nothing
    // but a keyframe is of use, since all the others are built on pictures that aren't there.
    bool submit(const VideoFrame& frame);
    Picture take();
    double decodeMs() const { return decodeMs_; }

private:
    bool open(bool hardware);
    void loop();
    void decode(const Bytes& data);
    void giveUp(int error);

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
    bool running_ = true, needsKeyframe_ = false;
    unsigned refused_ = 0;
    unsigned without_ = 0;  // how many went in since a picture came out; only for the thread
    std::thread thread_;
};

}  // namespace rp
