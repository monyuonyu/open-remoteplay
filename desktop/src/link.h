#pragma once
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio.h"
#include "backend.h"
#include "config.h"
#include "video.h"

namespace rp {

// One go at playing, on a thread of its own: finds the console, wakes it, and
// streams from it until it ends or this object does.
class Link : SessionListener {
public:
    enum class What { Looking, Waking, Connecting, Connected, Playing, Rumble, Found, Failed };
    struct News {
        What what;
        std::string detail;  // why it failed
        int value = 0;       // how strong it shakes: low << 8 | high
        Console console;     // when it was found, maybe at another address than before
    };
    struct Plan {
        Config console;
        StreamSettings settings;
        bool elsewhere = true;  // whether to look around when it isn't at its address
    };

    // `tell` is called from any thread when there's news or a picture. `before`
    // comes to its end first: the console takes only one at a time.
    Link(Backend& backend, Plan plan, std::function<void()> tell, std::unique_ptr<Link> before);
    ~Link() override;
    void stop();  // doesn't wait

    std::vector<News> news();
    Picture picture() { return video_ ? video_->take() : Picture(); }
    void setPad(const PadState& pad);
    void limit(unsigned kbps);
    void restAtTheEnd();  // the session that's on
    Statistics statistics() const;
    uint64_t bytes() const;  // in all of its sessions
    double decodeMs() const { return video_ ? video_->decodeMs() : 0; }

private:
    void run();
    bool find();
    bool wait(unsigned ms);  // false when it's time to stop
    void put(News news);

    void onConnected() override;
    void onVideoFormat(unsigned w, unsigned h, const Bytes& headers) override;
    bool onVideoFrame(const VideoFrame& f) override { return video_->submit(f); }
    void onAudioFormat(const AudioFormat& f) override;
    void onAudioPacket(const uint8_t* p, size_t n) override { if (audio_) audio_->submit(p, n); }
    void onRumble(uint8_t low, uint8_t high) override { put({What::Rumble, {}, low << 8 | high, {}}); }
    void onLog(const std::string& s) override { SDL_Log("%s", s.c_str()); }
    void onEnded(Ending e, const std::string& detail) override;

    Backend& backend_;
    Plan plan_;
    const std::function<void()> tell_;
    std::unique_ptr<Link> before_;
    std::unique_ptr<Video> video_;
    std::unique_ptr<Audio> audio_;

    mutable std::mutex mutex_;  // for what follows
    std::condition_variable condition_;
    std::vector<News> news_;
    bool stop_ = false, ended_ = false;
    std::atomic<bool> playing_{false};
    Ending ending_ = Ending::Stopped;

    mutable std::mutex streamMutex_;  // never taken by the stream's own thread
    std::unique_ptr<Stream> stream_;
    PadState pad_;
    uint64_t earlier_ = 0;
    std::thread thread_;
};

}  // namespace rp
