// Streams for a while and writes the video as it came: rp-capture ADDRESS
// SECONDS OUTPUT [h264|hevc] [height] [fps] [tap]. Reads the keys as two lines of
// standard input: the registration key and the session key, in hexadecimal. With DROP=N in
// the environment, one packet in N is thrown away; KBPS=N sets the bit rate to ask for.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <thread>

#include "rp/session.h"
#include "text.h"

using namespace rp;

struct Capture : SessionListener {
    explicit Capture(const char* path) : out(path, std::ios::binary) {}
    std::ofstream out;
    std::atomic<bool> ended{false};
    std::atomic<uint64_t> audio{0};
    std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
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
        if (f.keyframe) say("キーフレーム " + std::to_string(f.size) + " バイト");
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

int main(int argc, char** argv) {
    std::string registKey, sessionKey;
    if (argc < 4 || !std::getline(std::cin, registKey) || !std::getline(std::cin, sessionKey)) return 2;
    const auto key = text::parseHex(sessionKey);
    Credentials c;
    c.registKey = registKey;
    if (!key || key->size() != c.sessionKey.size()) return 2;
    std::copy(key->begin(), key->end(), c.sessionKey.begin());
    StreamSettings s;
    if (argc > 4 && std::string(argv[4]) == "hevc") s.codec = Codec::Hevc;
    if (argc > 5) s.height = static_cast<unsigned>(std::atoi(argv[5]));
    s.width = s.height * 16 / 9;
    if (s.height <= 720) s.bitrateKbps = 10000;
    if (argc > 6) s.fps = static_cast<unsigned>(std::atoi(argv[6]));

    if (const char* const rate = std::getenv("KBPS")) s.bitrateKbps = static_cast<unsigned>(std::atoi(rate));
    if (const char* const drop = std::getenv("DROP")) s.dropOneIn = static_cast<unsigned>(std::atoi(drop));

    Capture capture(argv[3]);
    Session session(argv[1], c, s, capture);
    session.start();
    for (int i = 0; i < std::atoi(argv[2]) * 10 && !capture.ended; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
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
    session.stop();
    std::fprintf(stderr,
                 "コマ %llu（キー %llu、復元 %llu、欠け %llu、飛ばし %llu） 映像 %.1f MB  音 %llu\n"
                 "パケット %llu（欠け %llu）  組み立て 平均 %.2f ms 最大 %.2f ms\n",
                 (unsigned long long)t.frames, (unsigned long long)t.keyframes, (unsigned long long)t.restored,
                 (unsigned long long)t.lost, (unsigned long long)t.skipped, double(t.videoBytes) / 1e6,
                 (unsigned long long)capture.audio, (unsigned long long)t.packets, (unsigned long long)t.packetsLost,
                 t.frames ? double(t.assemblyMicros) / double(t.frames) / 1000 : 0, double(t.assemblyMicrosMax) / 1000);
    return t.frames == 0;
}
