#include "rp/session.h"

#ifndef _WIN32
#include <pthread.h>
#endif

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <future>
#include <random>

#include "bytes.h"
#include "net.h"
#include "reach.h"
#include "reference.h"
#include "control_link.h"
#include "crypto.h"
#include "line_watch.h"
#include "takion.h"
#include "rp/language.h"
#include "text.h"
#include "thrift.h"

namespace rp {
namespace {

using std::chrono::milliseconds;
using std::chrono::seconds;

void nameThisThread(const char* name) {
#if defined(__linux__)
    ::pthread_setname_np(::pthread_self(), name);
#elif defined(__APPLE__)
    ::pthread_setname_np(name);
#else
    (void)name;
#endif
}

constexpr uint16_t kControlPort = 9295;
constexpr uint16_t kStreamPort = 9296;
constexpr uint32_t kInUse = 0x80108b10;
constexpr auto kSilence = seconds(5);  // without any packet the console is gone
// After a loss the console usually goes on from a picture that did arrive.
// Only if that takes too long is a keyframe asked for: it's large.
constexpr auto kKeyframePatience = milliseconds(100);
constexpr auto kKeyframeRetry = milliseconds(300);
// A whole picture takes a narrow stream longer, and asking again while it's on
// its way would only bring another. But waiting costs more than it does: once
// pictures built on older ones haven't come right away, they mostly don't.
constexpr unsigned kNarrowKbps = 4000;
constexpr auto kKeyframePatienceNarrow = milliseconds(170), kKeyframeRetryNarrow = milliseconds(500);
constexpr auto kKeyframeFull = milliseconds(300);  // more, while the line is full
constexpr size_t kPicturesKept = 16;

enum ControlMessage : uint16_t {
    PinRequest = 0x04, SwitchToStream = 0x0d, SwitchedToStream = 0x34, EnableController = 0x13, ControllerDetails = 0x11, SessionId = 0x33,
    Microphone = 0x36, SleepConsole = 0x50, HeartbeatRequest = 0xfe, HeartbeatReply = 0x1fe,
    DisplayDevices = 0x910,
};
enum StreamMessage : uint64_t {
    Big = 0, Bang = 1, Heartbeat = 3, CorruptFrames = 5, Disconnect = 8, StreamInfo = 13,
    StreamInfoAck = 14, Quality = 16, ControllerConnection = 21, KeyframeRequest = 25,
};

Bytes bytesOf(std::string_view s) { return {s.begin(), s.end()}; }

std::string launchSpec(const StreamSettings& s, const Block& handshakeKey) {
    char stream[256];
    std::snprintf(stream, sizeof stream,
                  R"("streamResolutions":[{"resolution":{"width":%u,"height":%u},"maxFps":%u,"score":10}],)"
                  R"("network":{"bwKbpsSent":%u,"bwLoss":0.001000,"mtu":%u,"rtt":1,"ports":[53,2053]},)",
                  s.width, s.height, s.fps, s.bitrateKbps, s.packetSize);
    return std::string(R"({"sessionId":"sessionId4321",)") + stream +
           R"("slotId":1,"appSpecification":{"minFps":30,"minBandwidth":0,"extTitleId":"ps3",)"
           R"("version":1,"timeLimit":1,"startTimeout":100,"afkTimeout":100,"afkTimeoutDisconnect":100},)"
           R"("konan":{"ps3AccessToken":"accessToken","ps3RefreshToken":"refreshToken"},)"
           R"("requestGameSpecification":{"model":"bravia_tv","platform":"android",)"
           R"("audioChannels":"5.1","language":"sp","acceptButton":"X",)"
           R"("connectedControllers":["xinput","ds3","ds4"],"yuvCoefficient":"bt601",)"
           R"("videoEncoderProfile":"hw4.1","audioEncoderProfile":"audio1","adaptiveStreamMode":"resize"},)"
           R"("userProfile":{"onlineId":"psnId","npId":"npId","region":"US","languagesUsed":["en","jp"]},)"
           R"("videoCodec":")" + (s.codec == Codec::Hevc ? "hevc" : "avc") +
           R"(","dynamicRange":"SDR","handshakeKey":")" +
           text::toBase64(handshakeKey.data(), handshakeKey.size()) + "\"}";
}

// Whether decoding can start at this frame.
bool isKeyframe(const Bytes& data, Codec codec) {
    for (size_t i = 0; i + 3 < data.size(); ++i) {
        if (data[i] != 0 || data[i + 1] != 0 || data[i + 2] != 1) continue;
        const uint8_t header = data[i + 3];
        const int type = codec == Codec::H264 ? header & 31 : header >> 1 & 63;
        if (codec == Codec::H264 ? type == 5 : type >= 16 && type <= 21) return true;
        if (codec == Codec::H264 ? type == 1 : type < 16) return false;
    }
    return false;
}

}  // namespace

