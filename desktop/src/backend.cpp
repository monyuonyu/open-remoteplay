#include "backend.h"

#include <SDL3/SDL.h>

#include <algorithm>

#include "account.h"

namespace rp {
namespace {

class RealStream : public Stream {
public:
    RealStream(const std::string& address, const Credentials& c, const StreamSettings& s, SessionListener& l) : session_(address, c, s, l) {}
    void start() override { session_.start(); }
    void stop() override { session_.stop(); }
    void setPad(const PadState& pad) override { session_.setPad(pad); }
    void limit(unsigned kbps) override { session_.limit(kbps); }
    void restAtTheEnd() override { session_.restAtTheEnd(); }
    Statistics statistics() const override { return session_.statistics(); }

private:
    Session session_;
};

}  // namespace

std::vector<Console> Backend::search(const std::string& address, unsigned ms) {
    SearchOptions o;
    if (!address.empty()) o.targets = {address};
    o.timeout = std::chrono::milliseconds(ms);
    auto found = rp::search(o);
    found.erase(std::remove_if(found.begin(), found.end(), [](const Console& c) { return c.model != Model::PS5; }), found.end());
    return found;
}

void Backend::wake(const std::string& address, const std::string& key) { rp::wake(Model::PS5, address, key); }

RegisterResult Backend::registerWith(const std::string& address, const AccountId& account, const std::string& pin) {
    return rp::registerWith(address, account, pin);
}

AccountId Backend::accountFrom(const std::string& address) { return rp::accountFrom(address); }

bool Backend::openPage(const char* url) { return SDL_OpenURL(url); }

bool Backend::atHome(const std::string& address) {
    std::vector<std::string> nearby;
    try {
        nearby = localTargets();
    } catch (const std::exception& e) {
        SDL_Log("%s", e.what());
    }
    return nearby.empty() || std::find(nearby.begin(), nearby.end(), address) != nearby.end();
}

std::unique_ptr<Stream> Backend::play(const std::string& address, const Credentials& credentials, const StreamSettings& settings,
                                      SessionListener& listener) {
    return std::make_unique<RealStream>(address, credentials, settings, listener);
}

}  // namespace rp
