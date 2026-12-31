#pragma once
#include <optional>
#include <cstdint>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "rp/registration.h"

namespace rp {

enum class Codec { H264, Hevc };

struct StreamSettings {
    Codec codec = Codec::H264;
    unsigned width = 1920, height = 1080, fps = 60;
    unsigned bitrateKbps = 15000;
    unsigned packetSize = 1280;  // of IP: goes through a VPN and mobile networks
    // For the least data, small packets: the console adds at least one spare
    // packet to every picture, as large as the others. Those of 300 it refuses.
    // When the limit is too low for a scene it leaves out three pictures in a
    // row. At 60 a second that's half as long as at 30, happens to a smaller
    // share of them, and takes about the same data. A lower resolution didn't
    // help, and a higher one made it worse.
    void limit(unsigned kbps) {
        bitrateKbps = std::min(kbps, kMostKbps);
        if (kbps > kLeastKbps) return;
        bitrateKbps = kLeastKbps;
        packetSize = 400;
        width = 1280;
        height = 720;
        fps = 60;
    }
    static constexpr unsigned kLeastKbps = 2000;
    static constexpr unsigned kMostKbps = 240000;  // told of 300 Mbit/s a PS5 sends no picture at all
    bool thrifty = false;  // look for the least that will do, starting from bitrateKbps
    unsigned enoughKbps = 0;  // for that: what was found the last time
    unsigned dropOneIn = 0;  // for tests: ignore one stream packet in this many
};

enum Button : uint32_t {
    Cross = 1 << 0, Circle = 1 << 1, Square = 1 << 2, Triangle = 1 << 3,
    Left = 1 << 4, Right = 1 << 5, Up = 1 << 6, Down = 1 << 7,
    L1 = 1 << 8, R1 = 1 << 9, L3 = 1 << 10, R3 = 1 << 11,
    Options = 1 << 12, Create = 1 << 13, Touchpad = 1 << 14, Home = 1 << 15,
};

// The touchpad is 1920 wide and 1079 high.
struct Finger {
    bool down = false;
    uint16_t x = 0, y = 0;
    bool operator==(const Finger& o) const { return down == o.down && (!down || (x == o.x && y == o.y)); }
};

struct PadState {
    uint32_t buttons = 0;
    uint8_t l2 = 0, r2 = 0;
    int16_t leftX = 0, leftY = 0, rightX = 0, rightY = 0;  // down and right are positive
    Finger fingers[2];
    bool operator==(const PadState& o) const {
        return buttons == o.buttons && l2 == o.l2 && r2 == o.r2 && sameSticks(o) &&
               fingers[0] == o.fingers[0] && fingers[1] == o.fingers[1];
    }
    bool sameSticks(const PadState& o) const {
        return leftX == o.leftX && leftY == o.leftY && rightX == o.rightX && rightY == o.rightY;
    }
};

struct VideoFrame {
    const uint8_t* data = nullptr;  // Annex B
    size_t size = 0;
    bool keyframe = false;
    std::chrono::steady_clock::time_point firstPacket{};
};

struct AudioFormat {
    unsigned channels = 2, rate = 48000, samplesPerPacket = 480;
};

struct Statistics {
    uint64_t frames = 0, keyframes = 0, restored = 0, lost = 0, skipped = 0;
    uint64_t videoBytes = 0, packets = 0, packetsLost = 0;
    uint64_t bytes = 0;  // everything the stream received, spare data included
    // Of that, what was in the pictures' packets, spare ones, sound and vibration
    uint64_t pictureBytes = 0, spareBytes = 0, soundBytes = 0, hapticBytes = 0;
    uint64_t picturePackets = 0, sparePackets = 0, soundPackets = 0, hapticPackets = 0;
    uint64_t assemblyMicros = 0;  // total, from a frame's first packet to its delivery
    uint64_t assemblyMicrosMax = 0;
    double roundTripMs = 0, queueMs = 0;  // the second is what of it was spent waiting on the way
    unsigned enoughKbps = 0;  // when thrifty: the least that did, to begin with next time
    bool stuck = false;       // when thrifty: it takes a new session to get enough again
    unsigned nextKbps = 0;    // at 30 Mbit/s and more, at home: what this line may take, to begin with next time
    unsigned targetKbps = 0;  // what the console allows itself by now
};

enum class Ending { Stopped, Unreachable, Refused, InUse, NeedsPin, Failed, ConsoleEnded, Lost };
const char* describe(Ending ending);

// Called on the session's own thread, which also receives the network: return
// quickly. They must not call Session::stop().
class SessionListener {
public:
    virtual ~SessionListener() = default;
    virtual void onConnected() {}
    // Codec headers, before the first frame and whenever they change.
    virtual void onVideoFormat(unsigned width, unsigned height, const Bytes& headers) = 0;
    // False when it couldn't be decoded: a new keyframe is asked for.
    virtual bool onVideoFrame(const VideoFrame& frame) = 0;
    virtual void onAudioFormat(const AudioFormat&) {}
    // One Opus packet. Null data stands for a lost one.
    virtual void onAudioPacket(const uint8_t* data, size_t size) { (void)data; (void)size; }
    virtual void onRumble(uint8_t low, uint8_t high) { (void)low; (void)high; }
    virtual void onLog(const std::string&) {}
    virtual void onEnded(Ending ending, const std::string& detail) { (void)ending; (void)detail; }
};

// For a console that isn't at home: opens direct paths to it, with the help
// of PSN. Each is a UDP socket that's connected to the console, and becomes
// the session's to close. Both calls may take their time, and return nothing
// if there's no way through or stop() was called.
class PathOpener {
public:
    virtual ~PathOpener() = default;
    virtual std::optional<std::intptr_t> control() = 0;
    virtual RemoteSecrets secrets() = 0;  // known by now: the console registers us anew every time
    virtual std::optional<std::intptr_t> stream() = 0;  // once the control connection is up
    virtual void stop() = 0;  // from any thread
};

class Session {
public:
    // With `paths` the address is only what the console is told it's called.
    Session(std::string address, Credentials credentials, StreamSettings settings,
            SessionListener& listener, std::shared_ptr<PathOpener> paths = nullptr);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    void start();
    void stop();  // tells the console, and waits for the thread to end
    void setPad(const PadState& pad);
    void requestKeyframe();  // for a decoder that starts afresh: nothing before it is of use
    // Lowers what the pictures may take, without interrupting them. More than the
    // session began with takes a new session.
    void limit(unsigned kbps);
    // stop() will put the console into rest mode first, which can take it three seconds.
    void restAtTheEnd() { rest_ = true; }
    Statistics statistics() const;

private:
    class Loop;
    std::unique_ptr<Loop> loop_;
    std::atomic<bool> rest_{false};
    std::thread thread_;
};

}  // namespace rp
