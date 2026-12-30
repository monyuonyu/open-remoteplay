#pragma once
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>

#include "pad_sender.h"
#include "stream_cipher.h"
#include "video_assembler.h"

namespace rp {

struct AudioPacket {
    uint16_t frame = 0;
    bool haptics = false;
    unsigned current = 0, repeated = 0;  // Opus packets, and older ones sent again
    size_t packetSize = 0;
    const uint8_t* data = nullptr;
};

// The console's streaming protocol over UDP: a reliable channel for messages,
// much like SCTP, next to plain packets of video, audio and controller input.
// It does no input or output of its own: it's given packets and hands back
// packets to send, so it can be tested without a network.
class Takion {
public:
    enum class State { Idle, AskingInit, AskingCookie, Open, Failed };
    enum DataType : uint8_t { Protobuf = 0, Rumble = 7, PadInfo = 9, TriggerEffects = 11 };

    std::function<void(const uint8_t*, size_t)> send;
    std::function<void(uint8_t type, const uint8_t*, size_t)> onMessage;
    std::function<void(const VideoPacket&)> onVideo;
    std::function<void(const AudioPacket&)> onAudio;

    void open(Clock::time_point now);
    void receive(uint8_t* packet, size_t size, Clock::time_point now);
    void tick(Clock::time_point now);  // sends again what wasn't acknowledged
    Clock::time_point deadline() const;
    State state() const { return state_; }

    void secure(const Block& handshakeKey, const Secret& secret);
    void sendMessage(uint16_t channel, const Bytes& message, Clock::time_point now);
    void sendPad(const PadSender::Packet& packet);
    void reportQuality(uint64_t lost);  // tells the console how the packets since the last time did

    uint64_t packets() const { return packets_; }
    uint64_t packetsLost() const { return packetsLost_; }
    // How long the console's last answer took or, if that's longer, how long the
    // next one has been due, in ms. It grows as soon as packets queue up on the way.
    double roundTrip(Clock::time_point now) const;
    uint64_t rejected() const { return rejected_; }

private:
    struct Sent {
        Bytes packet;
        uint32_t sequence;
        Clock::time_point at, first;
        unsigned tries;
    };
    uint64_t reserve(size_t size);
    void sendControl(uint8_t type, uint8_t flags, const Bytes& body);
    Bytes control(uint8_t type, uint8_t flags, const Bytes& body);
    void sendHandshake(Clock::time_point now);
    bool verify(uint8_t* packet, size_t size);
    void receiveControl(const uint8_t* packet, size_t size, Clock::time_point now);
    void receiveData(const uint8_t* body, size_t size);
    void receiveMedia(uint8_t* packet, size_t size);
    uint64_t widen(uint32_t position) const;

    State state_ = State::Idle;
    uint32_t localTag_ = 0, remoteTag_ = 0;
    uint32_t nextOut_ = 0, nextIn_ = 0;
    Bytes cookie_;
    Clock::time_point handshakeSent_{};
    unsigned handshakeTries_ = 0;
    double roundTrip_ = 0;
    uint64_t reportedPackets_ = 0;
    std::deque<Sent> unacknowledged_;
    std::map<uint32_t, Bytes> early_;  // messages that arrived before their turn
    std::vector<Bytes> beforeSecure_;
    std::unique_ptr<StreamCipher> out_, in_;
    uint64_t outPosition_ = 0, inPosition_ = 0;
    uint64_t packets_ = 0, packetsLost_ = 0, rejected_ = 0;
    std::optional<uint16_t> highest_[2];  // of video and of audio
};

}  // namespace rp