const char* describe(Ending e) {
    switch (e) {
        case Ending::Stopped: return say("Ended", "終了しました");
        case Ending::Unreachable: return say("Can't connect to the PS5", "PS5 につながりません");
        case Ending::Refused: return say("The PS5 refused. Set it up again",
                                          "PS5 に断られました。登録し直してください");
        case Ending::InUse: return say("Another device is using Remote Play", "別の機器がリモートプレイ中です");
        case Ending::NeedsPin: return say("The user on the PS5 has a passcode",
                                          "PS5 のユーザーにパスコードが設定されています");
        case Ending::Failed: return say("The connection to the PS5 couldn't be started",
                                          "PS5 との接続を始められませんでした");
        case Ending::ConsoleEnded: return say("The PS5 ended the connection", "PS5 が接続を終えました");
        case Ending::Lost: return say("The connection to the PS5 was lost", "PS5 との通信が切れました");
    }
    return "";
}

class Session::Loop {
public:
    Loop(std::string address, Credentials credentials, StreamSettings settings,
         SessionListener& listener, std::shared_ptr<PathOpener> paths)
        : paths_(std::move(paths)), address_(std::move(address)), credentials_(std::move(credentials)), settings_(settings),
          listener_(listener), cipher_(Block{}, Block{}) {}

    void run() {
        try {
            if (openControl() && openStream()) stream();
        } catch (const std::exception& e) {
            end(Ending::Failed, e.what());
        }
        if (takion_.state() == Takion::State::Open)
            sendMessage(pb::Writer().number(1, Disconnect).message(
                10, pb::Writer().bytes(1, "Client Disconnecting")));
        listener_.onEnded(ending_, detail_);
        {
            const std::lock_guard lock(mutex_);
            over_ = true;
        }
        hasEnded_.notify_all();
    }

    void stop() {
        stop_.set();
        if (paths_) paths_->stop();
    }
    void setPad(const PadState& pad) {
        {
            const std::lock_guard lock(mutex_);
            // Keep every step: a tap can begin and end between two looks.
            if (pads_.empty() || !(pads_.back() == pad)) pads_.push_back(pad);
        }
        wake_.set();
    }
    void waitForEnd(milliseconds time) {
        std::unique_lock lock(mutex_);
        hasEnded_.wait_for(lock, time, [this] { return over_; });
    }
    void ask(std::atomic<bool>& what) {
        what = true;
        wake_.set();
    }
    Statistics statistics() const {
        const std::lock_guard lock(mutex_);
        return shared_;
    }

    std::atomic<bool> wantKeyframe{false}, wantSleep{false};
    std::atomic<unsigned> limitKbps{0};

private:
    void log(const std::string& s) { listener_.onLog(s); }
    bool end(Ending e, std::string detail = {}) {
        // Being told to stop makes whatever was going on fail.
        if (stop_.isSet()) e = Ending::Stopped;
        if (!ended_) {
            ended_ = true;
            ending_ = e;
            detail_ = std::move(detail);
        }
        return false;
    }

    // --- The control connection, over TCP or a path of its own ------------

    // The path is opened by another thread, while this one keeps up with the console.
    std::unique_ptr<net::Socket> openPath(std::optional<std::intptr_t> (PathOpener::*which)()) {
        auto opened = std::async(std::launch::async, [this, which] {
            auto path = (paths_.get()->*which)();
            wake_.set();
            return path;
        });
        const auto ready = [&] { return opened.wait_for(seconds(0)) == std::future_status::ready; };
        pump(Clock::now() + seconds(60), ready);
        if (!ready()) paths_->stop();
        const auto path = opened.get();
        std::unique_ptr<net::Socket> socket;
        if (path) socket = std::make_unique<net::Socket>(static_cast<net::Handle>(*path), stop_);
        else end(Ending::Unreachable, "no path");
        return ended_ ? nullptr : std::move(socket);
    }

    std::optional<std::string> requestOverPath(const std::string& text, std::string& rest) {
        std::string reply;
        link_.send = [this](const uint8_t* p, size_t n) { net::send(control_->handle(), p, n); };
        link_.onResponse = [&](const uint8_t* p, size_t n) { reply.assign(reinterpret_cast<const char*>(p), n); };
        link_.onMessage = [this](const uint8_t* p, size_t n) {
            controlIn_.insert(controlIn_.end(), p, p + n);
            readControl();
        };
        link_.onOdd = [this](const uint8_t* p, size_t n) {
            log("unknown packet on the control path: " + std::to_string(n) + " bytes " + text::toHex(std::string(p, p + std::min<size_t>(n, 12))));
        };
        std::random_device random;
        link_.open(random(), static_cast<uint16_t>(0x1ff + random() % 0x5e00), Clock::now());
        const auto until = Clock::now() + seconds(8);
        if (pump(until, [&] { return link_.state() == ControlLink::State::Open; })) {
            link_.request(text, Clock::now());
            pump(until, [&] { return !reply.empty(); });
        }
        link_.onResponse = [](const uint8_t*, size_t) {};
        const auto header = reply.find("\r\n\r\n");
        if (header == std::string::npos) return std::nullopt;
        rest = reply.substr(header + 4);
        reply.resize(header + 4);
        return reply;
    }

