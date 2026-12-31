#include "module.h"

#include <Kepler/turbomodule/KeplerTurboModuleRegistration.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

#include "../../core/src/text.h"
#include "log.h"
#include "player.h"
#include "rp/discovery.h"
#include "rp/language.h"
#include "store.h"

namespace rp {
namespace {

// Does the work on a thread of its own, so the screen stays responsive.
template <typename F>
tm::Promise inBackground(F work) {
    return tm::Promise([work](std::shared_ptr<tm::Promise> promise) {
        std::thread([work, promise] {
            try {
                work(*promise);
            } catch (const std::exception& e) {
                log(std::string("failed: ") + e.what());
                promise->reject(tm::Error(e.what()));
            }
        }).detach();
    });
}

int16_t stick(double v) { return static_cast<int16_t>(std::lround(std::clamp(v, -1.0, 1.0) * 32767)); }
uint8_t trigger(double v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255)); }

// Saves a change. If that fails, it still holds on the screen until the app closes.
bool keep(const std::function<void(Settings&)>& change) {
    try {
        changeSettings(change);
        return true;
    } catch (const std::exception& e) {
        log(e.what());
        return false;
    }
}

}  // namespace

struct RemotePlay::Shared {
    std::mutex listenerMutex;
    std::optional<tm::Callback> listener;
    std::mutex playerMutex;
    std::unique_ptr<Player> player;
    std::chrono::steady_clock::time_point lastPad{};  // the JavaScript thread only
    std::array<unsigned, 5> gaps{};
    unsigned gapCount = 0;

    void emit(const std::string& type, const std::string& text, const Player::Values& values) {
        const std::lock_guard<std::mutex> lock(listenerMutex);
        if (!listener) return;
        tm::JSObject object;
        for (const auto& [name, value] : values) object[name] = value;
        try {
            listener->invoke(type, text, object);
        } catch (const std::exception& e) {
            log(std::string("listener: ") + e.what());
        }
    }
    void rest() {
        const std::lock_guard<std::mutex> lock(playerMutex);
        if (player) player->rest();
    }
    void stop() {
        std::unique_ptr<Player> old;
        {
            const std::lock_guard<std::mutex> lock(playerMutex);
            old = std::move(player);
        }
    }
};

RemotePlay::RemotePlay() : tm::KeplerTurboModule("RemotePlay"), shared_(std::make_shared<Shared>()) {}
RemotePlay::~RemotePlay() { shared_->stop(); }

void RemotePlay::aggregateMethods(tm::MethodAggregator<tm::KeplerTurboModule>& m) const noexcept {
    m.addMethod("load", &RemotePlay::load);
    m.addMethod("saveQuality", &RemotePlay::saveQuality);
    m.addMethod("note", &RemotePlay::note);
    m.addMethod("setListener", &RemotePlay::setListener);
    m.addMethod("setLanguage", &RemotePlay::setLanguage);
    m.addMethod("saveAccount", &RemotePlay::saveAccount);
    m.addMethod("saveMeter", &RemotePlay::saveMeter);
    m.addMethod("searchConsoles", &RemotePlay::searchConsoles);
    m.addMethod("registerConsole", &RemotePlay::registerConsole);
    m.addMethod("play", &RemotePlay::play);
    m.addMethod("restAtTheEnd", &RemotePlay::restAtTheEnd);
    m.addMethod("stop", &RemotePlay::stop);
    m.addMethod("setPad", &RemotePlay::setPad);
}

tm::JSObject RemotePlay::load() {
    tm::JSObject out;
    const auto s = loadSettings();
    out["account"] = s.account.has_value();
    out["console"] = s.console ? s.console->name : std::string();
    out["id"] = s.consoleId();
    out["registered"] = s.console.has_value();
    out["autoplay"] = s.autoplay;
    out["quality"] = s.quality;
    out["meter"] = s.meter;
    return out;
}

void RemotePlay::setLanguage(std::string name) {
    Language l;
    if (languageOf(name, l)) rp::setLanguage(l);
}

bool RemotePlay::saveAccount(std::string number) {
    uint64_t value = 0;
    if (!text::parseWhole(std::string_view(number), value) || value == 0) return false;
    AccountId id{};
    for (auto& byte : id) {  // the console takes it with the lowest byte first
        byte = static_cast<uint8_t>(value);
        value >>= 8;
    }
    return keep([&](Settings& s) { s.account = id; });
}

void RemotePlay::saveMeter(bool on) {
    log(std::string("always show data use: ") + (on ? "yes" : "no"));
    keep([&](Settings& s) { s.meter = on; });
}

void RemotePlay::saveQuality(std::string name) {
    keep([&](Settings& s) { s.quality = name; });
}

void RemotePlay::note(std::string text) { log("app: " + text); }

void RemotePlay::setListener(tm::Callback listener) {
    const std::lock_guard<std::mutex> lock(shared_->listenerMutex);
    shared_->listener = std::move(listener);
}

