#include <algorithm>
#include <cstring>
#include <numeric>
#include <random>
#include <string>

#include "../src/bytes.h"
#include "../src/erasure.h"
#include "../src/reach.h"
#include "../src/stream_cipher.h"
#include "../src/text.h"
#include "../src/video_assembler.h"
#include "check.h"

using namespace rp;
using std::chrono::milliseconds;

struct StreamVector { int direction; uint64_t position; const char *data, *tag; };
static const StreamVector kStream[] = {
#include "stream_vectors.inc"
};
struct ErasureVector { size_t sources, parities; int seed; const char* parity; };
static const ErasureVector kErasure[] = {
#include "erasure_vectors.inc"
};

static void ciphers() {
    Block handshake;
    Secret secret;
    for (size_t i = 0; i < 16; ++i) handshake[i] = static_cast<uint8_t>(i * 7 + 1);
    for (size_t i = 0; i < 32; ++i) secret[i] = static_cast<uint8_t>(i * 13 + 5);
    StreamCipher out(StreamCipher::ToConsole, handshake, secret);
    StreamCipher in(StreamCipher::FromConsole, handshake, secret);
    for (const auto& v : kStream) {
        auto& c = v.direction == 2 ? out : in;
        Bytes data(50);
        std::iota(data.begin(), data.end(), uint8_t{0});
        const auto tag = c.sign(v.position, data.data(), data.size());
        CHECK(std::memcmp(tag.data(), text::parseHex(v.tag)->data(), 4) == 0);
        c.crypt(v.position, data.data(), data.size());
        CHECK(data == *text::parseHex(v.data));
    }
    // Any split of the data gives the same result
    Bytes whole(5000), pieces(5000);
    in.crypt(7, whole.data(), whole.size());
    for (size_t at = 0, n = 1; at < pieces.size(); at += n, n = n * 3 % 1201 + 1) {
        n = std::min(n, pieces.size() - at);
        in.crypt(7 + at, pieces.data() + at, n);
    }
    CHECK(whole == pieces);

    KeyExchange a, b;
    Secret sa, sb;
    const auto sign = [&](const KeyExchange& k) {
        const auto s = KeyExchange::sign(handshake, k.publicKey().data(), k.publicKey().size());
        return Bytes(s.begin(), s.end());
    };
    CHECK(a.finish(handshake, b.publicKey(), sign(b), sa) && b.finish(handshake, a.publicKey(), sign(a), sb));
    CHECK(sa == sb);
    auto bad = sign(b);
    bad[0] ^= 1;
    CHECK(!a.finish(handshake, b.publicKey(), bad, sa));
    CHECK(!a.finish(handshake, {}, {}, sa));
}

static void erasures() {
    std::mt19937 random(2);
    for (const auto& v : kErasure) {
        const size_t total = v.sources + v.parities;
        Bytes good(total * 16);
        for (size_t i = 0; i < v.sources * 16; ++i)
            good[i] = static_cast<uint8_t>(i * 37 + (i >> 4) * 11 + static_cast<size_t>(v.seed));
        const auto parity = *text::parseHex(v.parity);
        std::copy(parity.begin(), parity.end(), good.begin() + static_cast<ptrdiff_t>(v.sources * 16));
        for (int round = 0; round < 200; ++round) {
            std::vector<size_t> order(total);
            std::iota(order.begin(), order.end(), size_t{0});
            std::shuffle(order.begin(), order.end(), random);
            const size_t lost = random() % (v.parities + 2);
            std::vector<bool> present(total, true);
            auto units = good;
            size_t lostSources = 0;
            for (size_t i = 0; i < std::min(lost, total); ++i) {
                present[order[i]] = false;
                lostSources += order[i] < v.sources;
                std::fill_n(units.begin() + static_cast<ptrdiff_t>(order[i] * 16), 16, uint8_t{0xee});
            }
            const bool can = lost <= v.parities || lostSources == 0;
            CHECK(restore(units.data(), 16, 16, v.sources, v.parities, present) == can);
            if (can) CHECK(std::equal(units.begin(), units.begin() + static_cast<ptrdiff_t>(v.sources * 16), good.begin()));
        }
    }
}

struct Feed {
    VideoAssembler a;
    std::vector<uint16_t> frames;
    std::vector<std::pair<uint16_t, uint16_t>> lost;
    Clock::time_point t{};
    Feed() {
        a.onFrame = [this](AssembledFrame&& f) {
            frames.push_back(f.index);
            CHECK(f.data.size() == 3 * 98 && std::all_of(f.data.begin(), f.data.end(),
                  [&](uint8_t b) { return b == static_cast<uint8_t>(f.index); }));
        };
        a.onLost = [this](uint16_t x, uint16_t y) { lost.push_back({x, y}); };
    }
    // Three data units of 98 bytes; without parity unless asked
    void unit(uint16_t frame, unsigned i, unsigned parities = 0) {
        Bytes d(100, static_cast<uint8_t>(frame));
        d[0] = d[1] = 0;
        a.push({frame, i, 3 + parities, parities, 0, d.data(), d.size()}, t);
    }
    void whole(uint16_t frame) { for (unsigned i = 0; i < 3; ++i) unit(frame, i); }
};

