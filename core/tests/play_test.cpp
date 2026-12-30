// What a game depends on: the controller, the streaming protocol against a
// console played by this test, and going on after lost pictures.
#include <algorithm>
#include <cstring>
#include <random>
#include <set>
#include <utility>

#include "../src/bytes.h"
#include "../src/line_watch.h"
#include "../src/pad_sender.h"
#include "../src/reference.h"
#include "../src/takion.h"
#include "../src/text.h"
#include "../src/thrift.h"
#include "check.h"

using namespace rp;
using std::chrono::milliseconds;

static std::vector<PadSender::Packet> take(PadSender& s, Clock::time_point t) {
    std::vector<PadSender::Packet> out;
    while (auto p = s.next(t)) out.push_back(*p);
    return out;
}

static void controller() {
    PadSender s;
    Clock::time_point t = Clock::time_point{} + std::chrono::hours(1);
    auto first = take(s, t);
    CHECK(first.size() == 1 && first[0].type == PadSender::StatePacket && first[0].payload.size() == 28);

    PadState pad;
    pad.buttons = Cross | R3;
    pad.l2 = 128;
    s.set(pad);
    auto sent = take(s, t);
    CHECK(sent.size() == 1 && sent[0].type == PadSender::HistoryPacket);
    // Newest first; three events, numbered from 0
    CHECK(sent[0].sequence == 2 && sent[0].extraCount == 2);
    CHECK((sent[0].payload == Bytes{0x80, 0x86, 128, 0x80, 0xb0, 0x80, 0x88, 0xff}));

    // Repeated four times with the same number, in case it's lost
    unsigned repeats = 0;
    for (int i = 0; i < 40; ++i) {
        t += milliseconds(5);
        for (const auto& p : take(s, t))
            if (p.type == PadSender::HistoryPacket) {
                ++repeats;
                CHECK(p.sequence == 2 && p.payload == sent[0].payload);
            }
    }
    CHECK(repeats == 4);

    // A tap between two looks still gives both events
    PadState up = pad;
    up.buttons = 0;
    s.set(up);
    s.set(pad);
    sent = take(s, t);
    CHECK(!sent.empty() && sent[0].sequence == 6);

    // A swipe: the finger comes down, moves and lifts where it was last
    pad.fingers[0] = {true, 0x123, 0x345};
    s.set(pad);
    pad.fingers[0].x = 0x456;
    s.set(pad);
    pad.fingers[0] = {};
    s.set(pad);
    sent = take(s, t);
    CHECK(!sent.empty() && sent[0].sequence == 9);
    CHECK(!sent.empty() && std::equal(sent[0].payload.begin(), sent[0].payload.begin() + 15,
                                      Bytes{0xc0, 0, 0x45, 0x63, 0x45, 0xd0, 0, 0x45, 0x63, 0x45, 0xd0, 0, 0x12, 0x33, 0x45}.begin()));

    // Moving a stick sends where it is at once, and no button event
    pad.leftX = -32767;
    pad.rightY = 32767;
    s.set(pad);
    sent = take(s, t);
    CHECK(sent.size() == 1 && sent[0].type == PadSender::StatePacket);
    CHECK(get16(&sent[0].payload[17]) == 0x8001 && get16(&sent[0].payload[23]) == 0x7fff);

    // Whatever happens, no event is skipped: a packet's events reach back at
    // least as far as the one before it.
    std::mt19937 random(1);
    int last = -1;
    for (int i = 0; i < 20000; ++i) {
        for (auto k = random() % 3; k > 0; --k) {
            pad.buttons = random() & 0xffff & random();
            pad.l2 = static_cast<uint8_t>(random() % 3 * 100);
            s.set(pad);
            if (last >= 0) break;
        }
        for (const auto& p : take(s, t)) {
            if (p.type != PadSender::HistoryPacket) continue;
            if (last >= 0) CHECK(static_cast<uint16_t>(p.sequence - last) <= p.extraCount + 1);
            last = p.sequence;
        }
        t += milliseconds(1);
    }
}

// The console's side of the protocol, written from its description.
struct FakeConsole {
    uint32_t tag = 0x11223344, client = 0;
    uint32_t next = tag;
    std::unique_ptr<StreamCipher> in, out;
    uint64_t position = 0;
    std::vector<Bytes> toClient, messages;
    std::set<uint32_t> seen;
    unsigned pads = 0;
    bool acknowledge = true;

