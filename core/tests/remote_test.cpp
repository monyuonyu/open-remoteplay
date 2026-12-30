// Playing from far away: the control connection over UDP, against a console
// played by this test on a line that loses, repeats and reorders packets.
#include <algorithm>
#include <map>
#include <random>

#include "../src/control_link.h"
#include "../src/path_finder.h"
#include "../src/net.h"
#include "../src/ps5_tables.h"
#include "../src/text.h"
#include "check.h"
#include "rp/far_path.h"
#include "rp/session.h"

using namespace rp;
using std::chrono::milliseconds;

struct FarConsole {
    std::vector<Bytes> out;
    std::vector<Bytes> messages;
    std::string request;
    uint16_t counter = 0xfff0;  // it soon wraps around
    uint16_t next = 0;  // everything before it has come
    std::map<uint16_t, Bytes> early;

    static Bytes frame(uint16_t type, Bytes body) {
        Bytes f(8);
        put16(&f[0], 0xc000 | static_cast<uint32_t>(8 + body.size()));
        put32(&f[2], 0x13579bdf);  // not the mark we send
        put16(&f[6], type);
        f.insert(f.end(), body.begin(), body.end());
        return f;
    }
    static Bytes numbers(uint16_t a, uint16_t b, size_t size = 4) {
        Bytes n(size);
        put16(&n[0], a);
        put16(&n[2], b);
        return n;
    }
    static Bytes message(uint8_t v) { return {0, 0, 0, 1, 0, 0x33, 0, 0, v}; }
    void say(uint8_t v) {
        auto body = numbers(counter++, 0, 8);
        const auto m = message(v);
        body.insert(body.end(), m.begin(), m.end());
        out.push_back(frame(0x1230, body));
    }
    void receive(const Bytes& p) {
        const uint16_t type = get16(&p[6]), from = get16(&p[8]);
        if (type == 0x8030) {
            Bytes body(8);
            body.insert(body.end(), {1, 2, 3});
            out.push_back(frame(0xd000, body));
        } else if (type == 0x9030) {
            CHECK(Bytes(p.end() - 3, p.end()) == (Bytes{1, 2, 3}));
            out.push_back(frame(0xa030, numbers(counter++, 0)));
        } else if (type == 0x2030) {
            request.assign(p.begin() + 22, p.end());
            Bytes body(2);
            put16(&body[0], counter++);
            next = static_cast<uint16_t>(from + 1);
            const std::string text = "HTTP/1.1 200 OK\r\n\r\n";
            body.insert(body.end(), text.begin(), text.end());
            out.push_back(frame(0x0230, body));
        } else if (type == 0x0230) {
            if (distance(from, next) >= 0) early[from] = Bytes(p.begin() + 10, p.end());
            for (auto it = early.find(next); it != early.end(); it = early.find(next)) {
                messages.push_back(std::move(it->second));
                early.erase(it);
                ++next;
            }
            out.push_back(frame(0x2430, numbers(counter, next)));
        }
    }
};

static void overLine(unsigned lossPercent, unsigned seed) {
    std::mt19937 random(seed);
    Clock::time_point t{};
    FarConsole console;
    ControlLink link;
    std::vector<Bytes> toConsole;
    std::string response;
    std::vector<uint8_t> got;
    link.send = [&](const uint8_t* p, size_t n) { toConsole.emplace_back(p, p + n); };
    link.onResponse = [&](const uint8_t* p, size_t n) { response.append(reinterpret_cast<const char*>(p), n); };
    link.onMessage = [&](const uint8_t* p, size_t n) { CHECK(n == 9); got.push_back(p[8]); };
    const auto run = [&](int steps) {
        for (int i = 0; i < steps; ++i) {
            auto a = std::move(toConsole);
            auto b = std::move(console.out);
            toConsole.clear();
            console.out.clear();
            std::shuffle(b.begin(), b.end(), random);
            for (const auto& p : a)
                if (random() % 100 >= lossPercent) console.receive(p);
            for (const auto& p : b) {
                if (random() % 100 < lossPercent) continue;
                link.receive(p.data(), p.size(), t);
                if (random() % 100 < lossPercent) link.receive(p.data(), p.size(), t);
            }
            link.tick(t += milliseconds(100));
        }
    };
    link.open(0x12345678, 0xfffe, t);
    run(60);
    CHECK(link.state() == ControlLink::State::Open);
    link.request("GET / HTTP/1.1\r\n\r\n", t);
    run(60);
    CHECK(console.request == "GET / HTTP/1.1\r\n\r\n" && response == "HTTP/1.1 200 OK\r\n\r\n");
    for (uint8_t i = 0; i < 20; ++i) link.sendMessage(FarConsole::message(i), t);
    run(100);
    CHECK(console.messages.size() == 20);
    for (uint8_t i = 0; i < 20; ++i)
        CHECK(i < console.messages.size() && console.messages[i] == FarConsole::message(i));
    CHECK(link.deadline() == Clock::time_point::max());  // all of it was acknowledged
    if (lossPercent) return;  // this console doesn't send anything again
    for (uint8_t i = 0; i < 20; ++i) console.say(i);
    run(3);
    CHECK(got.size() == 20);
    const auto end = FarConsole::frame(0xc000, {});
    link.finish(t);
    link.receive(end.data(), end.size(), t);
    CHECK(link.state() == ControlLink::State::Finished);
}

