// Streams for a while and writes the video as it came: rp-capture ADDRESS
// SECONDS OUTPUT [h264|hevc] [height] [fps] [tap]. Reads the keys as two lines of
// standard input: the registration key and the session key, in hexadecimal. With DROP=N in
// the environment, one packet in N is thrown away; KBPS=N sets the bit rate to ask for,
// REST=1 leaves the console in rest mode, LEAST=1 asks for the least data, and EACH_SECOND=1 says how every second went.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <thread>

#include "rp/language.h"
#include "rp/session.h"
#include "text.h"

using namespace rp;

struct Capture : SessionListener {
    explicit Capture(const char* path) : out(path, std::ios::binary) {}
    std::ofstream out;
    std::atomic<bool> ended{false};
    std::atomic<uint64_t> audio{0};
    std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    bool quiet = std::getenv("EACH_SECOND") != nullptr;
    std::chrono::steady_clock::time_point lastFrame;
    std::atomic<unsigned> frames{0};
    std::atomic<uint64_t> bytes{0};
    std::atomic<double> gap{0}, gather{0};  // ms
    void say(const std::string& s) {
        const auto t = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
        std::fprintf(stderr, "%7.3f %s\n", t, s.c_str());
    }
    void write(const uint8_t* p, size_t n) { out.write(reinterpret_cast<const char*>(p), static_cast<std::streamsize>(n)); }
    void onVideoFormat(unsigned w, unsigned h, const Bytes& headers) override {
        say("映像 " + std::to_string(w) + "x" + std::to_string(h));
        write(headers.data(), headers.size());
    }
    bool onVideoFrame(const VideoFrame& f) override {
        const auto now = std::chrono::steady_clock::now();
        const auto ms = [](auto d) { return std::chrono::duration<double, std::milli>(d).count(); };
        if (frames++) gap = std::max(gap.load(), ms(now - lastFrame));
        lastFrame = now;
        bytes += f.size;
        gather = gather + ms(now - f.firstPacket);
        if (f.keyframe && !quiet) say("キーフレーム " + std::to_string(f.size) + " バイト");
        write(f.data, f.size);
        return true;
    }
    void onAudioFormat(const AudioFormat& f) override {
        say("音 " + std::to_string(f.channels) + "ch " + std::to_string(f.rate) + "Hz " + std::to_string(f.samplesPerPacket));
    }
    void onAudioPacket(const uint8_t* p, size_t) override { if (p) ++audio; }
    void onLog(const std::string& s) override { say(s); }
    void onEnded(Ending e, const std::string& detail) override {
        say(std::string(describe(e)) + (detail.empty() ? "" : "（" + detail + "）"));
        ended = true;
    }
};

// With PATHS=A,B in the environment, two UDP sockets that tools/psn_call.py has
// opened are the way to the console. The first line of input is then what PSN
// passed on, instead of the keys; "stream" is said when the second is needed,
// and the next line of input tells whether it's open.
struct OpenedPaths : PathOpener {
    int first = -1, second = -1;
    RemoteSecrets secret;
    std::optional<std::intptr_t> control() override { return first; }
    RemoteSecrets secrets() override { return secret; }
    std::optional<std::intptr_t> stream() override {
        std::cout << "stream" << std::endl;
        std::string answer;
        if (!std::getline(std::cin, answer) || answer != "open") return std::nullopt;
        return second;
    }
    void stop() override {}  // the tool gives up by itself
    bool read(const char* sockets, const std::string& line) {
        const auto all = text::parseHex(line);
        if (std::sscanf(sockets, "%d,%d", &first, &second) != 2 || !all || all->size() != 56) return false;
        auto at = all->begin();
        const auto take = [&](auto& to) {
            std::copy(at, at + static_cast<std::ptrdiff_t>(to.size()), to.begin());
            at += static_cast<std::ptrdiff_t>(to.size());
        };
        take(secret.account);
        take(secret.ours);
        take(secret.ours2);
        take(secret.theirs);
        return true;
    }
};

