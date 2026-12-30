#pragma once
#include <array>
#include <functional>
#include <optional>
#include <vector>

#include "bytes.h"
#include "video_assembler.h"

namespace rp {

// An IPv4 address and port, both as numbers.
struct Endpoint {
    uint32_t address = 0;
    uint16_t port = 0;
    bool operator==(const Endpoint& o) const { return address == o.address && port == o.port; }
};

// Asks a STUN server how we look from outside our router.
Bytes stunRequest(const std::array<uint8_t, 12>& id);
std::optional<Endpoint> stunAnswer(const uint8_t* packet, size_t size, const std::array<uint8_t, 12>& id);

// Opens a direct path to the console. Each side knows, through PSN, the
// addresses at which the other might be reached, and knocks on all of them at
// the same time: a knock going out is what makes a router let the other
// side's in. The first address that answers is the path.
class PathFinder {
public:
    using Name = std::array<uint8_t, 20>;
    struct Side { Name name{}; uint16_t id = 0; };

    std::function<void(const Endpoint&, const uint8_t*, size_t)> send;

    // `knock` is a random number that the answers have to repeat.
    void start(const Side& ours, const Side& theirs, std::vector<Endpoint> places,
               const std::array<uint8_t, 5>& knock, Clock::time_point now);
    // False if the packet isn't part of this, but of what goes over the path.
    bool receive(const Endpoint& from, const uint8_t* packet, size_t size);
    void tick(Clock::time_point now);
    Clock::time_point deadline() const;

    // Found once an address answered our knock.
    std::optional<Endpoint> path() const { return path_; }
    // Whether the console found its way to us, too.
    bool open() const { return path_ && heard_; }
    bool failed() const { return failed_; }

private:
    void knockAt(const Endpoint& place);

    Side ours_, theirs_;
    std::vector<Endpoint> places_;
    std::array<uint8_t, 5> knock_{};
    std::optional<Endpoint> path_;
    bool heard_ = false, failed_ = false, started_ = false;
    Clock::time_point next_{}, end_{};
};

}  // namespace rp
