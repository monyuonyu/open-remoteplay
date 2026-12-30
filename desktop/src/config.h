#pragma once
#include <optional>
#include <string>

#include "rp/registration.h"

namespace rp {

// Kept in ~/.config/open-remoteplay, where the scripts in tools/ keep theirs.
struct Config {
    std::string address;
    std::string id;  // tells it from other consoles; empty when it isn't known
    Credentials console;
};

// What was chosen on the screens, and what "Least" found out.
struct Settings {
    unsigned kbps = 15000;
    unsigned reachKbps = 0;  // what High begins with; 0 while that's not known
    unsigned enoughKbps = 0;
    bool meter = false, full = true;
};

// Saving throws when it can't.
std::optional<Config> loadConfig();
void saveConfig(const Config& config);
std::optional<AccountId> loadAccount();
void saveAccount(const AccountId& account);
Settings loadSettings();
void saveSettings(const Settings& settings);

}  // namespace rp