static void silenceAndRubbish() {
    ControlLink link;
    Clock::time_point t{};
    unsigned sent = 0;
    link.send = [&](const uint8_t*, size_t) { ++sent; };
    link.onResponse = link.onMessage = [](const uint8_t*, size_t) {};
    link.open(1, 1, t);
    for (int i = 0; i < 100; ++i) link.tick(t += milliseconds(100));
    CHECK(link.state() == ControlLink::State::Failed && sent == 8);

    std::mt19937 random(3);
    for (const bool open : {false, true}) {
        link.open(1, 1, t);
        if (open) {
            const auto a = FarConsole::frame(0xd000, Bytes(9)), b = FarConsole::frame(0xa030, Bytes(4));
            link.receive(a.data(), a.size(), t);
            link.receive(b.data(), b.size(), t);
            CHECK(link.state() == ControlLink::State::Open);
        }
        for (int i = 0; i < 50000; ++i) {
            Bytes body(random() % 30);
            for (auto& b : body) b = static_cast<uint8_t>(random());
            auto p = FarConsole::frame(static_cast<uint16_t>(random() & 0x3fff), body);
            if (random() % 3 == 0) p[1] = static_cast<uint8_t>(random());
            p.resize(random() % (p.size() + 1));
            p.shrink_to_fit();
            link.receive(p.data(), p.size(), t);
        }
    }
}

// A router that lets in only what comes from where something was sent before.
// A strict one also shows another port to everyone it talks to.
struct Router {
    uint32_t outside;
    bool strict;
    std::vector<std::pair<Endpoint, uint16_t>> holes;  // to whom, through which port
    Endpoint out(const Endpoint& to) {
        for (const auto& [who, port] : holes)
            if (who == to) return {outside, port};
        holes.push_back({to, static_cast<uint16_t>(strict ? 5000 + holes.size() : 5000)});
        return {outside, holes.back().second};
    }
    bool in(const Endpoint& from, uint16_t port) const {
        return std::any_of(holes.begin(), holes.end(),
                           [&](const auto& h) { return h.first == from && h.second == port; });
    }
};

static bool meet(bool strictA, bool strictB, unsigned loss, unsigned seed) {
    std::mt19937 random(seed);
    Router ra{0x01010101, strictA, {}}, rb{0x02020202, strictB, {}};
    PathFinder a, b;
    PathFinder::Side sa{{1, 2, 3}, 77}, sb{{9, 8, 7}, 88};
    struct Packet { Endpoint from, to; Bytes data; };
    std::vector<Packet> wire;
    a.send = [&](const Endpoint& to, const uint8_t* p, size_t n) { wire.push_back({ra.out(to), to, {p, p + n}}); };
    b.send = [&](const Endpoint& to, const uint8_t* p, size_t n) { wire.push_back({rb.out(to), to, {p, p + n}}); };
    Clock::time_point t{};
    // Each also hears of an address at the other's home, where nobody is.
    a.start(sa, sb, {{0xc0a80002, 9303}, {rb.outside, 5000}}, {1, 1, 1, 1, 1}, t);
    b.start(sb, sa, {{0xc0a80003, 9303}, {ra.outside, 5000}}, {2, 2, 2, 2, 2}, t);
    for (int i = 0; i < 260 && !(a.open() && b.open()); ++i) {
        const auto now = std::move(wire);
        wire.clear();
        for (const auto& p : now) {
            if (random() % 100 < loss) continue;
            if (p.to.address == ra.outside && ra.in(p.from, p.to.port)) a.receive(p.from, p.data.data(), p.data.size());
            if (p.to.address == rb.outside && rb.in(p.from, p.to.port)) b.receive(p.from, p.data.data(), p.data.size());
        }
        a.tick(t += milliseconds(50));
        b.tick(t);
    }
    if (a.open()) CHECK(a.path()->address == rb.outside);
    if (!a.path()) CHECK(a.failed());
    return a.open() && b.open();
}