    std::optional<std::string> request(std::unique_ptr<net::Socket>& socket, const std::string& path,
                                       const std::string& fields, std::string& rest) {
        const auto to = net::parseAddress(address_, kControlPort);
        const auto deadline = Clock::now() + seconds(5);
        // Between one connection and the next, the console can refuse for a moment.
        const auto connect = [&] {
            for (int i = 0; to && i < 20; ++i) {
                socket = std::make_unique<net::Socket>(SOCK_STREAM, &stop_);
                if (socket->connect(*to, deadline)) return true;
                net::Poll p{stop_.handle(), POLLIN, 0};
                if (net::poll(&p, 1, 100) != 0) break;
            }
            return false;
        };
        const auto text = "GET " + path + " HTTP/1.1\r\nHost: " + address_ + ":9295\r\n" +
                          "User-Agent: remoteplay Windows\r\n" + fields +
                          "Content-Length: 0\r\n\r\n";
        if (!paths_ && (!connect() || !socket->sendAll(text.data(), text.size(), deadline))) {
            end(Ending::Unreachable, path);
            return std::nullopt;
        }
        auto reply = paths_ ? requestOverPath(text, rest) : socket->readHeader(rest, deadline);
        if (!reply) {
            end(Ending::Unreachable, path + " no reply");
            return std::nullopt;
        }
        if (const auto status = text::parseHttp(*reply); !status || *status != 200) {
            uint32_t reason = 0;
            text::eachField(*reply, [&](auto key, auto value) {
                if (key == "RP-Application-Reason") text::parseWhole(value, reason, 16);
            });
            char detail[64];
            std::snprintf(detail, sizeof detail, "HTTP %d, %08x", status.value_or(0), reason);
            end(reason == kInUse ? Ending::InUse : Ending::Refused, detail);
            return std::nullopt;
        }
        return reply;
    }

    std::string seal(const Bytes& data) {
        return text::toBase64(cipher_.encrypt(sentCount_++, data.data(), data.size()));
    }

    // The same path is used again for what comes next, from the start.
    void finishRequest() {
        link_.finish(Clock::now());
        pump(Clock::now() + seconds(3), [&] { return link_.state() == ControlLink::State::Finished; });
    }

    // What registering at home gave us isn't accepted here.
    bool registerOverPath() {
        const auto asked = buildRegisterRequest(paths_->secrets());
        std::string head = "POST /sie/ps5/rp/sess/rgst HTTP/1.1\r\n HTTP/1.1\r\nHOST: " + address_ +
                           "\r\nUser-Agent: remoteplay Windows\r\nConnection: close\r\nContent-Length: " +
                           std::to_string(asked.body.size()) + "\r\nRP-Version: 1.0\r\n\r\n";
        std::string body;
        const auto reply = requestOverPath(head.append(asked.body.begin(), asked.body.end()), body);
        if (!reply) return end(Ending::Unreachable, "no answer to registering");
        if (text::parseHttp(*reply) != 200) return end(Ending::Refused, "registering: " + reply->substr(0, reply->find('\r')));
        const auto plain = asked.cipher.decrypt(0, reinterpret_cast<const uint8_t*>(body.data()), body.size());
        auto c = parseCredentials({reinterpret_cast<const char*>(plain.data()), plain.size()});
        if (!c) return end(Ending::Failed, "registering: unreadable answer of " + std::to_string(body.size()) + " bytes");
        credentials_ = std::move(*c);
        log("registered over the path");
        finishRequest();
        return !ended_;
    }

