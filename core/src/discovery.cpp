#include "rp/discovery.h"

#include <algorithm>
#include <memory>

#include "net.h"
#ifdef _WIN32
#include <iphlpapi.h>
#else
#include <ifaddrs.h>
#endif
#include "text.h"

namespace rp {
namespace {

enum class Sent { Yes, No, NotNow };
Sent sendTo(net::Handle h, const std::string& data, const std::string& address, uint16_t port) {
    const auto to = net::parseAddress(address, port);
    if (!to) return Sent::No;
    // Never wait: packets to addresses nobody has pile up in the socket until
    // the system gives up on them, seconds later.
    if (::sendto(h, data.data(), static_cast<net::Size>(data.size()), 0,
                 reinterpret_cast<const sockaddr*>(&*to), sizeof *to) >= 0)
        return Sent::Yes;
    return net::outOfRoom(net::lastError()) ? Sent::NotNow : Sent::No;
}

const char* protocolVersion(Model model) {
    return model == Model::PS5 ? "00030010" : "00020020";
}

using text::parseWhole;
using text::trim;

}  // namespace

uint16_t discoveryPort(Model model) { return model == Model::PS5 ? 9302 : 987; }

std::string buildSearch(Model model) {
    std::string s = "SRCH * HTTP/1.1\ndevice-discovery-protocol-version:";
    s += protocolVersion(model);
    s += '\n';
    s += '\0';
    return s;
}

std::optional<std::string> buildWakeup(Model model, std::string_view registKey) {
    uint32_t credential = 0;
    if (registKey.empty() || registKey.size() > 8 || !parseWhole(registKey, credential, 16))
        return std::nullopt;
    std::string s =
        "WAKEUP * HTTP/1.1\nclient-type:vr\nauth-type:R\nmodel:w\napp-type:r\nuser-credential:";
    s += std::to_string(credential);
    s += "\ndevice-discovery-protocol-version:";
    s += protocolVersion(model);
    s += '\n';
    s += '\0';
    return s;
}

std::optional<Console> parseReply(std::string_view packet, std::string_view address) {
    packet = packet.substr(0, packet.find('\0'));
    constexpr std::string_view kStatus = "HTTP/1.1 ";
    if (packet.substr(0, kStatus.size()) != kStatus) return std::nullopt;

    int status = 0;
    if (!parseWhole(packet.substr(kStatus.size(), 3), status)) return std::nullopt;

    Console c;
    c.address = address;
    c.state = status == 200   ? PowerState::Ready
              : status == 620 ? PowerState::Standby
                              : PowerState::Unknown;

    bool knownType = false;
    auto lineEnd = packet.find('\n');
    while (lineEnd != std::string_view::npos) {
        packet.remove_prefix(lineEnd + 1);
        lineEnd = packet.find('\n');
        const auto line = packet.substr(0, lineEnd);
        const auto colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        const auto key = trim(line.substr(0, colon));
        const auto value = trim(line.substr(colon + 1));
        if (key == "host-type") {
            knownType = value == "PS5" || value == "PS4";
            c.model = value == "PS4" ? Model::PS4 : Model::PS5;
        } else if (key == "host-id") {
            c.id = value;
        } else if (key == "host-name") {
            c.name = value;
        } else if (key == "system-version") {
            c.systemVersion = value;
        } else if (key == "running-app-name") {
            c.runningApp = value;
        } else if (key == "host-request-port") {
            if (!parseWhole(value, c.requestPort)) return std::nullopt;
        }
    }
    if (!knownType || c.id.empty()) return std::nullopt;
    return c;
}

std::vector<std::string> targetsFor(uint32_t address, uint32_t netmask) {
    const auto text = [](uint32_t a) {
        char buffer[INET_ADDRSTRLEN] = {};
        in_addr in{};
        in.s_addr = htonl(a);  // a union on Windows
        ::inet_ntop(AF_INET, &in, buffer, sizeof buffer);
        return std::string(buffer);
    };
    std::vector<std::string> targets;
    if (~netmask < 3) return targets;  // a /31 or /32 has no other hosts to ask
    targets.push_back(text(address | ~netmask));
    const uint32_t mask = std::max(netmask, 0xffffff00u);
    for (uint32_t host = (address & mask) + 1; host < (address | ~mask); ++host)
        if (host != address) targets.push_back(text(host));
    return targets;
}

std::vector<std::string> localTargets() {
    // Connecting a UDP socket sends nothing; it only picks the way out. The
    // address is one reserved for documentation (RFC 5737).
    const net::Socket probe(SOCK_DGRAM);
    const auto outside = *net::parseAddress("192.0.2.1", 9);
    sockaddr_in self{};
    socklen_t size = sizeof self;
    if (::connect(probe.handle(), reinterpret_cast<const sockaddr*>(&outside), sizeof outside) != 0 ||
        ::getsockname(probe.handle(), reinterpret_cast<sockaddr*>(&self), &size) != 0)
        return {};
    const auto host = [](const sockaddr* a) {
        return ntohl(reinterpret_cast<const sockaddr_in*>(a)->sin_addr.s_addr);
    };
    const uint32_t mine = ntohl(self.sin_addr.s_addr);
#ifdef _WIN32
    ULONG bytes = 32768;
    std::vector<uint64_t> buffer;
    const auto list = [&] { return reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); };
    ULONG result;
    do {
        buffer.resize(bytes / sizeof(uint64_t) + 1);
        result = ::GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_DNS_SERVER, nullptr, list(), &bytes);
    } while (result == ERROR_BUFFER_OVERFLOW);
    if (result != NO_ERROR) return {};
    for (auto* a = list(); a; a = a->Next)
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next)
            if (host(u->Address.lpSockaddr) == mine && u->OnLinkPrefixLength > 0)
                return targetsFor(mine, 0xffffffffu << (32 - u->OnLinkPrefixLength));
