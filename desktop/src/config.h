#pragma once
#include <optional>
#include <string>

#include "rp/registration.h"

namespace rp {

// Kept in ~/.config/open-remoteplay, where the scripts in tools/ keep theirs.
struct Config {
    std::string address;
    Credentials console;
};

std::optional<Config> loadConfig();
void saveConfig(const Config& config);
std::optional<AccountId> loadAccount();
void saveAccount(const AccountId& account);

}  // namespace rp