    void control(uint8_t type, const Bytes& body) {
        Bytes p(17 + body.size());
        put32(&p[1], client);
        p[13] = type;
        put16(&p[15], static_cast<uint32_t>(body.size() + 4));
        std::copy(body.begin(), body.end(), p.begin() + 17);
        if (out) {
            const auto s = out->sign(position, p.data(), p.size());
            std::copy(s.begin(), s.end(), &p[5]);
            put32(&p[9], static_cast<uint32_t>(position));
            position += (p.size() + 15) / 16 * 16;
        }
        toClient.push_back(p);
    }
    void message(const Bytes& data) {
        Bytes b(9);
        put32(&b[0], next++);
        b.insert(b.end(), data.begin(), data.end());
        control(0, b);
    }
    void video(uint16_t sequence, uint16_t frame, const Bytes& data) {
        Bytes p(24);
        p[0] = 0x12;
        put16(&p[1], sequence);
        put16(&p[3], frame);
        put32(&p[5], 0);  // one unit, no parity
        p.insert(p.end(), data.begin(), data.end());
        const auto at = position;
        position += (data.size() + 31) / 16 * 16;
        put32(&p[14], static_cast<uint32_t>(at));
        out->crypt(at + 16, &p[24], data.size());
        const auto s = out->sign(at, p.data(), p.size());
        std::copy(s.begin(), s.end(), &p[10]);
        toClient.push_back(p);
    }
    void receive(const uint8_t* p, size_t size) {
        if ((p[0] & 15) == 6 || (p[0] & 15) == 1) {
            Bytes copy(p, p + size);
            std::array<uint8_t, 4> s;
            std::copy_n(&copy[8], 4, s.begin());
            std::fill_n(&copy[8], 4, uint8_t{0});
            CHECK(in && in->sign(get32(p + 4), copy.data(), size) == s);
            ++pads;
            return;
        }
        if (p[0] != 0) return;
        const uint8_t* const body = p + 17;
        if (p[13] == 1) {
            client = get32(body);
            Bytes b(48);
            put32(&b[0], tag);
            put16(&b[8], 0x64);
            put16(&b[10], 0x64);
            for (size_t i = 16; i < 48; ++i) b[i] = static_cast<uint8_t>(i);
            control(2, b);
        } else if (p[13] == 10) {
            CHECK(size == 49 && body[0] == 16 && get32(p + 1) == tag);
            control(11, {});
        } else if (p[13] == 0) {
            const auto sequence = get32(body);
            if (seen.insert(sequence).second) messages.emplace_back(body + 9, p + size);
            if (!acknowledge) return;
            Bytes ack(12);
            put32(&ack[0], sequence);
            control(3, ack);
        }
    }
};

static void protocol() {
    FakeConsole console;
    Takion client;
    std::vector<Bytes> got;
    std::vector<uint16_t> frames;
    std::vector<Bytes> toConsole;
    client.send = [&](const uint8_t* p, size_t n) { toConsole.emplace_back(p, p + n); };
    client.onMessage = [&](uint8_t, const uint8_t* p, size_t n) { got.emplace_back(p, p + n); };
    client.onVideo = [&](const VideoPacket& v) {
        frames.push_back(v.frame);
        CHECK(v.size == 100 && v.data[99] == static_cast<uint8_t>(v.frame) && v.units == 1);
    };
    client.onAudio = [](const AudioPacket&) {};
    Clock::time_point t{};
    const auto exchange = [&] {
        for (int i = 0; i < 6; ++i) {
            for (const auto& p : std::exchange(toConsole, {})) console.receive(p.data(), p.size());
            for (auto& p : std::exchange(console.toClient, {})) client.receive(p.data(), p.size(), t);
        }
    };
    client.open(t);
    toConsole.clear();  // the first request is lost
    t += milliseconds(250);
    client.tick(t);
    exchange();
    CHECK(client.state() == Takion::State::Open);

    Block key{};
    Secret secret{};
    secret[0] = 7;
    console.in = std::make_unique<StreamCipher>(StreamCipher::ToConsole, key, secret);
    console.out = std::make_unique<StreamCipher>(StreamCipher::FromConsole, key, secret);
    client.secure(key, secret);

    // Messages out of order and twice arrive once and in order
    for (uint8_t i = 0; i < 5; ++i) console.message({i});
    std::reverse(console.toClient.begin(), console.toClient.end());
    console.toClient.push_back(console.toClient[2]);
    exchange();
    CHECK(got.size() == 5);
    for (uint8_t i = 0; i < got.size(); ++i) CHECK(got[i] == Bytes{i});

    // What isn't acknowledged is sent again, and stops once it is
    console.acknowledge = false;
    client.sendMessage(1, {9, 9}, t);
    toConsole.clear();
    console.acknowledge = true;
    t += milliseconds(250);
    client.tick(t);
    exchange();
    CHECK(console.messages.size() == 1 && console.messages[0] == (Bytes{9, 9}));
    t += milliseconds(500);
    client.tick(t);
    CHECK(toConsole.empty());

    // Its answer took 500 ms after a second try, which says nothing; a first try does
    CHECK(client.roundTrip(t) == 0);
    client.sendMessage(1, {8}, t - milliseconds(40));
    exchange();
    CHECK(client.roundTrip(t) == 40);

    // Video, past the point where positions no longer fit in 32 bits
    console.position = 0;
    uint16_t sequence = 0;
    for (uint64_t at = 1000000; at < uint64_t{3} << 32; at += uint64_t{1} << 30) {
        console.position = at / 16 * 16;
        console.video(sequence, sequence, Bytes(100, static_cast<uint8_t>(sequence)));
        ++sequence;
    }
    exchange();
    CHECK(frames.size() == sequence && client.rejected() == 0);

    // A changed packet is thrown away
    console.video(sequence, 200, Bytes(100, 200));
    console.toClient[0][60] ^= 1;
    exchange();
    CHECK(frames.size() == sequence && client.rejected() == 1);

    PadSender::Packet pad{PadSender::StatePacket, 1, 0, Bytes(28)};
    client.sendPad(pad);
    client.reportQuality(0);
    exchange();
    CHECK(console.pads == 1);

    std::mt19937 random(5);
    for (int i = 0; i < 100000; ++i) {
        Bytes p(random() % 80);
        for (auto& b : p) b = static_cast<uint8_t>(random());
        if (!p.empty()) p[0] &= 0x13;
        client.receive(p.data(), p.size(), t);
    }
}

