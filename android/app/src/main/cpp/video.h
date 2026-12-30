#pragma once
#include <android/native_window.h>
#include <media/NdkMediaCodec.h>

#include <atomic>
#include <thread>

#include "rp/session.h"

namespace rp {

// Decodes with the device's hardware, straight onto the screen.
class VideoOutput {
public:
    VideoOutput(ANativeWindow* window, Codec codec, unsigned width, unsigned height, unsigned fps);
    ~VideoOutput();
    void setHeaders(const Bytes& headers) { headers_ = headers; }
    bool submit(const VideoFrame& frame);  // false when the decoder can't take it

private:
    void showPictures();
    AMediaCodec* codec_ = nullptr;
    Bytes headers_;
    std::atomic<bool> running_{true};
    std::thread thread_;
};

}  // namespace rp
