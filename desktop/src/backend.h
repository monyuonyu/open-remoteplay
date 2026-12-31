#pragma once
#include <memory>
#include <string>
#include <vector>

#include "rp/discovery.h"
#include "rp/session.h"

namespace rp {

// A game being played.
class Stream {
public:
    virtual ~Stream() = default;
    virtual void start() = 0;
    virtual void stop() = 0;  // waits for its thread
    virtual void setPad(const PadState& pad) = 0;
    virtual void limit(unsigned kbps) = 0;
    virtual void restAtTheEnd() = 0;  // stop() puts the console into rest mode first
    virtual Statistics statistics() const = 0;
};

// Everything the screens want from the world outside. A test puts its own in
// the place of this, so that every screen can be seen without a console.
class Backend {
public:
    virtual ~Backend() = default;
    virtual std::vector<Console> search(const std::string& address, unsigned ms);  // everywhere at home without an address
    virtual void wake(const std::string& address, const std::string& key);
    virtual RegisterResult registerWith(const std::string& address, const AccountId& account, const std::string& pin);
    virtual AccountId accountFrom(const std::string& address);
    virtual bool openPage(const char* url);
    virtual bool atHome(const std::string& address);  // or over a VPN, say
    virtual std::unique_ptr<Stream> play(const std::string& address, const Credentials& credentials, const StreamSettings& settings,
                                         SessionListener& listener);
};

}  // namespace rp