// Headers and a picture like the ones a PS5 makes.

struct BitString {
    std::string bits;
    BitString& u(unsigned v, int n) { while (n-- > 0) bits += (v >> n & 1) ? '1' : '0'; return *this; }
    BitString& ue(unsigned v) {
        int n = 0;
        while ((v + 1) >> (n + 1)) ++n;
        return u(0, n).u(v + 1, n + 1);
    }
    Bytes bytes(bool stop) {
        auto b = bits;
        if (stop) b += '1';
        while (b.size() % 8) b += '0';
        Bytes out;
        for (size_t i = 0; i < b.size(); i += 8) out.push_back(static_cast<uint8_t>(std::stoi(b.substr(i, 8), nullptr, 2)));
        return out;
    }
};

static Bytes picture(const std::vector<std::pair<unsigned, bool>>& kept, const Bytes& content) {
    BitString b;
    b.u(1, 1).ue(0).ue(1).u(5, 4).u(0, 1).ue(static_cast<unsigned>(kept.size())).ue(0);
    unsigned back = 0;
    for (const auto& [distance, used] : kept) {
        b.ue(distance - back - 1).u(used, 1);
        back = distance;
    }
    b.u(0, 1).u(1, 1).ue(0).ue(20);
    Bytes out = {0, 0, 0, 1, 2, 1};
    const auto header = b.bytes(true);
    out.insert(out.end(), header.begin(), header.end());
    out.insert(out.end(), content.begin(), content.end());
    return out;
}

static void lostPictures() {
    BitString sps, pps;
    sps.u(0, 4).u(0, 3).u(1, 1);
    for (int i = 0; i < 12; ++i) sps.u(0x55, 8);
    sps.ue(0).ue(1).ue(1920).ue(1088).u(1, 1).ue(0).ue(0).ue(0).ue(4).ue(0).ue(0).ue(0).u(0, 8);
    pps.ue(0).ue(0).u(0, 1).u(0, 1).u(0, 3).u(0, 8);
    Bytes headers = {0, 0, 0, 1, 0x42, 1};
    const auto a = sps.bytes(true), b = pps.bytes(true);
    headers.insert(headers.end(), a.begin(), a.end());
    for (const int x : {0, 0, 0, 1, 0x44, 1}) headers.push_back(static_cast<uint8_t>(x));
    headers.insert(headers.end(), b.begin(), b.end());

    PictureRepair repair;
    const Bytes content = {0, 0, 3, 1, 0xaa, 0xbb, 0, 0, 3, 2, 0xcc};
    const auto missing = [](std::set<unsigned> lost) {
        return [lost](unsigned back) { return lost.count(back) == 0; };
    };
    const std::vector<std::pair<unsigned, bool>> all = {{1, false}, {2, false}, {3, true}, {4, false}, {5, false}};
    auto p = picture(all, content);
    CHECK(!repair.repair(p, missing({})));  // it knows nothing yet
    repair.setHeaders(headers, Codec::Hevc);
    CHECK(repair.repair(p, missing({})) && p == picture(all, content));
    CHECK(repair.repair(p, missing({1, 2})));
    CHECK(p == picture({{3, true}, {4, false}, {5, false}}, content));
    CHECK(repair.repair(p, missing({1, 2, 4})) && p == picture({{3, true}, {5, false}}, content));
    CHECK(!repair.repair(p, missing({3})));  // the one it's built on

    repair.setHeaders(headers, Codec::H264);
    CHECK(!repair.repair(p, missing({})));
    repair.setHeaders(headers, Codec::Hevc);
    std::mt19937 random(6);
    for (int i = 0; i < 200000; ++i) {
        auto q = picture(all, content);
        for (int k = 0; k < 3; ++k) q[4 + random() % (q.size() - 4)] = static_cast<uint8_t>(random());
        q.resize(random() % (q.size() + 1));
        q.shrink_to_fit();
        repair.repair(q, missing({static_cast<unsigned>(random() % 6)}));
    }
}

