#pragma once
#include <functional>
#include <optional>

#include "rp/session.h"

namespace rp {

// Makes HEVC pictures decodable after others were lost.
//
// Told of a loss, the console builds on an older picture that did arrive. But
// each picture also lists the ones to keep, and the lost ones stay on that
// list. The Fire TV's decoder waits half a second for every picture it's
// promised and never gets, so they have to be struck off.
//
// Anything but the plain headers a PS5 makes is left alone, as is H.264: then
// a keyframe has to do.
class PictureRepair {
public:
    using Decoded = std::function<bool(unsigned picturesBack)>;

    void setHeaders(const Bytes& headers, Codec codec);
    // True when the picture can be decoded, changed if need be.
    bool repair(Bytes& frame, const Decoded& decoded) const;

private:
    std::optional<unsigned> orderBits_;
};

}  // namespace rp
