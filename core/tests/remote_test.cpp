// Playing from far away: the control connection over UDP, against a console
// played by this test on a line that loses, repeats and reorders packets.
#include <algorithm>
#include <map>
#include <random>

#include "../src/control_link.h"
#include "check.h"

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
        put32(&f[2], 0x244f244f);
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

int main() {
    overLine(0, 1);
    for (unsigned seed = 1; seed <= 200; ++seed) overLine(20, seed);
    silenceAndRubbish();
    return finish();
}
