#pragma once
#include <optional>
#include <string>

#include "rp/registration.h"

namespace rp {

struct Config {
    std::string address;
    Credentials console;
};

// What tools/register.py stored.
std::optional<Config> loadConfig(std::string& error);

}  // namespace rp
