#pragma once
#include <deque>
#include <functional>
#include <string>

#include "bytes.h"
#include "video_assembler.h"

namespace rp {

// At home, the control connection is TCP. Over the internet there's only the
// UDP path that both sides opened towards each other, and on it the console
// speaks a small protocol of its own that takes the place of TCP: numbered
// packets, acknowledged and sent again. Like Takion, this does no input or
// output itself.
class ControlLink {
public:
    enum class State { Idle, AskingInit, AskingCookie, Open, Finished, Failed };

    std::function<void(const uint8_t*, size_t)> send;
    std::function<void(const uint8_t*, size_t)> onResponse;  // to a request: HTTP, as over TCP
    std::function<void(const uint8_t*, size_t)> onMessage;   // a control message with its header of 8 bytes

    std::function<void(const uint8_t*, size_t)> onOdd;       // what couldn't be made sense of

    // Starts over. `id` and `counter` are to be random.
    void open(uint32_t id, uint16_t counter, Clock::time_point now);
    void request(const std::string& text, Clock::time_point now);
    void sendMessage(const Bytes& message, Clock::time_point now);
    void finish(Clock::time_point now);  // after a request, when nothing more is wanted
    void receive(const uint8_t* packet, size_t size, Clock::time_point now);
    void tick(Clock::time_point now);
    Clock::time_point deadline() const;
    State state() const { return state_; }

private:
    struct Sent {
        Bytes packet;
        uint16_t next;  // what an acknowledgement of it says at least
        Clock::time_point at;
        unsigned tries;
        bool request;   // answered by data, not by an acknowledgement
    };
    void keep(Bytes packet, bool request, Clock::time_point now);
    void sendHello(uint16_t type, Clock::time_point now);
    void acknowledge();
    void acknowledged(uint16_t next);
    void receiveFrame(uint8_t kind, const uint8_t* body, size_t size, Clock::time_point now);
    void receiveData(const uint8_t* body, size_t size);

    State state_ = State::Idle;
    uint32_t id_ = 0;
    uint16_t counter_ = 0, theirs_ = 0;  // ours for the next packet; the next one expected
    bool requested_ = false;
    Bytes cookie_;
    std::deque<Sent> sent_;
    std::deque<uint16_t> seen_;  // the latest counters, to notice what comes twice
};

}  // namespace rp