int main(int argc, char** argv) {
    rp::setLanguage(rp::Language::Japanese);  // a tool of our own
    std::string registKey, sessionKey;
    if (argc < 4 || !std::getline(std::cin, registKey)) return 2;
    Credentials c;
    std::shared_ptr<OpenedPaths> paths;
    if (const char* const sockets = std::getenv("PATHS")) {
        paths = std::make_shared<OpenedPaths>();
        if (!paths->read(sockets, registKey)) return 2;
    } else {
        if (!std::getline(std::cin, sessionKey)) return 2;
        const auto key = text::parseHex(sessionKey);
        c.registKey = registKey;
        if (!key || key->size() != c.sessionKey.size()) return 2;
        std::copy(key->begin(), key->end(), c.sessionKey.begin());
    }
    StreamSettings s;
    if (argc > 4 && std::string(argv[4]) == "hevc") s.codec = Codec::Hevc;
    if (argc > 5) s.height = static_cast<unsigned>(std::atoi(argv[5]));
    s.width = s.height * 16 / 9;
    if (s.height <= 720) s.bitrateKbps = 10000;
    if (argc > 6) s.fps = static_cast<unsigned>(std::atoi(argv[6]));

    if (const char* const rate = std::getenv("KBPS")) s.bitrateKbps = static_cast<unsigned>(std::atoi(rate));
    if (const char* const thrift = std::getenv("THRIFT")) {  // from that many kbit/s
        s.limit(StreamSettings::kLeastKbps);
        s.bitrateKbps = static_cast<unsigned>(std::atoi(thrift));
        s.thrifty = true;
        if (const char* const enough = std::getenv("ENOUGH")) s.enoughKbps = static_cast<unsigned>(std::atoi(enough));
    }
    if (std::getenv("LEAST")) s.limit(StreamSettings::kLeastKbps);  // as the apps do it
    if (const char* const drop = std::getenv("DROP")) s.dropOneIn = static_cast<unsigned>(std::atoi(drop));

    Capture capture(argv[3]);
    Session session(argv[1], c, s, capture, paths);
    session.start();
    Statistics before;
    unsigned shown = 0;
    uint64_t bytes = 0;
    for (int i = 0; i < std::atoi(argv[2]) * 10 && !capture.ended; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        // LIMIT=N lowers the bit rate after five seconds.
        if (const char* const limit = std::getenv("LIMIT"); limit && i == 50) session.limit(static_cast<unsigned>(std::atoi(limit)));
        if (capture.quiet && i % 10 == 9) {
            const auto now = session.statistics();
            const unsigned n = capture.frames - shown;
            const uint64_t b = capture.bytes - bytes;
            char line[300];
            std::snprintf(line, sizeof line,
                          "%2u コマ %5.2f Mbps  組み立て %5.1f ms  間隔の最大 %4.0f ms  欠け %llu 飛ばし %llu キー %llu  往復 %.0f ms 列 %.0f 目標 %u",
                          n, double(b) * 8e-6, n ? capture.gather.exchange(0) / n : 0, capture.gap.exchange(0),
                          (unsigned long long)(now.lost - before.lost), (unsigned long long)(now.skipped - before.skipped),
                          (unsigned long long)(now.keyframes - before.keyframes), now.roundTripMs, now.queueMs, now.targetKbps);
            capture.say(line);
            shown += n;
            bytes += b;
            before = now;
        }
        // A tap on the down button halfway through, to see input arrive.
        if (argc > 7 && std::string(argv[7]) == "tap" && i == std::atoi(argv[2]) * 5) {
            PadState pad;
            pad.buttons = Down;
            capture.say("下を押す");
            session.setPad(pad);
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            session.setPad({});
        }
    }
    const auto t = session.statistics();
    if (std::getenv("REST")) session.restAtTheEnd();
    session.stop();
    std::fprintf(stderr,
                 "コマ %llu（キー %llu、復元 %llu、欠け %llu、飛ばし %llu） 映像 %.1f MB  音 %llu\n"
                 "パケット %llu（欠け %llu）  組み立て 平均 %.2f ms 最大 %.2f ms\n",
                 (unsigned long long)t.frames, (unsigned long long)t.keyframes, (unsigned long long)t.restored,
                 (unsigned long long)t.lost, (unsigned long long)t.skipped, double(t.videoBytes) / 1e6,
                 (unsigned long long)capture.audio, (unsigned long long)t.packets, (unsigned long long)t.packetsLost,
                 t.frames ? double(t.assemblyMicros) / double(t.frames) / 1000 : 0, double(t.assemblyMicrosMax) / 1000);
    const double all = double(t.bytes), seconds = std::atoi(argv[2]);
    const auto part = [&](const char* name, uint64_t bytes, uint64_t packets) {
        std::fprintf(stderr, "  %-14s %6.0f kbit/s %5.1f%%  %5.0f 個/秒\n", name, double(bytes) * 8 / 1000 / seconds,
                     100 * double(bytes) / all, double(packets) / seconds);
    };
    const auto packets = t.picturePackets + t.sparePackets + t.soundPackets + t.hapticPackets;
    const auto contents = t.pictureBytes + t.spareBytes + t.soundBytes + t.hapticBytes;
    std::fprintf(stderr, "受け取った量の内訳\n");
    part("映像", t.pictureBytes, t.picturePackets);
    part("予備データ", t.spareBytes, t.sparePackets);
    part("音", t.soundBytes, t.soundPackets);
    part("振動", t.hapticBytes, t.hapticPackets);
    part("見出しなど", t.bytes - contents, 0);
    part("合計", t.bytes, packets);
    return t.frames == 0;
}
