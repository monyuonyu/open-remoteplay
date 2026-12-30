#pragma once
#include <chrono>
#include <cstdint>
#include <memory>

#include "rp/session.h"

namespace rp {

struct VideoTimes {
    unsigned shown = 0, skipped = 0, dropped = 0;
    double decodeMs = 0, decodeMsMax = 0;  // from handing it in to getting the picture
    double totalMs = 0, totalMsMax = 0;    // from the first packet to the display
};

// Decodes with the TV's hardware and puts the pictures straight on the screen.
class VideoOutput {
public:
    VideoOutput(int64_t window, Codec codec, unsigned width, unsigned height, unsigned fps);
    ~VideoOutput();
    void setHeaders(const Bytes& headers) { headers_ = headers; }
    // False when the decoder can't take it: then it needs a new keyframe.
    bool submit(const VideoFrame& frame);
    VideoTimes takeTimes();

    struct Pipeline;

private:
    std::shared_ptr<Pipeline> pipeline_;
    Bytes headers_;
};

}  // namespace rp
