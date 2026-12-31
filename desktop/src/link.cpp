#include "link.h"

#include <algorithm>
#include <utility>

#include "rp/language.h"

namespace rp {

Link::Link(Backend& backend, Plan plan, std::function<void()> tell, std::unique_ptr<Link> before)
    : backend_(backend), plan_(std::move(plan)), tell_(std::move(tell)), before_(std::move(before)) {
    if (before_) before_->stop();
    video_ = std::make_unique<Video>(plan_.settings.codec, [this] {
        if (!playing_.exchange(true)) put({What::Playing, {}, 0, {}});
        else tell_();
    });
    thread_ = std::thread([this] {
        before_.reset();
        try {
            run();
        } catch (const std::exception& e) {
            put({What::Failed, e.what(), 0, {}});
        }
    });
}

Link::~Link() {
    stop();
    thread_.join();
}

void Link::stop() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    condition_.notify_all();
}

void Link::put(News news) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        news_.push_back(std::move(news));
    }
    tell_();
}

std::vector<Link::News> Link::news() {
    const std::lock_guard<std::mutex> lock(mutex_);
    return std::exchange(news_, {});
}

bool Link::wait(unsigned ms) {
    std::unique_lock<std::mutex> lock(mutex_);
    return !condition_.wait_for(lock, std::chrono::milliseconds(ms), [this] { return stop_; });
}

// Waits for the console, waking it if it's resting.
bool Link::find() {
    put({What::Looking, {}, 0, {}});
    auto& c = plan_.console;
    const auto same = [&](const std::vector<Console>& found) {
        return std::find_if(found.begin(), found.end(), [&](const Console& f) { return c.id.empty() ? f.address == c.address : f.id == c.id; });
    };
    bool woken = false;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    for (;;) {
        auto found = backend_.search(c.address, 2000);
        auto it = same(found);
        if (it == found.end() && plan_.elsewhere && !c.id.empty() && wait(0)) {
            found = backend_.search({}, 2000);
            it = same(found);
        }
        if (!wait(0)) return false;
        const bool here = it != found.end();
        if (here && (it->address != c.address || it->id != c.id || it->name != c.console.name)) {
            c.address = it->address;
            c.id = it->id;
            c.console.name = it->name;
            put({What::Found, {}, 0, *it});
        }
        if (here && it->state == PowerState::Ready) break;
        if ((!here && !woken) || std::chrono::steady_clock::now() > end) {
            put({What::Failed, say("Can't find the PS5.\nCheck that it has power and is on the same network.",
                                   "PS5 が見つかりません。\n電源とネットワークを確かめてください。"), 0, {}});
            return false;
        }
        if (here) {
            put({What::Waking, {}, 0, {}});
            backend_.wake(c.address, c.console.registKey);
            woken = true;
        }
        if (!wait(1000)) return false;
    }
    return !woken || wait(2000);  // it answers a little before it's ready
}

void Link::run() {
    for (int tries = 0; find();) {
        put({What::Connecting, {}, 0, {}});
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            ended_ = false;
        }
        playing_ = false;
        {
            const std::lock_guard<std::mutex> lock(streamMutex_);
            stream_ = backend_.play(plan_.console.address, plan_.console.console, plan_.settings, *this);
            stream_->setPad(pad_);
            stream_->start();
        }
        {
            std::unique_lock<std::mutex> lock(mutex_);
            condition_.wait(lock, [this] { return stop_ || ended_; });
        }
        // Ending it takes a moment, which nobody should have to wait for.
        std::unique_ptr<Stream> old;
        {
            const std::lock_guard<std::mutex> lock(streamMutex_);
            earlier_ += stream_->statistics().bytes;
            old = std::move(stream_);
        }
        old->stop();
        old.reset();
        audio_.reset();
        if (!wait(0)) return;
        if (playing_) tries = 0;
        // Right after another session the console may still be busy with that one.
        if ((ending_ != Ending::Lost && ending_ != Ending::InUse) || tries++ >= 12) {
            put({What::Failed, describe(ending_), 0, {}});
            return;
        }
        if (!wait(2500)) return;
    }
}

void Link::setPad(const PadState& pad) {
    const std::lock_guard<std::mutex> lock(streamMutex_);
    pad_ = pad;
    if (stream_) stream_->setPad(pad);
}

void Link::restAtTheEnd() {
    const std::lock_guard<std::mutex> lock(streamMutex_);
    if (stream_) stream_->restAtTheEnd();
}

void Link::limit(unsigned kbps) {
    const std::lock_guard<std::mutex> lock(streamMutex_);
    if (stream_) stream_->limit(kbps);
}

Statistics Link::statistics() const {
    const std::lock_guard<std::mutex> lock(streamMutex_);
    return stream_ ? stream_->statistics() : Statistics();
}

uint64_t Link::bytes() const {
    const std::lock_guard<std::mutex> lock(streamMutex_);
    return earlier_ + (stream_ ? stream_->statistics().bytes : 0);
}

void Link::onConnected() { put({What::Connected, {}, 0, {}}); }

void Link::onVideoFormat(unsigned w, unsigned h, const Bytes& headers) {
    SDL_Log("video %ux%u", w, h);
    video_->setHeaders(headers);
}

void Link::onAudioFormat(const AudioFormat& f) {
    audio_.reset();
    audio_ = std::make_unique<Audio>(f);
}

void Link::onEnded(Ending e, const std::string& detail) {
    SDL_Log("ended: %s %s", describe(e), detail.c_str());
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        ending_ = e;
        ended_ = true;
    }
    condition_.notify_all();
}

}  // namespace rp