static void paths() {
    CHECK(meet(false, false, 0, 1));
    for (unsigned seed = 1; seed <= 100; ++seed) CHECK(meet(false, false, 30, seed));
    CHECK(!meet(true, true, 0, 1));  // two strict routers: no way through

    // An answer to somebody else's knock, or by somebody else, isn't a path
    PathFinder f;
    std::vector<Bytes> sent;
    f.send = [&](const Endpoint&, const uint8_t* p, size_t n) { sent.emplace_back(p, p + n); };
    f.start({{1}, 1}, {{2}, 2}, {{5, 5}}, {1, 2, 3, 4, 5}, {});
    CHECK(sent.size() == 1 && sent[0].size() == 88);
    auto answer = sent[0];
    answer[0] = 7;
    CHECK(f.receive({5, 5}, answer.data(), answer.size()) && !f.path());  // our own name first: an echo
    std::swap_ranges(answer.begin() + 4, answer.begin() + 24, answer.begin() + 36);
    answer[75] ^= 1;
    CHECK(f.receive({5, 5}, answer.data(), answer.size()) && !f.path());
    answer[75] ^= 1;
    CHECK(f.receive({5, 5}, answer.data(), answer.size()) && f.path() && !f.open());
    CHECK(!f.receive({5, 5}, answer.data(), 87));

    // The example of RFC 5769, and answers cut short
    const std::array<uint8_t, 12> id = {0xb7, 0xe7, 0xa7, 0x01, 0xbc, 0x34, 0xd6, 0x86, 0xfa, 0x87, 0xdf, 0xae};
    Bytes stun = {1, 1, 0, 0x0c, 0x21, 0x12, 0xa4, 0x42};
    stun.insert(stun.end(), id.begin(), id.end());
    stun.insert(stun.end(), {0, 0x20, 0, 8, 0, 1, 0xa1, 0x47, 0xe1, 0x12, 0xa6, 0x43});
    const auto seen = stunAnswer(stun.data(), stun.size(), id);
    CHECK(seen && *seen == (Endpoint{0xc0000201, 32853}));
    for (size_t n = 0; n < stun.size(); ++n) {
        const Bytes cut(stun.begin(), stun.begin() + static_cast<ptrdiff_t>(n));
        CHECK(!stunAnswer(cut.data(), cut.size(), id));
    }
    CHECK(stunRequest(id).size() == 20);
}

// A whole session's beginning over a path, up to where it asks for the second one.
struct Far : PathOpener, SessionListener {
    RemoteSecrets secret{{1, 2, 3, 4, 5, 6, 7, 8}, {1}, {2}, {3}};
    net::Handle console, client, console2, client2;
    std::atomic<bool> asked{false}, over{false};
    Ending ending = Ending::Stopped;
    std::string detail;

