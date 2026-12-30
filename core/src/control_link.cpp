#include "control_link.h"

#include <algorithm>
#include <cstring>

namespace rp {
namespace {

using std::chrono::milliseconds;

enum FrameType : uint16_t {
    Init = 0x8030, Cookie = 0x9030, Request = 0x2030, Data = 0x0230, Ack = 0x2430,
};
// The console's answers are told apart by the first byte of their type.
enum Kind : uint8_t {
    InitAnswer = 0xd0, CookieAnswer = 0xa0, DataPlain = 0x02, DataLong = 0x12, AckOnly = 0x24,
    DataShort = 0x26, DataOther = 0x36, Finish = 0xc0,
};
constexpr uint32_t kMagic = 0x244f244f;
constexpr size_t kHeader = 8;
constexpr auto kResend = milliseconds(400);
constexpr unsigned kMaxTries = 25, kMaxHelloTries = 8;
constexpr size_t kRemembered = 64;

Bytes frame(uint16_t type, const Bytes& body) {
    Bytes f(kHeader + body.size());
    put16(&f[0], 0xc000 | static_cast<uint32_t>(f.size()));
    put32(&f[2], kMagic);
    put16(&f[6], type);
    std::copy(body.begin(), body.end(), f.begin() + kHeader);
    return f;
}

}  // namespace

void ControlLink::open(uint32_t id, uint16_t counter, Clock::time_point now) {
    id_ = id;
    counter_ = counter;
    theirs_ = 0;
    requested_ = false;
    cookie_.clear();
    sent_.clear();
    seen_.clear();
    state_ = State::AskingInit;
    sendHello(Init, now);
}

void ControlLink::keep(Bytes packet, bool request, Clock::time_point now) {
    send(packet.data(), packet.size());
    sent_.push_back({std::move(packet), counter_, now, 1, request});
}

void ControlLink::sendHello(uint16_t type, Clock::time_point now) {
    Bytes body = {0, 0, 0x0b, 1, 1, 0, 1, 0, 0, 0, 0, 0, 5, 0x82};
    put16(&body[0], counter_++);
    put32(&body[8], id_);
    if (type == Cookie) body.insert(body.end(), cookie_.begin(), cookie_.end());
    keep(frame(type, body), true, now);
}

void ControlLink::request(const std::string& text, Clock::time_point now) {
    if (state_ != State::Open) return;
    Bytes numbers(4), body(2);
    put16(&numbers[0], counter_);
    put16(&numbers[2], theirs_);
    put16(&body[0], counter_++);
    body.insert(body.end(), text.begin(), text.end());
    auto packet = frame(Request, numbers);
    const auto inner = frame(Data, body);
    packet.insert(packet.end(), inner.begin(), inner.end());
    requested_ = true;
    keep(std::move(packet), true, now);
}

void ControlLink::sendMessage(const Bytes& message, Clock::time_point now) {
    if (state_ != State::Open) return;
    Bytes body(2);
    put16(&body[0], counter_++);
    body.insert(body.end(), message.begin(), message.end());
    keep(frame(Data, body), false, now);
}

void ControlLink::finish(Clock::time_point now) {
    if (state_ != State::Open) return;
    // An acknowledgement that's repeated until the console ends this, too.
    Bytes body = {0, 0, 0, 0, 0, 0x92};
    put16(&body[0], counter_);
    put16(&body[2], theirs_);
    keep(frame(Ack, body), true, now);
}

void ControlLink::acknowledge() {
    Bytes body = {0, 0, 0, 0, 0, 0x92};
    put16(&body[0], counter_);
    put16(&body[2], theirs_);
    const auto f = frame(Ack, body);
    send(f.data(), f.size());
}

void ControlLink::acknowledged(uint16_t next) {
    sent_.erase(std::remove_if(sent_.begin(), sent_.end(),
                               [&](const Sent& s) { return !s.request && distance(next, s.next) >= 0; }),
                sent_.end());
}

void ControlLink::receive(const uint8_t* p, size_t size, Clock::time_point now) {
    // One packet can hold several frames.
    while (size >= kHeader && state_ != State::Idle && state_ != State::Finished) {
        const size_t length = get16(p) & 0xfff;
        // The console's own mark isn't checked: it isn't known to be the same as ours.
        if (length < kHeader || length > size) return;
        receiveFrame(p[6], p + kHeader, length - kHeader, now);
        p += length;
        size -= length;
    }
}

void ControlLink::receiveFrame(uint8_t kind, const uint8_t* body, size_t size, Clock::time_point now) {
    switch (kind) {
        case InitAnswer:
            if (state_ != State::AskingInit || size < 8) return;
            cookie_.assign(body + 8, body + size);
            sent_.clear();
            state_ = State::AskingCookie;
            sendHello(Cookie, now);
            return;
        case CookieAnswer:
            if (state_ != State::AskingCookie || size < 2) return;
            theirs_ = static_cast<uint16_t>(get16(body) + 1);
            sent_.clear();
            state_ = State::Open;
            return;
        case Finish:
            sent_.clear();
            state_ = State::Finished;
            return;
        case AckOnly:
            if (size >= 4) acknowledged(get16(body + 2));
            return;
        default: break;
    }
    if (state_ != State::Open || size < 2) return;
    if ((kind == DataLong || kind == DataShort || kind == DataOther) && size >= 4) acknowledged(get16(body + 2));
    const uint16_t counter = get16(body);
    theirs_ = static_cast<uint16_t>(counter + 1);
    acknowledge();  // even what came before: the console missed that we have it
    if (std::find(seen_.begin(), seen_.end(), counter) != seen_.end()) return;
    seen_.push_back(counter);
    if (seen_.size() > kRemembered) seen_.pop_front();
    receiveData(body, size);
}

void ControlLink::receiveData(const uint8_t* body, size_t size) {
    // How many numbers come before the data depends on the kind of the frame,
    // and not all of the kinds are known. The data itself gives it away.
    for (size_t offset = 2; offset <= 8 && offset + 5 <= size; offset += 2) {
        const uint8_t* const data = body + offset;
        const size_t length = size - offset;
        if (requested_ && std::memcmp(data, "HTTP/", 5) == 0) {
            requested_ = false;
            sent_.clear();
            onResponse(data, length);
            return;
        }
        if (!requested_ && length >= 8 && get32(data) == length - 8) {
            onMessage(data, length);
            return;
        }
    }
    if (size > 8 && onOdd) onOdd(body, size);
}

void ControlLink::tick(Clock::time_point now) {
    if (state_ == State::Idle || state_ == State::Finished || state_ == State::Failed) return;
    for (auto& s : sent_) {
        if (now < s.at + kResend) continue;
        if (++s.tries > (state_ == State::Open ? kMaxTries : kMaxHelloTries)) {
            state_ = State::Failed;
            return;
        }
        s.at = now;
        send(s.packet.data(), s.packet.size());
    }
}

Clock::time_point ControlLink::deadline() const {
    auto due = Clock::time_point::max();
    if (state_ == State::Finished || state_ == State::Failed) return due;
    for (const auto& s : sent_) due = std::min(due, s.at + kResend);
    return due;
}

}  // namespace rp