    bool openControl() {
        if (paths_ && (!(control_ = openPath(&PathOpener::control)) || !registerOverPath())) return false;
        std::string rest;
        Block nonce{};
        {
            std::unique_ptr<net::Socket> socket;
            const auto reply = request(socket, "/sie/ps5/rp/sess/init",
                                       "Connection: close\r\nRP-Registkey: " +
                                           text::toHex(credentials_.registKey) +
                                           "\r\nRp-Version: 1.0\r\n",
                                       rest);
            if (!reply) return false;
            bool found = false;
            text::eachField(*reply, [&](auto key, auto value) {
                if (key != "RP-Nonce") return;
                const auto b = text::parseBase64(value);
                found = b && b->size() == nonce.size();
                if (found) std::copy(b->begin(), b->end(), nonce.begin());
            });
            if (!found) return end(Ending::Failed, "no nonce");
        }
        if (paths_) finishRequest();
        cipher_ = Cipher::forSession(nonce, credentials_.sessionKey);

        auto auth = bytesOf(credentials_.registKey);
        auth.resize(16);
        Bytes device = {0x00, 0x18, 0x00, 0x00, 0x00, 0x07, 0x00, 0x40, 0x00, 0x80};
        const auto random = randomBlock();
        device.insert(device.end(), random.begin(), random.end());
        device.resize(32);
        auto system = bytesOf("Win10.0.0");
        system.push_back(0);
        // Each is encrypted with the next number, so the order matters.
        const auto auth64 = seal(auth), device64 = seal(device), system64 = seal(system);
        const auto bitrate64 = seal(Bytes(4));
        const auto type64 = seal({static_cast<uint8_t>(settings_.codec == Codec::Hevc ? 2 : 1), 0, 0, 0});

        const auto reply = request(
            control_, "/sie/ps5/rp/sess/ctrl",
            "Connection: keep-alive\r\nRP-Auth: " + auth64 + "\r\nRP-Version: 1.0\r\nRP-Did: " +
                device64 + "\r\nRP-ControllerType: 3\r\nRP-ClientType: 11\r\nRP-OSType: " + system64 +
                "\r\nRP-ConPath: 1\r\nRP-PadProcNo: 3\r\nRP-StartBitrate: " + bitrate64 +
                "\r\nRP-StreamingType: " + type64 + "\r\n",
            rest);
        if (!reply) return false;
        text::eachField(*reply, [&](auto key, auto) {
            if (key == "RP-Server-Type") receivedCount_ = 1;  // it's the first encrypted thing
        });
        controlIn_.assign(rest.begin(), rest.end());
        log("control connection is up");
        // The console offers the second path right away, and its session ID may
        // only come once that's open.
        readControl();
        if (paths_ && !(udp_ = openPath(&PathOpener::stream))) return false;
        // Without a session ID from the console, one of our own does as well.
        pump(Clock::now() + seconds(10), [&] { return !sessionId_.empty(); });
        if (ended_) return false;
        if (sessionId_.empty()) {
            log("no session ID came; making one up");
            sessionId_ = "0123456789" + text::toHex(std::string(random.begin(), random.end()));
            announceController();
        }
        return true;
    }

    void sendControl(uint16_t type, const Bytes& body) {
        Bytes p(8);
        put32(&p[0], static_cast<uint32_t>(body.size()));
        put16(&p[4], type);
        if (!body.empty()) {
            const auto sealed = cipher_.encrypt(sentCount_++, body.data(), body.size());
            p.insert(p.end(), sealed.begin(), sealed.end());
        }
        if (paths_) link_.sendMessage(p, Clock::now());
        else if (!control_->sendAll(p.data(), p.size(), Clock::now() + seconds(1)))
            end(Ending::Lost, "control");
    }

    void announceController() {
        // As a DualSense: PS5 games don't accept anything else.
        sendControl(EnableController, {0x00, 0x40, 0x00});
        sendControl(ControllerDetails, {0xa0, 0xab, 0x51, 0xbd, 0xd1, 0x7e, 0x00, 0x00, 0xff, 0xff,
                                        0xff, 0xff, 0xff, 0x00, 0x00, 0x00});
        sendControl(Microphone, {0, 1, 1, 89});
        sendControl(DisplayDevices, {0, 0, 0, 0});
    }

    void receiveControl() {
        uint8_t buffer[4096];
        for (;;) {
            const auto n = net::receive(control_->handle(), buffer, sizeof buffer);
            if (n > 0 && paths_) {
                link_.receive(buffer, static_cast<size_t>(n), Clock::now());
                continue;
            }
            if (n > 0) {
                controlIn_.insert(controlIn_.end(), buffer, buffer + n);
                continue;
            }
            const int e = net::lastError();
            if (n < 0 && net::interrupted(e)) continue;
            if (paths_) break;  // it can only be missing
            if (n == 0 || !net::wouldBlock(e)) end(Ending::ConsoleEnded, "control closed");
            break;
        }
        readControl();
    }

