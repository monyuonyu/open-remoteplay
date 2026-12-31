#include "player.h"

#include <dirent.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <fstream>

#include "log.h"
#include "rp/discovery.h"
#include "rp/language.h"

namespace rp {

using std::chrono::milliseconds;
using std::chrono::seconds;

namespace {

// The processor time each of the app's threads has used, in milliseconds.
std::map<std::string, uint64_t> threadTimes() {
    std::map<std::string, uint64_t> out;
    DIR* const folder = ::opendir("/proc/self/task");
    if (!folder) return out;
    while (const auto* const entry = ::readdir(folder)) {
        std::ifstream in("/proc/self/task/" + std::string(entry->d_name) + "/stat");
        std::string line;
        if (entry->d_name[0] == '.' || !std::getline(in, line)) continue;
        const auto open = line.find('('), close = line.rfind(')');
        unsigned long user = 0, system = 0;
        if (close == std::string::npos ||
            std::sscanf(line.c_str() + close + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu",
                        &user, &system) != 2)
            continue;
        out[line.substr(open + 1, close - open - 1)] +=
            (user + system) * 1000 / static_cast<unsigned long>(::sysconf(_SC_CLK_TCK));
    }
    ::closedir(folder);
    return out;
}

}  // namespace

Player::Player(Settings settings, StreamSettings stream, int64_t window, Emit emit)
    : settings_(std::move(settings)), stream_(stream), window_(window), emit_(std::move(emit)),
      thread_([this] { run(); }) {}

Player::~Player() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    condition_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void Player::keepWhatWasLearned() {
    if (!learned_) return;
    learned_ = false;
    try {
        changeSettings([&](Settings& s) {
            s.enoughKbps = settings_.enoughKbps;
            s.reachKbps = settings_.reachKbps;
        });
    } catch (const std::exception& e) {
        log(e.what());
    }
}

bool Player::pause(milliseconds time) {
    std::unique_lock<std::mutex> lock(mutex_);
    return !condition_.wait_for(lock, time, [this] { return stopping_; });
}

std::optional<std::string> Player::findConsole() {
    // Its network address can change, and so can its name.
    const auto id = settings_.consoleId();
    const auto look = [&](const SearchOptions& options) -> std::optional<Console> {
        for (const auto& c : search(options))
            if (c.id == id) return c;
        return std::nullopt;
    };
    SearchOptions known;
    known.targets = {settings_.address};
    known.timeout = milliseconds(2000);
    const auto giveUp = std::chrono::steady_clock::now() + seconds(60);
    bool woken = false;
    while (pause(milliseconds(0)) && std::chrono::steady_clock::now() < giveUp) {
        auto c = settings_.address.empty() ? std::nullopt : look(known);
        if (!c) c = look({});
        if (c && c->state == PowerState::Ready) {
            if (c->address != settings_.address) {
                settings_.address = c->address;
                changeSettings([&](Settings& s) { s.address = c->address; });
            }
            // Just woken, it answers before it's ready to stream.
            if (woken && !pause(seconds(2))) return std::nullopt;
            return c->address;
        }
        if (c && c->state == PowerState::Standby) {
            emit_("stage", "wake", {});
            wake(Model::PS5, c->address, settings_.console->registKey);
            woken = true;
        } else if (!woken) {
            emit_("ended", say("The PS5 can't be found. Check that it's on, and the network",
                                   "PS5 が見つかりません。電源とネットワークを確かめてください"), {{"retry", 0}});
            return std::nullopt;
        }
        if (!pause(seconds(1))) break;
    }
    return std::nullopt;
}

void Player::run() {
    nameThread("rp-player");
    try {
        emit_("stage", "find", {});
        const auto address = findConsole();
        if (!address) return;
        emit_("stage", "connect", {});
        // The decoder takes a quarter of a second to get going.
        openVideo(stream_.width, stream_.height);
        session_ = std::make_unique<Session>(*address, *settings_.console, stream_,
                                             static_cast<SessionListener&>(*this));
        session_->start();
        std::unique_lock<std::mutex> lock(mutex_);
        while (!stopping_ && !ended_) {
            condition_.wait_for(lock, seconds(1), [this] { return stopping_ || ended_; });
            lock.unlock();
            reportTimes();
            keepWhatWasLearned();  // now, since the app can be closed at any time
            lock.lock();
        }
    } catch (const std::exception& e) {
        log(std::string("player: ") + e.what());
        emit_("ended", e.what(), {{"retry", 0}});
    }
    // The session first: it's what uses the outputs.
    if (session_) session_->stop();
    video_.reset();
    audio_.reset();
}

void Player::setPad(const PadState& pad) {
    // Set once, before the first event that lets a controller through.
    if (session_) session_->setPad(pad);
}

void Player::rest() {
    // Set once, before the first event that lets a controller through.
    if (session_) session_->restAtTheEnd();
}

void Player::reportTimes() {
    if (!session_) return;
    const auto s = session_->statistics();
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!video_) return;
    const auto v = video_->takeTimes();
    const auto a = audio_ ? audio_->takeTimes() : AudioTimes{};
    const auto frames = s.frames - last_.frames;
    const double mbps = double(s.videoBytes - last_.videoBytes) * 8 / 1e6;
    const double gather = frames ? double(s.assemblyMicros - last_.assemblyMicros) / double(frames) / 1000 : 0;
    char line[400];
    std::snprintf(line, sizeof line,
                  "fps %u/%llu  %.1f Mbps  gather %.1f  decode %.1f (max %.1f)  to screen %.1f (max %.1f) ms"
                  "  skipped %u dropped %u  lost %llu restored %llu packets %llu | audio %u wait %d ms"
                  " out %d ms concealed %u dropped %u underruns %u",
                  v.shown, (unsigned long long)frames, mbps, gather, v.decodeMs, v.decodeMsMax, v.totalMs,
                  v.totalMsMax, v.skipped, v.dropped, (unsigned long long)(s.lost - last_.lost),
                  (unsigned long long)(s.restored - last_.restored),
                  (unsigned long long)(s.packetsLost - std::min(s.packetsLost, last_.packetsLost)), a.played,
                  a.queuedMs, a.outputMs, a.concealed, a.dropped, a.underruns);
    log(line + (" | target " + std::to_string(s.targetKbps / 1000) + " next " + std::to_string(s.nextKbps / 1000)));
    if (++reports_ % 10 == 0) {
        const auto now = threadTimes();
        std::vector<std::pair<uint64_t, std::string>> used;
        uint64_t total = 0;
        for (const auto& [name, time] : now) {
            const auto spent = time - std::min(time, threads_[name]);
            total += spent;
            used.push_back({spent, name});
        }
        std::sort(used.rbegin(), used.rend());
        std::string text = "processor " + std::to_string(total / 100) + "% of one core:";
        for (size_t i = 0; i < std::min<size_t>(used.size(), 9); ++i)
            text += " " + used[i].second + " " + std::to_string(used[i].first / 100) + "%";
        if (reports_ > 10) log(text);
        threads_ = now;
    }
    emit_("times", "", {{"fps", v.shown}, {"mbps", mbps}, {"decode", v.decodeMs}, {"total", v.totalMs},
                        {"lost", double(s.lost - last_.lost)}, {"target", double(s.targetKbps)},
                        {"kilobytes", double(s.bytes) / 1000}, {"stuck", s.stuck ? 1. : 0.}});
    if (s.enoughKbps && s.enoughKbps != settings_.enoughKbps) {
        settings_.enoughKbps = s.enoughKbps;
        learned_ = true;
    }
    if (s.nextKbps && s.nextKbps != settings_.reachKbps) {
        settings_.reachKbps = s.nextKbps;
        learned_ = true;
    }
    last_ = s;
    // However it comes about, a decoder that has fallen this far behind
    // doesn't catch up on its own.
    slow_ = frames >= 40 && v.shown * 2 < frames ? slow_ + 1 : 0;
    // After a hiccup it can also keep up and yet hold on to a few pictures
    // for good: 54 ms instead of 5. A fresh one costs a moment, so not often.
    if (v.decodeMs > 0) bestDecode_ = std::min(bestDecode_, v.decodeMs);
    late_ = frames >= 40 && v.decodeMs > bestDecode_ + 25 ? late_ + 1 : 0;
    if (sinceRestart_ < 30) ++sinceRestart_;
    if (slow_ >= 2 || (late_ >= 3 && sinceRestart_ >= 30)) {
        slow_ = late_ = sinceRestart_ = 0;
        restartVideo_ = true;
    }
}