#else
    ifaddrs* list = nullptr;
    if (::getifaddrs(&list) != 0) return {};
    const std::unique_ptr<ifaddrs, decltype(&::freeifaddrs)> owner(list, ::freeifaddrs);
    for (const ifaddrs* i = list; i; i = i->ifa_next)
        if (i->ifa_addr && i->ifa_netmask && i->ifa_addr->sa_family == AF_INET &&
            host(i->ifa_addr) == mine)
            return targetsFor(mine, host(i->ifa_netmask));
#endif
    return {};
}

std::vector<Console> search(const SearchOptions& options) {
    using Clock = std::chrono::steady_clock;
    using std::chrono::milliseconds;
    std::vector<Console> found;
    const auto targets = options.targets.empty() ? localTargets() : options.targets;

    // One socket per model, so one's unsent packets don't hold back the other's.
    struct Search {
        Model model;
        net::Handle socket;
        size_t next = 0;  // the target to ask next
        Clock::time_point roundStart{};
    };
    const net::Socket sockets[2] = {net::Socket(SOCK_DGRAM), net::Socket(SOCK_DGRAM)};
    for (const auto& s : sockets) net::setOption(s.handle(), SO_BROADCAST, 1);
    Search searches[] = {{Model::PS5, sockets[0].handle()}, {Model::PS4, sockets[1].handle()}};

    // The first packet to a console that's resting is easily lost, while the network still looks for it.
    const bool one = targets.size() == 1;
    const auto again = milliseconds(one ? 250 : 500);
    const auto deadline = Clock::now() + options.timeout;
    while (Clock::now() < deadline) {
        net::Poll polls[2];
        for (size_t i = 0; i < 2; ++i) {
            auto& s = searches[i];
            const auto now = Clock::now();
            // UDP can be lost, so ask everyone again until the time is up.
            if (s.next == targets.size() && now - s.roundStart >= again) s.next = 0;
            if (s.next == 0) s.roundStart = now;
            const auto message = buildSearch(s.model);
            const auto port = options.portOverride ? options.portOverride : discoveryPort(s.model);
            while (s.next < targets.size()) {
                if (sendTo(s.socket, message, targets[s.next], port) == Sent::NotNow)
                    break;  // full: go on from here next time
                ++s.next;
            }
            polls[i] = {s.socket, POLLIN, 0};
        }
        if (net::poll(polls, 2, 20) <= 0) continue;

        for (const auto& p : polls) {
            if (!(p.revents & POLLIN)) continue;
            char buffer[2048];
            sockaddr_in from{};
            socklen_t fromSize = sizeof from;
            const auto n = ::recvfrom(p.fd, buffer, sizeof buffer, 0,
                                      reinterpret_cast<sockaddr*>(&from), &fromSize);
            if (n <= 0) continue;
            char address[INET_ADDRSTRLEN] = {};
            ::inet_ntop(AF_INET, &from.sin_addr, address, sizeof address);
            auto console = parseReply({buffer, static_cast<size_t>(n)}, address);
            if (!console) continue;
            const auto same = std::find_if(found.begin(), found.end(),
                                           [&](const Console& c) { return c.id == console->id; });
            if (same == found.end()) found.push_back(std::move(*console));
            else *same = std::move(*console);
            if (one) return found;
        }
    }
    return found;
}

bool wake(Model model, const std::string& address, std::string_view registKey,
          uint16_t portOverride) {
    const auto packet = buildWakeup(model, registKey);
    const net::Socket socket(SOCK_DGRAM);
    return packet && sendTo(socket.handle(), *packet, address,
                            portOverride ? portOverride : discoveryPort(model)) == Sent::Yes;
}

}  // namespace rp
