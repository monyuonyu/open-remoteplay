#pragma once
#include <optional>
#include <string>

#include "rp/registration.h"

namespace rp {

// What the app remembers, in its own private folder.
struct Settings {
    std::optional<AccountId> account;
    std::optional<Credentials> console;
    std::string address;
    std::string quality;  // the name of one of the choices in the app
    // For development: connect as soon as the app opens, and lose packets.
    bool autoplay = false;
    unsigned dropOneIn = 0;
};

Settings loadSettings();  // a setup file packed into the app replaces it
void saveSettings(const Settings& settings);

}  // namespace rp
