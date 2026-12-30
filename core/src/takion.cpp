#include "takion.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "bytes.h"

namespace rp {
namespace {

using std::chrono::milliseconds;

enum PacketType : uint8_t { Control = 0, Video = 2, Audio = 3, Congestion = 5 };
enum ControlType : uint8_t { Data = 0, Init = 1, InitAck = 2, DataAck = 3, Cookie = 10, CookieAck = 11 };

// A control packet: type, tag, signature, position, control type, flags, length.
constexpr size_t kControlHeader = 17;
constexpr size_t kMediaHeader = 18;
constexpr size_t kPadHeader = 12;
constexpr uint32_t kWindow = 0x19000;
constexpr uint32_t kStreams = 0x64;
constexpr size_t kCookieSize = 32;
constexpr size_t kMaxPacket = 1200;  // fits through a VPN, too
constexpr size_t kMaxEarly = 64;
constexpr size_t kBlock = 16;  // positions advance in whole cipher blocks
constexpr auto kResend = milliseconds(200);
constexpr unsigned kMaxTries = 25;
constexpr unsigned kMaxHandshakeTries = 10;

struct Layout {
    size_t signature, position;
};
Layout layoutOf(uint8_t type) {
    return type == Control ? Layout{5, 9} : type == Congestion ? Layout{7, 11} : Layout{10, 14};
}

}  // namespace

void Takion::open(Clock::time_point now) {
    do {
        crypto::random(reinterpret_cast<uint8_t*>(&localTag_), sizeof localTag_);
    } while (localTag_ == 0);
    nextOut_ = localTag_;
    state_ = State::AskingInit;
    sendHandshake(now);
}

uint64_t Takion::reserve(size_t size) {
    if (!out_) return 0;
    const auto at = outPosition_;
    outPosition_ += (size + kBlock - 1) / kBlock * kBlock;
    return at;
}

Bytes Takion::control(uint8_t type, uint8_t flags, const Bytes& body) {
    Bytes p(kControlHeader + body.size());
    p[0] = Control;
    put32(&p[1], remoteTag_);
    p[13] = type;
    p[14] = flags;
    put16(&p[15], static_cast<uint32_t>(body.size() + 4));
    std::copy(body.begin(), body.end(), p.begin() + kControlHeader);
    if (out_) {
        const auto position = reserve(p.size());
        const auto signature = out_->sign(position, p.data(), p.size());  // with a position of 0
        std::copy(signature.begin(), signature.end(), &p[5]);
        put32(&p[9], static_cast<uint32_t>(position));
    }
    return p;
}

void Takion::sendControl(uint8_t type, uint8_t flags, const Bytes& body) {
    const auto p = control(type, flags, body);
    send(p.data(), p.size());
}

void Takion::sendHandshake(Clock::time_point now) {
    handshakeSent_ = now;
    if (++handshakeTries_ > kMaxHandshakeTries) {
        state_ = State::Failed;
        return;
    }
    if (state_ == State::AskingCookie) return sendControl(Cookie, 0, cookie_);
    Bytes body(16);
    put32(&body[0], localTag_);
    put32(&body[4], kWindow);
    put16(&body[8], kStreams);
    put16(&body[10], kStreams);
    put32(&body[12], nextOut_);
    sendControl(Init, 0, body);
}

void Takion::secure(const Block& handshakeKey, const Secret& secret) {
    out_ = std::make_unique<StreamCipher>(StreamCipher::ToConsole, handshakeKey, secret);
    in_ = std::make_unique<StreamCipher>(StreamCipher::FromConsole, handshakeKey, secret);
    for (auto& p : std::exchange(beforeSecure_, {}))
        if (verify(p.data(), p.size())) receiveMedia(p.data(), p.size());
}

void Takion::sendMessage(uint16_t channel, const Bytes& message, Clock::time_point now) {
    // The first piece says what type of data follows; the last one is flagged.
    size_t at = 0;
    do {
        const size_t header = at == 0 ? 9 : 8;
        const size_t take = std::min(message.size() - at, kMaxPacket - kControlHeader - header);
        const bool last = at + take == message.size();
        Bytes body(header + take);
        put32(&body[0], nextOut_);
        put16(&body[4], channel);
        std::copy_n(message.begin() + static_cast<ptrdiff_t>(at), take,
                    body.begin() + static_cast<ptrdiff_t>(header));
        auto packet = control(Data, last, body);
        send(packet.data(), packet.size());
        unacknowledged_.push_back({std::move(packet), nextOut_++, now, now, 1});
        at += take;
    } while (at < message.size());
}

void Takion::sendPad(const PadSender::Packet& pad) {
    if (!out_) return;
    Bytes p(kPadHeader + pad.payload.size());
    p[0] = pad.type;
    put16(&p[1], pad.sequence);
    p[3] = pad.extraCount;
    std::copy(pad.payload.begin(), pad.payload.end(), p.begin() + kPadHeader);
    const auto position = reserve(pad.payload.size() + kBlock);
    out_->crypt(position + kBlock, &p[kPadHeader], pad.payload.size());
    put32(&p[4], static_cast<uint32_t>(position));
    const auto signature = out_->sign(position, p.data(), p.size());
    std::copy(signature.begin(), signature.end(), &p[8]);
    send(p.data(), p.size());
}

double Takion::roundTrip(Clock::time_point now) const {
    if (unacknowledged_.empty()) return roundTrip_;
    return std::max(roundTrip_, std::chrono::duration<double, std::milli>(now - unacknowledged_.front().first).count());
}

void Takion::reportQuality(uint64_t lost) {
    if (!out_) return;
    Bytes p(15);
    p[0] = Congestion;
    const auto clamp = [](uint64_t v) { return static_cast<uint32_t>(std::min<uint64_t>(v, 0xffff)); };
    put16(&p[3], clamp(packets_ - reportedPackets_));
    put16(&p[5], clamp(lost));
    reportedPackets_ = packets_;
    const auto position = reserve(p.size());
    const auto signature = out_->sign(position, p.data(), p.size());
    std::copy(signature.begin(), signature.end(), &p[7]);
    put32(&p[11], static_cast<uint32_t>(position));
    send(p.data(), p.size());
}

uint64_t Takion::widen(uint32_t low) const {
    // Only the low half of a position is sent. It's near the last one seen.
    const auto moved = static_cast<int32_t>(low - static_cast<uint32_t>(inPosition_));
    const auto wide = static_cast<int64_t>(inPosition_) + moved;
    return wide < 0 ? low : static_cast<uint64_t>(wide);
}

bool Takion::verify(uint8_t* p, size_t size) {
    const uint8_t type = p[0] & 15;
    const auto at = layoutOf(type);
    if (size < at.position + 4) return false;
    const uint32_t low = get32(p + at.position);
    std::array<uint8_t, 4> theirs;
    std::copy_n(p + at.signature, theirs.size(), theirs.begin());
    std::memset(p + at.signature, 0, 4);
    if (type == Control) std::memset(p + at.position, 0, 4);
    const auto position = widen(low);
    const auto ours = in_->sign(position, p, size);
    put32(p + at.position, low);
    if (ours != theirs) {
        ++rejected_;
        return false;
    }
    inPosition_ = std::max(inPosition_, position);
    return true;
}

void Takion::receive(uint8_t* p, size_t size, Clock::time_point now) {
    if (size == 0) return;
    const uint8_t type = p[0] & 15;
    if (type != Control && type != Video && type != Audio) return;
    if (in_) {
        if (!verify(p, size)) return;
    } else if (type != Control) {
        if (beforeSecure_.size() < kMaxEarly) beforeSecure_.emplace_back(p, p + size);
        return;
    }
    if (type == Control) receiveControl(p, size, now);
    else receiveMedia(p, size);
}

void Takion::receiveControl(const uint8_t* p, size_t size, Clock::time_point now) {
    if (size < kControlHeader || get32(p + 1) != localTag_ ||
        size_t{get16(p + 15)} + kControlHeader - 4 != size)
        return;
    const uint8_t* const body = p + kControlHeader;
    const size_t bodySize = size - kControlHeader;
    switch (p[13]) {
        case InitAck:
            if (state_ != State::AskingInit || bodySize != 16 + kCookieSize || get32(body) == 0) return;
            remoteTag_ = get32(body);
            nextIn_ = remoteTag_;
            cookie_.assign(body + 16, body + bodySize);
            state_ = State::AskingCookie;
            handshakeTries_ = 0;
            sendHandshake(now);
            break;
        case CookieAck:
            if (state_ == State::AskingCookie) state_ = State::Open;
            break;
        case Data:
            // Data can overtake the acknowledgement of the cookie.
            if (state_ == State::AskingCookie) state_ = State::Open;
            if (state_ == State::Open) receiveData(body, bodySize);
            break;
        case DataAck:
            if (bodySize < 12) return;
            while (!unacknowledged_.empty() &&
                   distance(unacknowledged_.front().sequence, get32(body)) <= 0) {
                // With several tries there's no telling which one this answers.
                if (const auto& s = unacknowledged_.front(); s.tries == 1)
                    roundTrip_ = std::chrono::duration<double, std::milli>(now - s.at).count();
                unacknowledged_.pop_front();
            }
            break;
        default: break;
    }
}

void Takion::receiveData(const uint8_t* body, size_t size) {
    if (size < 9) return;
    const uint32_t sequence = get32(body);
    const auto ahead = distance(sequence, nextIn_);
    if (ahead > static_cast<int64_t>(kMaxEarly)) return;
    if (ahead >= 0) early_.emplace(sequence, Bytes(body, body + size));
    std::vector<Bytes> ready;
    for (auto it = early_.find(nextIn_); it != early_.end(); it = early_.find(nextIn_)) {
        ready.push_back(std::move(it->second));
        early_.erase(it);
        ++nextIn_;
    }
    // Acknowledge even what came twice, or the console would keep sending it.
    Bytes ack(12);
    put32(&ack[0], nextIn_ - 1);
    put32(&ack[4], kWindow);
    sendControl(DataAck, 0, ack);
    for (const auto& m : ready) onMessage(m[8], m.data() + 9, m.size() - 9);
}

void Takion::receiveMedia(uint8_t* p, size_t size) {
    const bool video = (p[0] & 15) == Video;
    size_t header = kMediaHeader + (video ? 3 : 1);
    if (p[0] & 0x10) header += 3;
    if (!video) ++header;
    if (size <= header) return;

    const uint16_t sequence = get16(p + 1);
    auto& highest = highest_[video ? 0 : 1];
    ++packets_;
    if (!highest) {
        highest = sequence;
    } else if (const int ahead = distance(sequence, *highest); ahead > 0) {
        packetsLost_ += static_cast<uint64_t>(ahead - 1);
        highest = sequence;
    } else if (packetsLost_ > 0) {
        --packetsLost_;  // it was only late
    }

    const uint32_t units = get32(p + 5);
    const uint16_t frame = get16(p + 3);
    uint8_t* const data = p + header;
    const size_t dataSize = size - header;
    in_->crypt(widen(get32(p + 14)) + kBlock, data, dataSize);
    if (video) {
        onVideo({frame, units >> 21, (units >> 10 & 0x7ff) + 1, units & 0x3ff,
                 static_cast<unsigned>(p[20] >> 5), data, dataSize});
        return;
    }
    AudioPacket a;
    a.frame = frame;
    a.haptics = p[header - 1] == 2;
    a.packetSize = units >> 8 & 0xff;
    a.current = units & 15;
    a.repeated = units >> 4 & 15;
    a.data = data;
    if (p[9] == 5 && a.packetSize > 0 && dataSize == a.packetSize * (a.current + a.repeated))
        onAudio(a);
}

void Takion::tick(Clock::time_point now) {
    if ((state_ == State::AskingInit || state_ == State::AskingCookie) &&
        now >= handshakeSent_ + kResend)
        sendHandshake(now);
    for (auto& s : unacknowledged_) {
        if (now < s.at + kResend) continue;
        if (++s.tries > kMaxTries) {
            state_ = State::Failed;
            return;
        }
        s.at = now;
        send(s.packet.data(), s.packet.size());
    }
}

Clock::time_point Takion::deadline() const {
    auto due = Clock::time_point::max();
    if (state_ == State::AskingInit || state_ == State::AskingCookie) due = handshakeSent_ + kResend;
    for (const auto& s : unacknowledged_) due = std::min(due, s.at + kResend);
    return due;
}

}  // namespace rp
