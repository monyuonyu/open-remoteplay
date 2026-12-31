
#include <atomic>
#include <random>
#include <thread>

#include "../src/net.h"
#include "check.h"
#include "rp/discovery.h"


static const std::string kReply =
    "HTTP/1.1 620 Server Standby\nhost-id:0123456789AB\nhost-type:PS5\n"
    "host-name:リビングのPS5\nhost-request-port:997\n"
    "device-discovery-protocol-version:00030010\nsystem-version:10000000\n";

int main() {
    using namespace rp;
    // Reading replies
    auto c = parseReply(kReply, "192.0.2.1");
    CHECK(c && c->state == PowerState::Standby && c->model == Model::PS5);
    CHECK(c && c->name == "リビングのPS5" && c->requestPort == 997 && c->address == "192.0.2.1");
    CHECK(!parseReply("", "x"));
    CHECK(!parseReply("HTTP/1.1 2", "x"));
    CHECK(!parseReply("HTTP/1.1 200 Ok\nhost-type:PS5\n", "x"));
    CHECK(!parseReply("HTTP/1.1 200 Ok\nhost-id:1\nhost-type:TV\n", "x"));
    CHECK(!parseReply("HTTP/1.1 200 Ok\nhost-id:1\nhost-type:PS5\nhost-request-port:99999\n", "x"));

    // Wake-up packets
    auto w = buildWakeup(Model::PS5, "ffffffff");
    CHECK(w && w->find("user-credential:4294967295\n") != std::string::npos);
    CHECK(!buildWakeup(Model::PS5, "") && !buildWakeup(Model::PS5, "123456789"));
    CHECK(!buildWakeup(Model::PS5, "12zz") && !buildWakeup(Model::PS5, "-1"));

    // Whom to ask
    const auto home = targetsFor(0xc0a80164, 0xffffff00);
    CHECK(home.size() == 254 && home.front() == "192.168.1.255");
    CHECK(home[1] == "192.168.1.1" && home.back() == "192.168.1.254");
    for (const auto& t : home) CHECK(t != "192.168.1.100");
    const auto wide = targetsFor(0x0a000105, 0xff000000);
    CHECK(wide.size() == 254 && wide.front() == "10.255.255.255" && wide[1] == "10.0.1.1");
    CHECK(targetsFor(0xc0a80164, 0xfffffffc).size() == 3);
    CHECK(targetsFor(0xc0a80164, 0xffffffff).empty());

    // Damaged packets must never crash
    std::mt19937 random(1);
    for (int i = 0; i < 200000; ++i) {
        auto s = kReply;
        for (int k = 0; k < 4; ++k) s[random() % s.size()] = static_cast<char>(random());
        s.resize(random() % (s.size() + 1));
        parseReply(s, "x");
    }

    // A fake console on this machine
    net::prepare();
    const net::Handle fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof a;
    CHECK(::bind(fd, reinterpret_cast<sockaddr*>(&a), size) == 0);
    ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &size);
    std::atomic<bool> stop{false}, woken{false};
    std::thread fake([&] {
        int asked = 0;
        while (!stop) {
            net::Poll p{fd, POLLIN, 0};
            if (net::poll(&p, 1, 20) <= 0) continue;
            char b[2048];
            sockaddr_in from{};
            socklen_t n = sizeof from;
            const auto got = ::recvfrom(fd, b, sizeof b, 0, reinterpret_cast<sockaddr*>(&from), &n);
            const std::string message(b, got > 0 ? static_cast<size_t>(got) : 0);
            if (message.rfind("WAKEUP", 0) == 0) woken = true;
            // The first two searches get no reply, as if they were lost.
            if (message.rfind("SRCH", 0) == 0 && ++asked > 2)
                ::sendto(fd, kReply.data(), static_cast<net::Size>(kReply.size()), 0, reinterpret_cast<sockaddr*>(&from), n);
        }
    });
    SearchOptions o;
    o.targets = {"127.0.0.1"};
    o.portOverride = ntohs(a.sin_port);
    o.timeout = std::chrono::milliseconds(900);
    const auto began = std::chrono::steady_clock::now();
    const auto found = search(o);
    CHECK(std::chrono::steady_clock::now() - began < std::chrono::milliseconds(850));  // not until the time is up
    CHECK(found.size() == 1 && found[0].address == "127.0.0.1");
    CHECK(wake(Model::PS5, "127.0.0.1", "1a2b3c4d", o.portOverride));
    for (int i = 0; i < 100 && !woken; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(woken);
    stop = true;
    fake.join();
    net::closeHandle(fd);
    return finish();
}