void Player::onConnected() { emit_("stage", "picture", {}); }

void Player::openVideo(unsigned width, unsigned height) {
    std::unique_ptr<VideoOutput> old;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        old = std::move(video_);
    }
    old.reset();  // one at a time on the surface
    auto video = std::make_unique<VideoOutput>(window_, stream_.codec, width, height, stream_.fps);
    const std::lock_guard<std::mutex> lock(mutex_);
    video_ = std::move(video);
    width_ = width;
    height_ = height;
    refused_ = 0;
}

void Player::onVideoFormat(unsigned width, unsigned height, const Bytes& headers) {
    log("video " + std::to_string(width) + "x" + std::to_string(height));
    headers_ = headers;
    if (width != width_ || height != height_) openVideo(width, height);
    video_->setHeaders(headers);
    emit_("playing", "", {});
}

bool Player::onVideoFrame(const VideoFrame& frame) {
    if (!restartVideo_ && video_->submit(frame)) {
        refused_ = 0;
        return true;
    }
    if (++refused_ == 30 || restartVideo_.exchange(false)) {
        log("the decoder is stuck; starting it again");
        openVideo(width_, height_);
        video_->setHeaders(headers_);
        session_->requestKeyframe();
    }
    return false;
}

void Player::onAudioFormat(const AudioFormat& format) {
    try {
        auto audio = std::make_unique<AudioOutput>(format);
        const std::lock_guard<std::mutex> lock(mutex_);
        audio_.swap(audio);
    } catch (const std::exception& e) {
        log(std::string("no sound: ") + e.what());  // still playable
    }
}

void Player::onAudioPacket(const uint8_t* data, size_t size) {
    if (audio_) audio_->submit(data, size);
}

void Player::onLog(const std::string& text) { log(text); }

void Player::onEnded(Ending ending, const std::string& detail) {
    log(std::string("ended: ") + describe(ending) + " " + detail);
    if (ending != Ending::Stopped)
        emit_("ended", describe(ending), {{"retry", ending == Ending::Lost || ending == Ending::InUse ? 1 : 0}});
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        ended_ = true;
    }
    condition_.notify_all();
}

}  // namespace rp
