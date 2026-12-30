#pragma once
#include <android/native_window.h>
#include <media/NdkMediaCodec.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

#include "rp/session.h"

namespace rp {

// Decodes with the device's hardware, straight onto the screen.
class VideoOutput {
public:
    VideoOutput(ANativeWindow* window, const std::string& decoder, Codec codec, unsigned width, unsigned height, unsigned fps);
    ~VideoOutput();
    void setHeaders(const Bytes& headers) { headers_ = headers; }
    bool submit(const VideoFrame& frame);  // false when the decoder can't take it

private:
    void showPictures();
    void report(int64_t firstPacketMicros);
    AMediaCodec* codec_ = nullptr;
    Bytes headers_;
    std::atomic<bool> running_{true}, broken_{false};
    // How it's doing, said in the log every five seconds.
    unsigned shown_ = 0, skipped_ = 0;
    std::atomic<unsigned> refused_{0};
    double total_ = 0, worst_ = 0;
    std::chrono::steady_clock::time_point since_ = std::chrono::steady_clock::now();
    std::thread thread_;
};

}  // namespace rp
