#pragma once
#include <functional>
#include <optional>
#include <string>

#include "rp/registration.h"

namespace rp {

// What the app remembers, in its own private folder.
struct Settings {
    std::optional<AccountId> account;
    std::optional<Credentials> console;
    std::string address;
    std::string quality;      // the name of one of the choices in the app
    bool meter = false;       // always show how much data it takes
    unsigned enoughKbps = 0;  // the least data that did, as found while playing
    unsigned reachKbps = 0;   // what High begins with; 0 while that's not known
    // For development: connect as soon as the app opens, and lose packets.
    bool autoplay = false;
    unsigned dropOneIn = 0;

    // The hardware address, as consoles give it when asked. Empty when none is set up.
    std::string consoleId() const;
};

Settings loadSettings();  // a setup file packed into the app replaces it
// Changes what's saved and nothing else, whoever else does so meanwhile. Throws if it can't be saved.
void changeSettings(const std::function<void(Settings&)>& change);

}  // namespace rp