// What the console is told about the line
static void fullLine() {
    LineWatch w;
    Clock::time_point t{};
    const auto report = [&](double trip, uint64_t lost, unsigned target = 15000) {
        w.update(trip, 100 - lost, lost, target, t += milliseconds(200));
        return w.lostToReport();
    };
    for (int i = 0; i < 10; ++i) CHECK(report(i % 2 ? 30 : 60, 0) == 0);  // it jitters
    CHECK(report(30, 5) == 5);                                             // the radio lost some
    CHECK(report(200, 0) == 0);                                            // late once
    report(200, 0);
    CHECK(w.full() && report(210, 0) == 10 && w.queue() == 170);  // packets queue up: slow down
    CHECK(report(210, 60) == 10);                                 // even if most of them get lost
    CHECK(report(210, 60, 2100) == 0);                            // that's as slow as it should get
    for (int i = 0; i < 3; ++i) report(32, 0);
    CHECK(!w.full() && report(32, 0) == 0);
    CHECK(report(32, 30, 2100) == 30 && report(32, 30, 2000) == 3);
    w.limit(5000);  // asked for less, on a line that's fine
    CHECK(report(32, 0, 9000) == 10 && report(32, 0, 5500) == 4 && report(32, 0, 5000) == 0);
    w.limit(0);
    CHECK(report(32, 0, 9000) == 0);
    w.keepLossesQuiet(true);
    CHECK(report(32, 20, 1800) == 0);
    w.keepLossesQuiet(false);
    // On a longer way for good, that becomes the measure after a while
    for (int i = 0; i < 30; ++i) report(120, 0);
    CHECK(!w.full() && w.queue() == 0);
}

// A console that fits its pictures to what it allows itself. Sound and spare
// data stay the same, and what isn't out in time is left out.
struct Encoder {
    double target;
    unsigned came = 0, lost = 0;
    void second(double busy) {
        came = lost = 0;
        for (int i = 0; i < 30; ++i) {
            const double bits = busy * target / 30 * (0.8 + 0.4 * (i % 7) / 6) + 14;
            bits / target > 1. / 30 ? ++lost : ++came;
        }
    }
    void obey(unsigned limit) { target += limit && target > limit ? -0.05 * target : 15; }  // up only slowly
};

static void leastData() {
    // It comes down, and stays about where pictures begin to go missing
    Thrift t;
    Encoder e{2500};
    unsigned lost = 0;
    for (int i = 0; i < 300; ++i) {
        e.second(.5);
        lost += e.lost;
        t.update(e.came, e.lost, static_cast<unsigned>(e.target));
        e.obey(t.limit());
        CHECK(!t.stuck());
    }
    CHECK(lost < 300 * 30 / 25 && e.target < 1500 && e.target > 900 && t.enough() < 1700);
    // Things begin to move: it leaves the console alone, says when that isn't enough, and has learned
    int waited = 0;
    for (; waited < 30 && !t.stuck(); ++waited) {
        e.second(.75);
        t.update(e.came, e.lost, static_cast<unsigned>(e.target));
        e.obey(t.limit());
    }
    CHECK(waited >= 8 && waited < 14 && t.limit() == 0 && t.enough() > e.target);
    // The next session doesn't go where this one stumbled
    Thrift again(1600);
    Encoder f{1900};
    unsigned missed = 0;
    for (int i = 0; i < 170; ++i) {
        f.second(.5);
        missed += f.lost;
        again.update(f.came, f.lost, static_cast<unsigned>(f.target));
        f.obey(again.limit());
    }
    CHECK(missed == 0 && f.target > 1550 && f.target < 1900 && again.enough() == 1600);
    // What a radio loses now and then doesn't make it ask for more
    Thrift r;
    for (int i = 0; i < 60; ++i) r.update(i % 3 ? 30 : 29, i % 3 == 0, 2500);
    CHECK(!r.stuck() && r.enough() == 2500);
    r.update(0, 0, 3000);
    r.update(5, 0, 0);
}

int main() {
    controller();
    leastData();
    fullLine();
    protocol();
    lostPictures();
    return finish();
}