    static sockaddr_in bound(net::Handle h) {
        auto a = *net::parseAddress("127.0.0.1", 0);
        socklen_t size = sizeof a;
        CHECK(::bind(h, reinterpret_cast<sockaddr*>(&a), size) == 0);
        ::getsockname(h, reinterpret_cast<sockaddr*>(&a), &size);
        return a;
    }
    static void tie(net::Handle x, net::Handle y) {
        const auto a = bound(x), b = bound(y);
        CHECK(::connect(y, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0);
        CHECK(::connect(x, reinterpret_cast<const sockaddr*>(&b), sizeof b) == 0);
    }
    Far() : console(net::open(SOCK_DGRAM)), client(net::open(SOCK_DGRAM)),
            console2(net::open(SOCK_DGRAM)), client2(net::open(SOCK_DGRAM)) {
        tie(console, client);
        tie(console2, client2);
    }
    ~Far() override {
        net::closeHandle(console);
        net::closeHandle(console2);
    }
    std::optional<std::intptr_t> control() override { return static_cast<std::intptr_t>(client); }
    RemoteSecrets secrets() override { return secret; }
    std::optional<std::intptr_t> stream() override {
        asked = true;
        return static_cast<std::intptr_t>(client2);
    }
    void stop() override {}
    void onVideoFormat(unsigned, unsigned, const Bytes&) override {}
    bool onVideoFrame(const VideoFrame&) override { return true; }
    void onEnded(Ending e, const std::string& d) override {
        ending = e;
        detail = d;
        over = true;
    }

    // Reads the registration the way the console does, and answers it.
    Bytes registered(const Bytes& body) const {
        const unsigned column = body[0] >> 3;
        Block nonce;
        for (size_t i = 0; i < 16; ++i) {
            const uint8_t masked = i < 8 ? body[0x191 + i] : body[0xc7 + i - 8];
            nonce[i] = static_cast<uint8_t>((masked ^ ps5::kRemoteNonceTable[i * 32 + column]) - 0x2b + i);
        }
        const auto cipher = Cipher::forRegisteringRemotely(nonce, body[0x18d] & 31, secret.ours, secret.ours2, secret.theirs);
        const auto fields = cipher.decrypt(0, &body[0x1e0], body.size() - 0x1e0);
        CHECK(std::string(fields.begin(), fields.end()).find("Np-AccountId: AQIDBAUGBwg=") != std::string::npos);
        const std::string answer = "PS5-Nickname: x\r\nPS5-Mac: 0a0b0c0d0e0f\r\nPS5-RegistKey: "
            "31613262336334640000000000000000\r\nRP-Key: 000102030405060708090a0b0c0d0e0f\r\n";
        return cipher.encrypt(0, reinterpret_cast<const uint8_t*>(answer.data()), answer.size());
    }
};

static void beginning() {
    Far away;
    Block key;
    for (uint8_t i = 0; i < 16; ++i) key[i] = i;
    const Block nonce{9, 8, 7, 6, 5, 4, 3, 2, 1};
    const auto cipher = Cipher::forSession(nonce, key);
    uint16_t counter = 100;
    unsigned step = 0, controls = 0;
    bool switched = false, streaming = false;
    const auto say = [&](uint16_t type, Bytes body) {
        const auto f = FarConsole::frame(type, std::move(body));
        net::send(away.console, f.data(), f.size());
    };
    const auto data = [&](const std::string& s) {
        Bytes body(2);
        put16(&body[0], counter++);
        body.insert(body.end(), s.begin(), s.end());
        say(0x0230, body);
    };
    Credentials old;  // from home: not to be used
    old.registKey = "ffffffff";
    // Session closes the client's socket; the listener has to outlive it.
    Session session("192.0.2.7", old, {}, away, std::shared_ptr<PathOpener>(&away, [](PathOpener*) {}));
    session.start();
    const auto until = Clock::now() + std::chrono::seconds(20);
    while (!away.over && !streaming && Clock::now() < until) {
        uint8_t hello[64];
        // The stream's own first packet: only after both have agreed to switch
        if (net::receive(away.console2, hello, sizeof hello) > 13) streaming = hello[0] == 0 && hello[13] == 1;
        if (step == 5 && away.asked) {
            // The session ID, only once the second path was asked for
            const std::string id = "xSession1234";
            const auto sealed = cipher.encrypt(1, reinterpret_cast<const uint8_t*>(id.data()), id.size());
            std::string m(8, '\0');
            put32(reinterpret_cast<uint8_t*>(&m[0]), static_cast<uint32_t>(sealed.size()));
            put16(reinterpret_cast<uint8_t*>(&m[4]), 0x33);
            data(m.append(sealed.begin(), sealed.end()));
            step = 6;
        }
        net::Poll wait{away.console, POLLIN, 0};
        net::poll(&wait, 1, 50);
        Bytes p(2048);
        const auto n = net::receive(away.console, p.data(), p.size());
        if (n < 10) continue;
        p.resize(static_cast<size_t>(n));
        const uint16_t type = get16(&p[6]);
        if (type == 0x8030) say(0xd000, Bytes(12));
        if (type == 0x9030) say(0xa030, FarConsole::numbers(counter++, 0));
        if (type == 0x2430 && step % 2 == 1 && step < 4) {
            ++step;
            say(0xc000, {});
        }
        if (type == 0x2030) {
            const std::string text(p.begin() + 22, p.end());
            const auto end = text.find("\r\n\r\n");
            CHECK(end != std::string::npos);
            if (step == 0 && text.rfind("POST /sie/ps5/rp/sess/rgst", 0) == 0) {
                const auto b = away.registered(Bytes(text.begin() + static_cast<ptrdiff_t>(end + 4), text.end()));
                data("HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(b.size()) + "\r\n\r\n" + std::string(b.begin(), b.end()));
                step = 1;
            } else if (step == 2 && text.rfind("GET /sie/ps5/rp/sess/init", 0) == 0) {
                // With the key it was given just now
                CHECK(text.find("RP-Registkey: 3161326233633464") != std::string::npos);
                data("HTTP/1.1 200 OK\r\nRP-Nonce: " + text::toBase64(nonce.data(), nonce.size()) + "\r\n\r\n");
                step = 3;
            } else if (step == 4 && text.rfind("GET /sie/ps5/rp/sess/ctrl", 0) == 0) {
                data("HTTP/1.1 200 OK\r\nRP-Server-Type: AAAA\r\n\r\n");
                step = 5;
            }
        }
        if (type == 0x0230) {
            ++controls;
            say(0x2430, FarConsole::numbers(counter, static_cast<uint16_t>(get16(&p[8]) + 1)));
            if (p.size() == 34 && get16(&p[14]) == 0x0d) {
                CHECK(controls >= 5);  // after it was told of the controller and the rest
                switched = true;
                data(std::string("\0\0\0\0\0\x34\0\0", 8));
            }
        }
    }
    session.stop();
    CHECK(step == 6 && switched && streaming && away.ending == Ending::Stopped);
    if (!streaming) std::printf("  %u 段目で終わった: %s\n", step, away.detail.c_str());
}

// The same finding of a path, with real sockets on this machine
static void guesses() {
    const auto ports = [](const std::vector<Place>& p) {
        std::vector<int> out;
        for (const auto& x : p) out.push_back(x.port);
        return out;
    };
    using Ports = std::vector<int>;
    const Place first{"1.2.3.4", 40000};
    CHECK(ports(guessOutside(first, Place{"1.2.3.4", 40000}, 40000)) == Ports{40000});
    CHECK((ports(guessOutside(first, std::nullopt, 5000)) == Ports{40000, 5000}));
    CHECK((ports(guessOutside(first, Place{"1.2.3.4", 40002}, 5000)) ==
           Ports{40004, 40006, 40008, 40010, 40012, 40014, 40016, 40018, 40002, 40000, 5000}));
    CHECK((ports(guessOutside(first, Place{"1.2.3.4", 1500}, 5000)) == Ports{1500, 40000, 5000}));  // at random
    CHECK((ports(guessOutside({"1.2.3.4", 65530}, Place{"1.2.3.4", 65534}, 5000)) == Ports{65534, 65530, 5000}));
}

static void sockets() {
    const auto a = openPathSocket(), b = openPathSocket();
    CHECK(a && b);
    if (!a || !b) return;
    const Place atA{"127.0.0.1", placeAtHome(*a).port}, atB{"127.0.0.1", placeAtHome(*b).port};
    CHECK(atA.port && atB.port && placeAtHome(*a).address.find('.') != std::string::npos);
    const Peer pa{{1, 2}, 11}, pb{{3, 4}, 22};
    std::atomic<bool> stop{false};
    bool settled = false;
    std::thread other([&] {
        const auto path = findPath(*b, pb, pa, {{"127.0.0.1", 9}, atA}, stop);
        CHECK(path && path->port == atA.port);
        settled = path && settlePath(*b, pb, pa, *path, milliseconds(300), stop);
    });
    const auto path = findPath(*a, pa, pb, {atB, {"nonsense", 1}}, stop);
    CHECK(path && path->port == atB.port && path->address == "127.0.0.1");
    CHECK(path && settlePath(*a, pa, pb, *path, milliseconds(300), stop));
    other.join();
    CHECK(settled);
    closePathSocket(*b);
    stop = true;
    const auto c = openPathSocket();
    CHECK(c && !findPath(*c, pa, pb, {atB}, stop));
    closePathSocket(*c);
    closePathSocket(*a);
}

int main() {
    guesses();
    sockets();
    beginning();
    paths();
    overLine(0, 1);
    for (unsigned seed = 1; seed <= 200; ++seed) overLine(20, seed);
    silenceAndRubbish();
    return finish();
}
