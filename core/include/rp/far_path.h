#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace rp {

// What a PathOpener needs besides talking to PSN, which every platform does
// with its own HTTPS. Sockets are the system's own handles, not blocking.
struct Place {
    std::string address;  // IPv4
    uint16_t port = 0;
};
struct Peer {
    std::array<uint8_t, 20> name{};
    uint16_t id = 0;
};

std::optional<std::intptr_t> openPathSocket();
void closePathSocket(std::intptr_t socket);
Place placeAtHome(std::intptr_t socket);
std::optional<Place> placeOutside(std::intptr_t socket);  // asks a STUN server

// Knocks at all the places until one answers, for some 12 seconds.
std::optional<Place> findPath(std::intptr_t socket, const Peer& ours, const Peer& theirs,
                              const std::vector<Place>& places, const std::atomic<bool>& stop);
// Goes on answering the console's knocks for a while, then ties the socket to the path.
bool settlePath(std::intptr_t socket, const Peer& ours, const Peer& theirs, const Place& path,
                std::chrono::milliseconds time, const std::atomic<bool>& stop);

}  // namespace rp
