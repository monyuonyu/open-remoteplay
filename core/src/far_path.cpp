#include "rp/far_path.h"

#include <algorithm>

#include "crypto.h"
#include "net.h"
#include "path_finder.h"

namespace rp {
namespace {

using net::Clock;
using std::chrono::milliseconds;

net::Handle handleOf(std::intptr_t s) { return static_cast<net::Handle>(s); }

sockaddr_in socketAddress(const Endpoint& e) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(e.port);
    a.sin_addr.s_addr = htonl(e.address);
    return a;
}
std::optional<Endpoint> endpoint(const Place& p) {
    const auto a = net::parseAddress(p.address, p.port);
    if (!a) return std::nullopt;
    return Endpoint{ntohl(a->sin_addr.s_addr), p.port};
}
Place place(const Endpoint& e) {
    return {std::to_string(e.address >> 24) + "." + std::to_string(e.address >> 16 & 255) + "." +
                std::to_string(e.address >> 8 & 255) + "." + std::to_string(e.address & 255), e.port};
}

void sendTo(net::Handle s, const Endpoint& to, const uint8_t* p, size_t n) {
    const auto a = socketAddress(to);
    ::sendto(s, reinterpret_cast<const char*>(p), static_cast<net::Size>(n), net::kSendFlags,
             reinterpret_cast<const sockaddr*>(&a), sizeof a);
}

// The next packet, or nothing by then.
std::optional<std::pair<Endpoint, Bytes>> receiveFrom(net::Handle s, Clock::time_point until) {
    for (;;) {
        Bytes p(1500);
        sockaddr_in from{};
        socklen_t size = sizeof from;
        const auto n = ::recvfrom(s, reinterpret_cast<char*>(p.data()), static_cast<net::Size>(p.size()), 0,
                                  reinterpret_cast<sockaddr*>(&from), &size);
        if (n > 0) {
            p.resize(static_cast<size_t>(n));
            return std::pair{Endpoint{ntohl(from.sin_addr.s_addr), ntohs(from.sin_port)}, std::move(p)};
        }
        const auto left = std::chrono::ceil<milliseconds>(until - Clock::now()).count();
        if (left <= 0) return std::nullopt;
        net::Poll wait{s, POLLIN, 0};
        net::poll(&wait, 1, static_cast<int>(left));
    }
}

PathFinder::Side side(const Peer& p) { return {p.name, p.id}; }

}  // namespace

std::optional<std::intptr_t> openPathSocket() {
    const auto s = net::open(SOCK_DGRAM);
    if (s == net::kNone) return std::nullopt;
    net::setOption(s, SO_RCVBUF, 1 << 20);
    sockaddr_in any{};
    any.sin_family = AF_INET;
    if (::bind(s, reinterpret_cast<const sockaddr*>(&any), sizeof any) == 0) return static_cast<std::intptr_t>(s);
    net::closeHandle(s);
    return std::nullopt;
}

void closePathSocket(std::intptr_t s) { net::closeHandle(handleOf(s)); }

Place placeAtHome(std::intptr_t s) {
    sockaddr_in port{}, out{};
    socklen_t size = sizeof port;
    ::getsockname(handleOf(s), reinterpret_cast<sockaddr*>(&port), &size);
    // Nothing is sent: this only shows which of our addresses would be used.
    const net::Socket look(SOCK_DGRAM);
    const auto to = *net::parseAddress("192.0.2.1", 9);
    look.connect(to, Clock::now() + milliseconds(100));
    size = sizeof out;
    ::getsockname(look.handle(), reinterpret_cast<sockaddr*>(&out), &size);
    return place({ntohl(out.sin_addr.s_addr), ntohs(port.sin_port)});
}

std::optional<Place> placeOutside(std::intptr_t s) {
    for (const auto& [name, port] : {std::pair{"stun.l.google.com", "19302"}, {"stun.cloudflare.com", "3478"}}) {
        addrinfo want{}, *found = nullptr;
        want.ai_family = AF_INET;
        want.ai_socktype = SOCK_DGRAM;
        if (::getaddrinfo(name, port, &want, &found) != 0 || !found) continue;
        sockaddr_in a{};
        std::copy_n(reinterpret_cast<const char*>(found->ai_addr), sizeof a, reinterpret_cast<char*>(&a));
        ::freeaddrinfo(found);
        const Endpoint server{ntohl(a.sin_addr.s_addr), ntohs(a.sin_port)};
        std::array<uint8_t, 12> id;
        crypto::random(id.data(), id.size());
        const auto question = stunRequest(id);
        for (int i = 0; i < 3; ++i) {
            sendTo(handleOf(s), server, question.data(), question.size());
            const auto until = Clock::now() + milliseconds(700);
            while (const auto p = receiveFrom(handleOf(s), until))
                if (const auto seen = stunAnswer(p->second.data(), p->second.size(), id)) return place(*seen);
        }
    }
    return std::nullopt;
}

std::optional<Place> findPath(std::intptr_t s, const Peer& ours, const Peer& theirs, const std::vector<Place>& places,
                              const std::atomic<bool>& stop) {
    std::vector<Endpoint> to;
    for (const auto& p : places)
        if (const auto e = endpoint(p)) to.push_back(*e);
    std::array<uint8_t, 5> knock;
    crypto::random(knock.data(), knock.size());
    PathFinder finder;
    finder.send = [s](const Endpoint& e, const uint8_t* p, size_t n) { sendTo(handleOf(s), e, p, n); };
    finder.start(side(ours), side(theirs), std::move(to), knock, Clock::now());
    while (!finder.path() && !finder.failed() && !stop) {
        if (const auto p = receiveFrom(handleOf(s), std::min(finder.deadline(), Clock::now() + milliseconds(100))))
            finder.receive(p->first, p->second.data(), p->second.size());
        finder.tick(Clock::now());
    }
    if (!finder.path()) return std::nullopt;
    return place(*finder.path());
}

bool settlePath(std::intptr_t s, const Peer& ours, const Peer& theirs, const Place& path, milliseconds time,
                const std::atomic<bool>& stop) {
    const auto to = endpoint(path);
    if (!to) return false;
    PathFinder finder;
    finder.send = [s](const Endpoint& e, const uint8_t* p, size_t n) { sendTo(handleOf(s), e, p, n); };
    finder.start(side(ours), side(theirs), {}, {}, Clock::now());  // it only answers
    const auto until = Clock::now() + time;
    while (Clock::now() < until && !stop)
        if (const auto p = receiveFrom(handleOf(s), std::min(until, Clock::now() + milliseconds(100))))
            finder.receive(p->first, p->second.data(), p->second.size());
    const auto a = socketAddress(*to);
    return !stop && ::connect(handleOf(s), reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0;
}

}  // namespace rp