    void readControl() {
        while (controlIn_.size() >= 8) {
            const size_t size = get32(controlIn_.data());
            if (size > 65536) {
                end(Ending::Failed, "control message too long");
                return;
            }
            if (controlIn_.size() < 8 + size) return;
            const uint16_t type = get16(&controlIn_[4]);
            Bytes body;
            if (size > 0) body = cipher_.decrypt(receivedCount_++, &controlIn_[8], size);
            controlIn_.erase(controlIn_.begin(), controlIn_.begin() + 8 + static_cast<ptrdiff_t>(size));
            if (type == HeartbeatRequest) {
                sendControl(HeartbeatReply, {});
            } else if (type == SessionId && sessionId_.empty() && body.size() > 1) {
                const std::string id(body.begin() + 1, body.end());
                if (std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isalnum(c); }))
                    sessionId_ = id;
                if (!sessionId_.empty()) announceController();
            } else if (type == SwitchedToStream) {
                switched_ = true;
            } else if (type == PinRequest) {
                end(Ending::NeedsPin);
            }
        }
    }

    // --- The stream, over UDP ---------------------------------------------

    void sendMessage(const pb::Writer& message, uint16_t channel = 1) {
        takion_.sendMessage(channel, message.data(), Clock::now());
    }

    // Over a path of its own the console wants to hear when the stream begins.
    bool switchToStream() {
        Bytes p(24);
        put32(&p[0], 16);
        put16(&p[4], SwitchToStream);
        crypto::random(&p[8], 16);
        link_.sendMessage(p, Clock::now());
        return pump(Clock::now() + seconds(5), [&] { return switched_; }) || end(Ending::Failed, "no switch to the stream");
    }

    bool openStream() {
        if (paths_ ? !switchToStream() : !(udp_ = std::make_unique<net::Socket>(SOCK_DGRAM, &stop_))) return false;
        net::setOption(udp_->handle(), SO_RCVBUF, 1 << 20);  // a keyframe comes in one burst
        const auto to = net::parseAddress(address_, kStreamPort);
        if (!paths_ && !udp_->connect(*to, Clock::now() + seconds(1))) return end(Ending::Unreachable, "UDP");

        takion_.send = [this](const uint8_t* p, size_t n) { net::send(udp_->handle(), p, n); };
        takion_.onMessage = [this](uint8_t type, const uint8_t* p, size_t n) { onMessage(type, p, n); };
        takion_.onVideo = [this](const VideoPacket& p) {
            const bool spare = p.unit + p.parities >= p.units;
            (spare ? stats_.spareBytes : stats_.pictureBytes) += p.size;
            ++(spare ? stats_.sparePackets : stats_.picturePackets);
            assembler_.push(p, Clock::now());
        };
        takion_.onAudio = [this](const AudioPacket& p) {
            (p.haptics ? stats_.hapticBytes : stats_.soundBytes) += p.packetSize * (p.current + p.repeated);
            ++(p.haptics ? stats_.hapticPackets : stats_.soundPackets);
            onAudio(p);
        };
        assembler_.onFrame = [this](AssembledFrame&& f) { onFrame(std::move(f)); };
        assembler_.onLost = [this](uint16_t first, uint16_t last) { onLost(first, last); };

        takion_.open(Clock::now());
        if (!pump(Clock::now() + seconds(5), [&] { return takion_.state() == Takion::State::Open; }))
            return end(Ending::Failed, "stream handshake");

        handshakeKey_ = randomBlock();
        const auto spec = launchSpec(settings_, handshakeKey_);
        auto sealed = bytesOf(spec);
        sealed.push_back(0);
        // Encrypted by mixing it with the encryption of zeros, which isn't the
        // same as encrypting it, since each block depends on the ones before.
        const Bytes zeros(sealed.size());
        const auto stream = cipher_.encrypt(0, zeros.data(), zeros.size());
        for (size_t i = 0; i < sealed.size(); ++i) sealed[i] ^= stream[i];
        const auto& key = exchange_.publicKey();
        const auto signature = KeyExchange::sign(handshakeKey_, key.data(), key.size());
        const Bytes none(4);
        sendMessage(pb::Writer().number(1, Big).message(
            2, pb::Writer()
                   .number(1, 12)
                   .bytes(2, sessionId_)
                   .bytes(3, text::toBase64(sealed))
                   .bytes(4, none.data(), none.size())
                   .bytes(5, key.data(), key.size())
                   .bytes(6, signature.data(), signature.size())));
        if (!pump(Clock::now() + seconds(5), [&] { return secured_ && !profiles_.empty(); }))
            return end(Ending::Failed, secured_ ? "no stream info" : "no answer to our key");
        log("stream is up");
        listener_.onConnected();
        return true;
    }

    void onMessage(uint8_t type, const uint8_t* p, size_t size) {
        if (type == Takion::Rumble && size >= 3) return listener_.onRumble(p[1], p[2]);
        if (type != Takion::Protobuf) return;
        uint64_t kind = ~uint64_t{0};
        pb::Field body;
        if (!pb::read(p, size, [&](const pb::Field& f) {
                if (f.id == 1) kind = f.number;
                else if (f.data) body = f;
            }))
            return;
        if (kind == Bang) onBang(body);
        else if (kind == StreamInfo) onStreamInfo(body);
        else if (kind == Quality) {
            pb::read(body.data, body.size, [&](const pb::Field& f) {
                if (f.id == 1) stats_.targetKbps = static_cast<unsigned>(f.number / 1000);
            });
        } else if (kind == Disconnect) {
            std::string reason;
            pb::read(body.data, body.size, [&](const pb::Field& f) {
                if (f.id == 1 && f.data) reason.assign(f.data, f.data + f.size);
            });
            end(Ending::ConsoleEnded, reason);
        }
    }

    void onBang(const pb::Field& body) {
        if (secured_) return;
        Bytes key, signature;
        bool versionOk = false, keyOk = false;
        pb::read(body.data, body.size, [&](const pb::Field& f) {
            if (f.id == 3) keyOk = f.number;
            if (f.id == 4) versionOk = f.number;
            if (f.id == 8 && f.data) key.assign(f.data, f.data + f.size);
            if (f.id == 9 && f.data) signature.assign(f.data, f.data + f.size);
        });
        Secret secret;
        if (!versionOk || !keyOk) {
            end(Ending::Failed, "the console rejected the stream settings");
        } else if (!exchange_.finish(handshakeKey_, key, signature, secret)) {
            end(Ending::Failed, "the console's key is wrong");
        } else {
            secured_ = true;
            takion_.secure(handshakeKey_, secret);
        }
    }

    void onStreamInfo(const pb::Field& body) {
        std::vector<Profile> profiles;
        Bytes audio;
        pb::read(body.data, body.size, [&](const pb::Field& f) {
            if (f.id == 2 && f.data) audio.assign(f.data, f.data + f.size);
            if (f.id != 1 || !f.data) return;
            Profile profile;
            pb::read(f.data, f.size, [&](const pb::Field& r) {
                if (r.id == 1) profile.width = static_cast<unsigned>(r.number);
                if (r.id == 2) profile.height = static_cast<unsigned>(r.number);
                if (r.id == 3 && r.data) profile.headers.assign(r.data, r.data + r.size);
            });
            profiles.push_back(std::move(profile));
        });
        if (profiles.empty()) return;
        const bool first = profiles_.empty();
        profiles_ = std::move(profiles);
        profile_.reset();
        if (audio.size() >= 10)
            listener_.onAudioFormat({audio[0], get32(&audio[2]), get32(&audio[6])});
        sendMessage(pb::Writer().number(1, StreamInfoAck), 9);
        if (!first) return;
        sendMessage(pb::Writer().number(1, ControllerConnection).message(
            22, pb::Writer().number(2, 1).number(3, 6)));  // connected, a DualSense
        // What our microphone would sound like. The console expects to be told.
        Bytes microphone = {1, 16, 0, 0, 0xbb, 0x80, 0, 0, 1, 0xe0, 0, 0, 0, 1};
        sendMessage(pb::Writer().number(1, StreamInfo).message(
            15, pb::Writer().bytes(2, microphone.data(), microphone.size())));
    }

    void onFrame(AssembledFrame&& f) {
        if (f.profile >= profiles_.size()) return waitForKeyframe("a picture came before its description");
        if (profile_ != f.profile) {
            profile_ = f.profile;
            const auto& p = profiles_[f.profile];
            repair_.setHeaders(p.headers, settings_.codec);
            listener_.onVideoFormat(p.width, p.height, p.headers);
        }
        const bool key = isKeyframe(f.data, settings_.codec);
        const auto now = Clock::now();
        ++stats_.frames;
        stats_.restored += f.restored;
        stats_.keyframes += key;
        stats_.videoBytes += f.data.size();
        const auto took = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(now - f.firstPacket).count());
        stats_.assemblyMicros += took;
        stats_.assemblyMicrosMax = std::max(stats_.assemblyMicrosMax, took);
        if (key) {
            shown_.clear();
            damaged_ = false;
        } else if (damaged_) {
            const auto decoded = [&](unsigned back) {
                return std::find(shown_.begin(), shown_.end(),
                                 static_cast<uint16_t>(f.index - back)) != shown_.end();
            };
            if (!repair_.repair(f.data, decoded)) {
                ++stats_.skipped;
                return waitForKeyframe("a picture came without what it's built on");
            }
        }
        if (!listener_.onVideoFrame({f.data.data(), f.data.size(), key, f.firstPacket}))
            return reportDamage(f.index, f.index);
        frozen_ = false;
        shown_.push_back(f.index);
        if (shown_.size() > kPicturesKept) {
            shown_.pop_front();
            // Nothing refers any further back than this.
            if (distance(shown_.back(), shown_.front()) < static_cast<int>(kPicturesKept))
                damaged_ = false;
        }
    }

    void onLost(uint16_t first, uint16_t last) {
        stats_.lost += static_cast<uint64_t>(distance(last, first) + 1);
        reportDamage(first, last);
    }

    void reportDamage(uint16_t first, uint16_t last) {
        sendMessage(pb::Writer().number(1, CorruptFrames).message(
                        6, pb::Writer().number(1, first).number(2, last)), 2);
        damaged_ = true;
        if (!frozen_) nextKeyframeRequest_ = Clock::now() + (narrow() ? kKeyframePatienceNarrow : kKeyframePatience);
        frozen_ = true;
    }

    // For when nothing was known to be lost, as at the start: without this
    // everything would go on being built on a picture that never was here.
    void waitForKeyframe(const char* why) {
        damaged_ = true;
        if (frozen_) return;
        frozen_ = true;
        nextKeyframeRequest_ = Clock::now() + (shown_.empty() ? milliseconds(0) : kKeyframePatience);
        listener_.onLog(why);
    }

    bool narrow() const {
        return std::min(settings_.bitrateKbps, stats_.targetKbps ? stats_.targetKbps : settings_.bitrateKbps) < kNarrowKbps;
    }

    void askForKeyframe() {
        nextKeyframeRequest_ = Clock::now() + (narrow() ? kKeyframeRetryNarrow : kKeyframeRetry);
        sendMessage(pb::Writer().number(1, KeyframeRequest), 2);
    }

    void onAudio(const AudioPacket& p) {
        if (p.haptics) return;
        for (unsigned i = 0; i < p.repeated + p.current; ++i) {
            // Sent as the current ones and then the repeated older ones.
            const auto index = static_cast<uint16_t>(p.frame - p.repeated + i);
            const unsigned slot = i < p.repeated ? p.current + i : i - p.repeated;
            if (!nextAudio_) {
                if (i < p.repeated) continue;
                nextAudio_ = index;
            }
            const int ahead = distance(index, *nextAudio_);
            if (ahead < 0) continue;
            for (int k = 0; k < std::min(ahead, 5); ++k) listener_.onAudioPacket(nullptr, 0);
            listener_.onAudioPacket(p.data + slot * p.packetSize, p.packetSize);
            nextAudio_ = static_cast<uint16_t>(index + 1);
        }
    }

    // --- The loop -----------------------------------------------------------

    void stream() {
        streaming_ = true;
        if (!settings_.thrifty && !paths_ && settings_.bitrateKbps >= Reach::kLowest) reach_.emplace();
        nextHeartbeat_ = nextReport_ = lastHeard_ = Clock::now();
        pump(Clock::time_point::max(), [] { return false; });
        streaming_ = false;
    }

    void timers(Clock::time_point now) {
        if (paths_) {
            link_.tick(now);
            const auto state = link_.state();
            if (state == ControlLink::State::Failed) end(streaming_ ? Ending::Lost : Ending::Unreachable, "control");
            if (streaming_ && state == ControlLink::State::Finished) end(Ending::ConsoleEnded, "control");
        }
        takion_.tick(now);
        assembler_.tick(now);
        if (takion_.state() == Takion::State::Failed) end(Ending::Lost, "no acknowledgement");
        if (!streaming_) return;
        if (now >= nextHeartbeat_) {
            nextHeartbeat_ = now + milliseconds(200);  // its answers show how full the line is
            sendMessage(pb::Writer().number(1, Heartbeat));
        }
        if (now >= nextReport_) {
            nextReport_ = now + milliseconds(200);
            const auto came = takion_.packets(), lost = takion_.packetsLost();
            if (settings_.thrifty && now >= nextThrift_) {
                nextThrift_ = now + seconds(1);
                // What gets lost on a full line says nothing about the console's limit.
                if (!line_.full())
                    thrift_.update(static_cast<unsigned>(stats_.frames - cameBefore_),
                                   static_cast<unsigned>(stats_.lost - lostBefore_), stats_.targetKbps);
                cameBefore_ = stats_.frames;
                lostBefore_ = stats_.lost;
                stats_.enoughKbps = thrift_.enough();
                stats_.stuck = thrift_.stuck();
            }
            if (reach_ && now >= nextReach_) {
                nextReach_ = now + seconds(1);
                reach_->update(static_cast<unsigned>(stats_.frames - cameBefore_),
                               static_cast<unsigned>(stats_.lost - lostBefore_), stats_.targetKbps);
                cameBefore_ = stats_.frames;
                lostBefore_ = stats_.lost;
                stats_.nextKbps = reach_->next();
            }
            line_.keepLossesQuiet(settings_.thrifty);
            const unsigned asked = limitKbps, thrifty = settings_.thrifty ? thrift_.limit() : 0;
            line_.limit(asked && thrifty ? std::min(asked, thrifty) : std::max(asked, thrifty));
            line_.update(takion_.roundTrip(now), came - reported_, lost - std::min(lost, reportedLost_),
                         stats_.targetKbps, now);
            reported_ = came;
            reportedLost_ = lost;
            takion_.reportQuality(line_.lostToReport());
        }
        // On a full line a whole picture would only get lost like the rest.
        if (frozen_ && now >= nextKeyframeRequest_ && (!line_.full() || now >= nextKeyframeRequest_ + kKeyframeFull))
            askForKeyframe();
        if (now > lastHeard_ + kSilence) end(Ending::Lost, "silence");
        std::deque<PadState> pads;
        {
            const std::lock_guard lock(mutex_);
            pads.swap(pads_);
            stats_.packets = takion_.packets();
            stats_.packetsLost = takion_.packetsLost();
            stats_.roundTripMs = takion_.roundTrip(now);
            stats_.queueMs = line_.queue();
            shared_ = stats_;
        }
        for (const auto& p : pads) pad_.set(p);
        while (const auto p = pad_.next(now)) takion_.sendPad(*p);
        if (wantKeyframe.exchange(false)) {
            shown_.clear();
            damaged_ = frozen_ = true;
            askForKeyframe();
        }
        if (wantSleep.exchange(false)) sendControl(SleepConsole, {});
    }

    Clock::time_point deadline() const {
        auto due = std::min(takion_.deadline(), link_.deadline());
        if (const auto a = assembler_.deadline()) due = std::min(due, *a);
        if (!streaming_) return due;
        due = std::min({due, nextHeartbeat_, nextReport_, pad_.deadline()});
        if (frozen_) due = std::min(due, line_.full() ? nextKeyframeRequest_ + kKeyframeFull : nextKeyframeRequest_);
        return due;
    }

    // Handles everything that happens until `done` holds or the time is up.
    template <typename F>
    bool pump(Clock::time_point until, F done) {
        while (!ended_) {
            if (done()) return true;
            auto now = Clock::now();
            if (now >= until) return false;
            const auto due = std::min({until, deadline(), now + seconds(1)});
            const auto wait = std::chrono::ceil<milliseconds>(due - now).count();
            net::Poll p[4] = {{stop_.handle(), POLLIN, 0}, {wake_.handle(), POLLIN, 0},
                              {control_ ? control_->handle() : net::kNone, POLLIN, 0},
                              {udp_ ? udp_->handle() : net::kNone, POLLIN, 0}};
            net::poll(p, 4, static_cast<int>(std::max<int64_t>(wait, 0)));
            if (p[0].revents) return end(Ending::Stopped);
            if (p[1].revents) wake_.clear();
            if (p[3].revents) receiveStream();
            if (p[2].revents) receiveControl();
            timers(Clock::now());
        }
        return false;
    }

    void receiveStream() {
        // A limit, so that a flood can't keep the controller waiting.
        for (int i = 0; i < 64 && !ended_; ++i) {
            uint8_t packet[2048];
            const auto n = net::receive(udp_->handle(), packet, sizeof packet);
            if (n < 0) return;
            const auto now = Clock::now();
            lastHeard_ = now;
            stats_.bytes += static_cast<uint64_t>(n) + 28;  // with the headers of IP and UDP
            if (settings_.dropOneIn && streaming_ && random_() % settings_.dropOneIn == 0) continue;
            takion_.receive(packet, static_cast<size_t>(n), now);
        }
    }

    struct Profile {
        unsigned width = 0, height = 0;
        Bytes headers;
    };

    const std::shared_ptr<PathOpener> paths_;  // none at home
    ControlLink link_;
    const std::string address_;
    Credentials credentials_;
    const StreamSettings settings_;
    SessionListener& listener_;
    const net::Signal wake_, stop_;

    Cipher cipher_;
    uint64_t sentCount_ = 0, receivedCount_ = 0;
    std::unique_ptr<net::Socket> control_, udp_;
    Bytes controlIn_;
    std::string sessionId_;

    Takion takion_;
    KeyExchange exchange_;
    Block handshakeKey_{};
    bool secured_ = false, streaming_ = false, switched_ = false;
    std::vector<Profile> profiles_;
    std::optional<unsigned> profile_;
    VideoAssembler assembler_;
    PictureRepair repair_;
    std::deque<uint16_t> shown_;  // the latest pictures that were decoded
    bool damaged_ = true;         // some recent ones weren't, or there are none yet
    bool frozen_ = false;         // and nothing has been shown since
    Clock::time_point nextKeyframeRequest_{};
    std::optional<uint16_t> nextAudio_;
    PadSender pad_;
    LineWatch line_;
    Thrift thrift_{settings_.enoughKbps};
    std::optional<Reach> reach_;  // this or the one above
    uint64_t cameBefore_ = 0, lostBefore_ = 0;
    Clock::time_point nextThrift_{}, nextReach_{};
    uint64_t reported_ = 0, reportedLost_ = 0;
    Clock::time_point nextHeartbeat_{}, nextReport_{}, lastHeard_{};
    Statistics stats_;
    std::minstd_rand random_{1};

    bool ended_ = false;
    Ending ending_ = Ending::Stopped;
    std::string detail_;

    mutable std::mutex mutex_;
    std::condition_variable hasEnded_;
    bool over_ = false;
    std::deque<PadState> pads_;
    Statistics shared_;
};

Session::Session(std::string address, Credentials credentials, StreamSettings settings,
                 SessionListener& listener, std::shared_ptr<PathOpener> paths)
    : loop_(std::make_unique<Loop>(std::move(address), std::move(credentials), settings, listener,
                                   std::move(paths))) {}
Session::~Session() { stop(); }
void Session::start() {
    if (!thread_.joinable()) {
        thread_ = std::thread([this] {
            nameThisThread("rp-network");
            loop_->run();
        });
    }
}
void Session::stop() {
    if (rest_.exchange(false) && thread_.joinable()) {
        // It says goodbye once it's on its way. Nobody has to wait for one that doesn't.
        loop_->ask(loop_->wantSleep);
        loop_->waitForEnd(milliseconds(3000));
    }
    loop_->stop();
    if (thread_.joinable()) thread_.join();
}
void Session::setPad(const PadState& pad) { loop_->setPad(pad); }
void Session::requestKeyframe() { loop_->ask(loop_->wantKeyframe); }
void Session::limit(unsigned kbps) { loop_->limitKbps = kbps; }
Statistics Session::statistics() const { return loop_->statistics(); }

}  // namespace rp
