#pragma once
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rp {

enum class Model { PS5, PS4 };
enum class PowerState { Unknown, Ready, Standby };

struct Console {
    Model model = Model::PS5;
    PowerState state = PowerState::Unknown;
    std::string address;
    std::string id;
    std::string name;
    std::string systemVersion;
    std::string runningApp;
    uint16_t requestPort = 0;
};

uint16_t discoveryPort(Model model);
std::string buildSearch(Model model);

// registKey is the hexadecimal key obtained when registering with the console.
// Returns nullopt unless it is 1 to 8 hexadecimal digits.
std::optional<std::string> buildWakeup(Model model, std::string_view registKey);

// Packets come from the network: anything malformed gives nullopt.
std::optional<Console> parseReply(std::string_view packet, std::string_view address);

struct SearchOptions {
    // Where to ask. Empty means localTargets(). A single one is asked more often, and its answer ends the search.
    std::vector<std::string> targets;
    std::chrono::milliseconds timeout{3000};
    uint16_t portOverride = 0;  // for tests
};

// Every address in a network given in host byte order: its broadcast address,
// then each host. A firewall on this machine can drop replies to a broadcast,
// since it can't match them to what was sent, so each host is asked too. Networks larger than a /24 give only
// the /24 around the address.
std::vector<std::string> targetsFor(uint32_t address, uint32_t netmask);

// targetsFor() the network that leads to the internet: the home network, and
// not those of containers or virtual machines.
std::vector<std::string> localTargets();

std::vector<Console> search(const SearchOptions& options = {});
bool wake(Model model, const std::string& address, std::string_view registKey,
          uint16_t portOverride = 0);

}  // namespace rp