static void assembling() {
    {   // The first keyframe of a fast stream has more units than can be repaired
        VideoAssembler a;
        size_t got = 0, lost = 0;
        a.onFrame = [&](AssembledFrame&& f) { got = f.data.size(); };
        a.onLost = [&](uint16_t, uint16_t) { ++lost; };
        const Bytes d(1200);
        const auto send = [&](uint16_t frame, unsigned units, unsigned missing) {
            for (unsigned i = 0; i < units; ++i)
                if (i != missing) a.push({frame, i, units, 30, 0, d.data(), d.size()}, Clock::time_point{});
        };
        send(0, 430, 430);
        CHECK(got == 400 * 1198 && lost == 0);
        send(1, 430, 5);
        a.push({2, 0, 1, 0, 0, d.data(), d.size()}, Clock::time_point{});
        a.push({3, 0, 1, 0, 0, d.data(), d.size()}, Clock::time_point{} + milliseconds(20));
        CHECK(lost == 1);
    }
    {   // In order, and across the wrap of the index
        Feed f;
        for (int i = 65533; i < 65540; ++i) f.whole(static_cast<uint16_t>(i));
        CHECK(f.frames.size() == 7 && f.frames.back() == 3 && f.lost.empty());
    }
    {   // Mixed up between frames: nothing is lost, and the order is kept
        Feed f;
        f.unit(1, 0); f.unit(2, 2); f.unit(1, 2); f.unit(2, 0); f.unit(2, 1);
        CHECK(f.frames.empty());
        f.unit(1, 1);
        CHECK((f.frames == std::vector<uint16_t>{1, 2}) && f.lost.empty());
    }
    {   // A packet that never comes
        Feed f;
        f.unit(1, 0); f.unit(1, 1);
        CHECK(!f.a.deadline());
        f.whole(2);
        CHECK(f.frames.empty() && f.a.deadline());
        f.t += milliseconds(9);
        f.a.tick(f.t);
        CHECK((f.frames == std::vector<uint16_t>{2}) && f.lost.size() == 1 && f.lost[0].first == 1 && f.lost[0].second == 1);
        f.unit(1, 2);
        CHECK(f.frames.size() == 1 && !f.a.deadline());
    }
    {   // Whole frames that never come
        Feed f;
        f.whole(1); f.whole(4);
        f.t += milliseconds(9);
        f.a.tick(f.t);
        CHECK((f.frames == std::vector<uint16_t>{1, 4}) && f.lost.size() == 1 && f.lost[0].first == 2 && f.lost[0].second == 3);
    }
    {   // Duplicates
        Feed f;
        f.unit(1, 0); f.unit(1, 0); f.unit(1, 1);
        CHECK(f.frames.empty());
    }
    {   // Nonsense must never crash
        std::mt19937 random(3);
        VideoAssembler a;
        for (int i = 0; i < 300000; ++i) {
            Bytes d(random() % 1600);
            for (size_t k = 0; k < std::min<size_t>(d.size(), 4); ++k) d[k] = static_cast<uint8_t>(random());
            a.push({static_cast<uint16_t>(random() % 40), static_cast<unsigned>(random() % 20),
                    static_cast<unsigned>(random() % 20), static_cast<unsigned>(random() % 20), 0, d.data(), d.size()},
                   Clock::time_point{} + milliseconds(i));
        }
    }
}

static void reaching() {
    const auto after = [](Reach& r, unsigned lost, unsigned used, unsigned target) {
        for (int s = 0; s < 60; ++s) r.update(60, s < static_cast<int>(lost) ? 1 : 0, used, target);
        return r.next();
    };
    Reach good(100000);
    CHECK(after(good, 1, 3000, 97000) == 100000);   // hardly any data: it could be anything
    CHECK(after(good, 1, 20000, 60000) == 100000);  // the console had to come down
    CHECK(after(good, 10, 20000, 97000) == 100000); // neither good nor bad
    CHECK(after(good, 1, 20000, 97000) == 150000);
    CHECK(after(good, 1, 20000, 97000) == 150000);  // one step for each session
    CHECK(after(good, 30, 20000, 97000) == 66666);
    CHECK(after(good, 0, 20000, 97000) == 66666);   // bad once is bad enough
    Reach high(225000), low(30000);
    CHECK(after(high, 0, 20000, 218000) == Reach::kHighest);
    CHECK(after(low, 60, 20000, 20000) == Reach::kLowest);
}

static void messages() {
    pb::Writer inner;
    inner.number(1, 300).bytes(2, "ab");
    const auto m = pb::Writer().number(1, 13).message(15, inner).data();
    unsigned seen = 0;
    CHECK(pb::read(m.data(), m.size(), [&](const pb::Field& f) {
        if (f.id == 1 && f.number == 13) ++seen;
        if (f.id == 15)
            CHECK(pb::read(f.data, f.size, [&](const pb::Field& g) {
                if (g.id == 1 && g.number == 300) ++seen;
                if (g.id == 2 && g.size == 2 && g.data[1] == 'b') ++seen;
            }));
    }));
    CHECK(seen == 3);
    std::mt19937 random(4);
    for (int i = 0; i < 200000; ++i) {
        auto s = m;
        s[random() % s.size()] = static_cast<uint8_t>(random());
        s.resize(random() % (s.size() + 1));
        const Bytes exact(s.begin(), s.end());
        pb::read(exact.data(), exact.size(), [](const pb::Field& f) { if (f.size) CHECK(f.data); });
    }
}

int main() {
    ciphers();
    erasures();
    assembling();
    reaching();
    messages();
    return finish();
}