tm::Promise RemotePlay::searchConsoles() {
    return inBackground([](tm::Promise& promise) {
        tm::JSArray out;
        for (const auto& c : search()) {
            if (c.model != Model::PS5) continue;
            tm::JSObject o;
            o["id"] = c.id;
            o["name"] = c.name;
            o["address"] = c.address;
            o["awake"] = c.state == PowerState::Ready;
            out.push_back(o);
        }
        promise.resolve(out);
    });
}

tm::Promise RemotePlay::registerConsole(std::string address, std::string pin) {
    return inBackground([address, pin](tm::Promise& promise) {
        const auto s = loadSettings();
        if (!s.account)
            throw std::runtime_error(say("Enter your PSN account number first", "先に PSN のアカウント番号を入れてください"));
        const auto r = registerWith(address, *s.account, pin);
        if (r.error != RegisterError::None) throw std::runtime_error(describe(r.error));
        changeSettings([&](Settings& now) {
            now.console = r.credentials;
            now.address = address;
        });
        promise.resolve(true);
    });
}

void RemotePlay::play(std::string window, bool hevc, double height, double fps, double bitrateKbps) {
    shared_->stop();
    const auto s = loadSettings();
    if (!s.console) {
        shared_->emit("ended", say("No PS5 is set up", "PS5 が登録されていません"), {{"retry", 0}});
        return;
    }
    StreamSettings stream;
    stream.codec = hevc ? Codec::Hevc : Codec::H264;
    stream.height = static_cast<unsigned>(height);
    stream.width = stream.height * 16 / 9;
    stream.fps = static_cast<unsigned>(fps);
    stream.limit(static_cast<unsigned>(bitrateKbps));
    // The best there is: begin with what this line took the last time. The very first time begin low.
    // Begun with the most, a stick's Wi-Fi lost so much that the first ten seconds were hardly a picture.
    if (stream.bitrateKbps == StreamSettings::kMostKbps) stream.limit(s.reachKbps ? s.reachKbps : 30000);
    if (stream.bitrateKbps <= StreamSettings::kLeastKbps) {
        stream.thrifty = true;
        stream.enoughKbps = s.enoughKbps;
        stream.bitrateKbps = s.enoughKbps ? std::clamp(s.enoughKbps * 23 / 20, 1200u, 3500u) : 2500;
    }
    stream.dropOneIn = s.dropOneIn;
    log("play on surface " + window + " at " + std::to_string(stream.bitrateKbps) + " kbps");
    // Weakly held: the player belongs to what it reports to.
    const std::weak_ptr<Shared> weak = shared_;
    auto player = std::make_unique<Player>(
        s, stream, std::stoll(window),
        [weak](const std::string& type, const std::string& text, const Player::Values& values) {
            if (const auto shared = weak.lock()) shared->emit(type, text, values);
        });
    const std::lock_guard<std::mutex> lock(shared_->playerMutex);
    shared_->player = std::move(player);
}

void RemotePlay::restAtTheEnd() { shared_->rest(); }

tm::Promise RemotePlay::stop() {
    return inBackground([shared = shared_](tm::Promise& promise) {
        shared->stop();
        promise.resolve(true);
    });
}

void RemotePlay::setPad(double buttons, double l2, double r2, double leftX, double leftY,
                        double rightX, double rightY) {
    PadState p;
    p.buttons = static_cast<uint32_t>(buttons);
    p.l2 = trigger(l2);
    p.r2 = trigger(r2);
    p.leftX = stick(leftX);
    p.leftY = stick(leftY);
    p.rightX = stick(rightX);
    p.rightY = stick(rightY);
    // Vega passes on no touches. So while the touchpad is held down, the right
    // stick is the finger on it.
    if (p.buttons & Touchpad) {
        const auto along = [](double v, int size) {
            return static_cast<uint16_t>(std::lround((std::clamp(v, -1.0, 1.0) * 0.8 + 1) / 2 * (size - 1)));
        };
        p.fingers[0] = {true, along(rightX, 1920), along(rightY, 1079)};
        p.rightX = p.rightY = 0;
    }
    // How evenly input comes: bunched up once a frame would mean it waits for one.
    const auto now = std::chrono::steady_clock::now();
    const double gap = std::chrono::duration<double, std::milli>(now - shared_->lastPad).count();
    shared_->lastPad = now;
    if (gap < 100) {
        ++shared_->gaps[gap < 2 ? 0 : gap < 6 ? 1 : gap < 12 ? 2 : gap < 20 ? 3 : 4];
        if (++shared_->gapCount == 500) {
            const auto& g = shared_->gaps;
            log("input gaps: under 2 ms " + std::to_string(g[0]) + ", 6 " + std::to_string(g[1]) + ", 12 " +
                std::to_string(g[2]) + ", 20 " + std::to_string(g[3]) + ", more " + std::to_string(g[4]));
            shared_->gaps = {};
            shared_->gapCount = 0;
        }
    }
    const std::lock_guard<std::mutex> lock(shared_->playerMutex);
    if (shared_->player) shared_->player->setPad(p);
}

}  // namespace rp

extern "C" __attribute__((visibility("default"))) void autoLinkKeplerTurboModulesV1() noexcept {
    using namespace rp;
    KEPLER_REGISTER_TURBO_MODULE(RemotePlay);
}
