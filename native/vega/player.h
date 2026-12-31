#pragma once
#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "audio_output.h"
#include "rp/session.h"
#include "store.h"
#include "video_output.h"

namespace rp {

// One game on the screen: finds the console, wakes it, connects and plays.
class Player : private SessionListener {
public:
    using Values = std::map<std::string, double>;
    using Emit = std::function<void(const std::string& type, const std::string& text, const Values&)>;

    Player(Settings settings, StreamSettings stream, int64_t window, Emit emit);
    ~Player() override;
    void setPad(const PadState& pad);
    void rest();  // the console goes into rest mode when this ends

private:
    void run();
    std::optional<std::string> findConsole();
    bool pause(std::chrono::milliseconds time);  // false once it's time to stop
    void reportTimes();
    void keepWhatWasLearned();
    void openVideo(unsigned width, unsigned height);

    void onConnected() override;
    void onVideoFormat(unsigned width, unsigned height, const Bytes& headers) override;
    bool onVideoFrame(const VideoFrame& frame) override;
    void onAudioFormat(const AudioFormat& format) override;
    void onAudioPacket(const uint8_t* data, size_t size) override;
    void onLog(const std::string& text) override;
    void onEnded(Ending ending, const std::string& detail) override;

    Settings settings_;
    const StreamSettings stream_;
    const int64_t window_;
    const Emit emit_;

    std::mutex mutex_;
    std::condition_variable condition_;
    bool stopping_ = false, ended_ = false;
    std::unique_ptr<Session> session_;
    std::unique_ptr<VideoOutput> video_;
    std::unique_ptr<AudioOutput> audio_;
    unsigned width_ = 0, height_ = 0, refused_ = 0;
    Bytes headers_;
    Statistics last_;
    bool learned_ = false;
    unsigned reports_ = 0, slow_ = 0, late_ = 0, sinceRestart_ = 30;
    double bestDecode_ = 1000;
    std::atomic<bool> restartVideo_{false};
    std::map<std::string, uint64_t> threads_;
    std::thread thread_;
};

}  // namespace rp
