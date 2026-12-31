#import "Bridge.h"

#include <opus.h>

#include <algorithm>
#include <atomic>
#include <memory>

#include "../../common/audio_ring.h"
#include "../../core/src/text.h"
#include "rp/discovery.h"
#include "rp/far_path.h"
#include "rp/language.h"
#include "rp/session.h"

using namespace rp;

namespace {

NSString* string(const std::string& s) {
    return [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding] ?: @"";
}

// The units of an Annex B stream, without their start codes.
std::vector<std::pair<const uint8_t*, size_t>> units(const uint8_t* p, size_t size) {
    std::vector<std::pair<const uint8_t*, size_t>> out;
    size_t begin = 0;
    bool any = false;
    for (size_t i = 0; i + 3 <= size; ++i) {
        if (p[i] != 0 || p[i + 1] != 0 || p[i + 2] != 1) continue;
        size_t end = i;
        while (end > begin && p[end - 1] == 0) --end;
        if (any && end > begin) out.push_back({p + begin, end - begin});
        begin = i + 3;
        any = true;
        i += 2;
    }
    if (any && size > begin) out.push_back({p + begin, size - begin});
    return out;
}

class Sound {
public:
    explicit Sound(const AudioFormat& f)
        : format_(f), pcm_(size_t{5760} * f.channels), ring_(std::make_shared<AudioRing>(f.rate, f.channels)) {
        int error = 0;
        decoder_ = opus_decoder_create(static_cast<opus_int32>(f.rate), static_cast<int>(f.channels), &error);
        AVAudioSession* const session = AVAudioSession.sharedInstance;
        [session setCategory:AVAudioSessionCategoryPlayback error:nil];
        [session setPreferredIOBufferDuration:0.005 error:nil];
        [session setActive:YES error:nil];
        engine_ = [AVAudioEngine new];
        AVAudioFormat* const format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:f.rate channels:f.channels];
        const auto ring = ring_;
        const size_t channels = f.channels;
        AVAudioSourceNode* const source = [[AVAudioSourceNode alloc]
            initWithFormat:format
               renderBlock:^OSStatus(BOOL*, const AudioTimeStamp*, AVAudioFrameCount frames, AudioBufferList* out) {
                 ring->read(frames * channels, [&](size_t i, int16_t v) {
                     static_cast<float*>(out->mBuffers[i % channels].mData)[i / channels] = v / 32768.0f;
                 });
                 return noErr;
               }];
        [engine_ attachNode:source];
        [engine_ connect:source to:engine_.mainMixerNode format:format];
        NSError* failure = nil;
        if (![engine_ startAndReturnError:&failure]) NSLog(@"no sound: %@", failure);
    }
    ~Sound() {
        [engine_ stop];
        if (decoder_) opus_decoder_destroy(decoder_);
    }
    void submit(const uint8_t* p, size_t size) {
        if (!decoder_) return;
        const int frames = opus_decode(decoder_, p, static_cast<opus_int32>(size), pcm_.data(),
                                       p ? 5760 : static_cast<int>(format_.samplesPerPacket), 0);
        if (frames > 0) ring_->write(pcm_.data(), static_cast<size_t>(frames) * format_.channels);
    }

private:
    AudioFormat format_;
    std::vector<int16_t> pcm_;
    std::shared_ptr<AudioRing> ring_;  // the output's thread can outlast us
    OpusDecoder* decoder_ = nullptr;
    AVAudioEngine* engine_;
};

struct Listener : SessionListener {
    AVSampleBufferDisplayLayer* layer;
    void (^handler)(RPEvent, NSString*);
    CMVideoFormatDescriptionRef format = nullptr;
    bool needsKeyframe = false;
    std::unique_ptr<Sound> sound;

    ~Listener() override { if (format) CFRelease(format); }

    void onVideoFormat(unsigned, unsigned, const Bytes& headers) override {
        std::vector<const uint8_t*> data;
        std::vector<size_t> sizes;
        for (const auto& [p, n] : units(headers.data(), headers.size())) {
            const int type = p[0] >> 1 & 63;
            if (type < 32 || type > 34) continue;  // video, sequence and picture parameters
            data.push_back(p);
            sizes.push_back(n);
        }
        if (format) CFRelease(std::exchange(format, nullptr));
        const OSStatus status = CMVideoFormatDescriptionCreateFromHEVCParameterSets(
            kCFAllocatorDefault, data.size(), data.data(), sizes.data(), 4, nullptr, &format);
        if (status != noErr) NSLog(@"video format: %d", int(status));
        handler(RPEventPlaying, @"");
    }

    bool onVideoFrame(const VideoFrame& f) override {
        if (!format) return false;
        if (layer.status == AVQueuedSampleBufferRenderingStatusFailed) {
            NSLog(@"decoder: %@", layer.error);
            [layer flush];
            needsKeyframe = true;
        }
        // The pictures from before the failure aren't there any more, and all but a keyframe are built on them.
        if (needsKeyframe && !f.keyframe) return false;
        needsKeyframe = false;
        // The layer wants each unit after its length, not after a start code.
        const auto parts = units(f.data, f.size);
        size_t size = 0;
        for (const auto& u : parts) size += 4 + u.second;
        CMBlockBufferRef block = nullptr;
        if (size == 0 || CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, size, kCFAllocatorDefault,
                                                            nullptr, 0, size, kCMBlockBufferAssureMemoryNowFlag,
                                                            &block) != noErr)
            return false;
        size_t at = 0;
        for (const auto& [p, n] : parts) {
            const uint32_t length = CFSwapInt32HostToBig(static_cast<uint32_t>(n));
            CMBlockBufferReplaceDataBytes(&length, block, at, 4);
            CMBlockBufferReplaceDataBytes(p, block, at + 4, n);
            at += 4 + n;
        }
        CMSampleBufferRef sample = nullptr;
        const OSStatus status = CMSampleBufferCreateReady(kCFAllocatorDefault, block, format, 1, 0, nullptr, 1, &size, &sample);
        CFRelease(block);
        if (status != noErr) return false;
        const auto attachments = CMSampleBufferGetSampleAttachmentsArray(sample, true);
        const auto first = (CFMutableDictionaryRef)CFArrayGetValueAtIndex(attachments, 0);
        CFDictionarySetValue(first, kCMSampleAttachmentKey_DisplayImmediately, kCFBooleanTrue);
        [layer enqueueSampleBuffer:sample];
        CFRelease(sample);
        return true;
    }

    void onConnected() override { handler(RPEventConnected, @""); }
    void onAudioFormat(const AudioFormat& f) override { sound = std::make_unique<Sound>(f); }
    void onAudioPacket(const uint8_t* p, size_t n) override { if (sound) sound->submit(p, n); }
    void onLog(const std::string& s) override { NSLog(@"%@", string(s)); }
    void onEnded(Ending e, const std::string& detail) override {
        NSLog(@"%s %s", describe(e), detail.c_str());
        if (e != Ending::Stopped)
            handler(e == Ending::Lost || e == Ending::InUse ? RPEventRetry : RPEventEnded, string(describe(e)));
    }
};

std::string written(const Place& p) { return p.address + ":" + std::to_string(p.port); }
std::optional<Place> place(NSString* s) {
    const std::string whole = s.UTF8String;
    const auto colon = whole.find(':');
    Place p;
    if (colon == std::string::npos || !text::parseWhole(std::string_view(whole).substr(colon + 1), p.port)) return std::nullopt;
    p.address = whole.substr(0, colon);
    return p;
}
Peer peer(NSData* name, uint16_t number) {
    Peer p;
    if (name.length == p.name.size()) [name getBytes:p.name.data() length:p.name.size()];
    p.id = number;
    return p;
}

}  // namespace

@implementation RPStop {
    std::atomic<bool> _flag;
}
- (void)stop { _flag = true; }
- (BOOL)stopped { return _flag; }
- (const std::atomic<bool>&)flag { return _flag; }
@end

@implementation RPPath {
    std::optional<std::intptr_t> _socket;
}
+ (RPPath*)open {
    RPPath* const path = [RPPath new];
    path->_socket = openPathSocket();
    return path->_socket ? path : nil;
}
- (void)dealloc { if (_socket) closePathSocket(*_socket); }
// From then on it's the session's.
- (std::optional<std::intptr_t>)take { return std::exchange(_socket, std::nullopt); }
- (NSString*)home { return string(written(placeAtHome(*_socket))); }
- (NSArray<NSString*>*)outside {
    NSMutableArray* const out = [NSMutableArray new];
    for (const auto& p : placesOutside(*_socket)) [out addObject:string(written(p))];
    return out;
}
- (NSString*)find:(NSArray<NSString*>*)places name:(NSData*)name number:(uint16_t)number
             peer:(NSData*)theirName peerNumber:(uint16_t)theirNumber until:(RPStop*)stop {
    std::vector<Place> to;
    for (NSString* s in places)
        if (const auto p = place(s)) to.push_back(*p);
    const auto found = findPath(*_socket, peer(name, number), peer(theirName, theirNumber), to, [stop flag]);
    return found ? string(written(*found)) : nil;
}
- (BOOL)settle:(NSString*)path name:(NSData*)name number:(uint16_t)number
          peer:(NSData*)theirName peerNumber:(uint16_t)theirNumber seconds:(double)seconds until:(RPStop*)stop {
    const auto to = place(path);
    return to && settlePath(*_socket, peer(name, number), peer(theirName, theirNumber), *to,
                            std::chrono::milliseconds(static_cast<int>(seconds * 1000)), [stop flag]);
}
@end

namespace {

struct Paths : PathOpener {
    explicit Paths(id<RPPaths> p) : paths(p) {}
    static std::optional<std::intptr_t> taken(RPPath* p) { return p ? [p take] : std::nullopt; }
    std::optional<std::intptr_t> control() override { @autoreleasepool { return taken([paths control]); } }
    std::optional<std::intptr_t> stream() override { @autoreleasepool { return taken([paths stream]); } }
    RemoteSecrets secrets() override {
        RemoteSecrets s;
        NSData* const all = [paths secrets];
        if (all.length != 56) return s;
        NSUInteger at = 0;
        const auto take = [&](auto& to) {
            [all getBytes:to.data() range:NSMakeRange(at, to.size())];
            at += to.size();
        };
        take(s.account);
        take(s.ours);
        take(s.ours2);
        take(s.theirs);
        return s;
    }
    void stop() override { [paths stop]; }
    const id<RPPaths> paths;
};

}  // namespace

@implementation RPLine
- (instancetype)initWith:(const Statistics&)s {
    if ((self = [super init])) {
        _targetKbps = s.targetKbps;
        _bytes = static_cast<int64_t>(s.bytes);
        _enoughKbps = s.enoughKbps;
        _nextKbps = s.nextKbps;
        _stuck = s.stuck;
    }
    return self;
}
@end

@implementation RPConsole
- (instancetype)initWith:(const Console&)c {
    if ((self = [super init])) {
        _name = string(c.name);
        _address = string(c.address);
        _identifier = string(c.id);
        _awake = c.state == PowerState::Ready;
    }
    return self;
}
@end

@implementation RPKeys
- (instancetype)initWith:(const Credentials&)c {
    if ((self = [super init])) {
        _registKey = string(c.registKey);
        _sessionKey = string(text::toHex({reinterpret_cast<const char*>(c.sessionKey.data()), c.sessionKey.size()}));
    }
    return self;
}
@end

@implementation RPRemote
+ (void)speak:(NSString*)language {
    Language l;
    if (languageOf(language.UTF8String, l)) setLanguage(l);
}
+ (NSArray<RPConsole*>*)searchAt:(NSString*)address seconds:(double)seconds {
    SearchOptions o;
    if (address.length) o.targets = {address.UTF8String};
    o.timeout = std::chrono::milliseconds(static_cast<int>(seconds * 1000));
    NSMutableArray* const out = [NSMutableArray new];
    for (const auto& c : search(o))
        if (c.model == Model::PS5) [out addObject:[[RPConsole alloc] initWith:c]];
    return out;
}
+ (void)wake:(NSString*)address key:(NSString*)key { wake(Model::PS5, address.UTF8String, key.UTF8String); }
+ (RPKeys*)registerAt:(NSString*)address account:(NSData*)account pin:(NSString*)pin error:(NSError**)error {
    AccountId id{};
    if (account.length == id.size()) [account getBytes:id.data() length:id.size()];
    const auto r = registerWith(address.UTF8String, id, pin.UTF8String);
    if (r.error == RegisterError::None) return [[RPKeys alloc] initWith:r.credentials];
    if (error) *error = [NSError errorWithDomain:@"open-remoteplay" code:1
                                        userInfo:@{NSLocalizedDescriptionKey: string(describe(r.error))}];
    return nil;
}
@end

@implementation RPPlayer {
    std::unique_ptr<Listener> _listener;
    std::unique_ptr<Session> _session;
    Finger _fingers[2];
}
- (instancetype)initWithAddress:(NSString*)address registKey:(NSString*)registKey sessionKey:(NSString*)sessionKey
                           kbps:(NSInteger)kbps thrifty:(NSInteger)thrifty enough:(NSInteger)enough
                          paths:(id<RPPaths>)paths layer:(AVSampleBufferDisplayLayer*)layer
                        handler:(void (^)(RPEvent, NSString*))handler {
    if (!(self = [super init])) return nil;
    Credentials c;
    c.registKey = registKey.UTF8String;
    const auto key = text::parseHex(sessionKey.UTF8String);
    if (!key || key->size() != c.sessionKey.size()) return nil;
    std::copy(key->begin(), key->end(), c.sessionKey.begin());
    StreamSettings s;
    s.codec = Codec::Hevc;
    s.limit(static_cast<unsigned>(kbps));
    if (thrifty > 0) {
        s.thrifty = true;
        s.bitrateKbps = static_cast<unsigned>(thrifty);
        s.enoughKbps = static_cast<unsigned>(enough);
    }
    _listener = std::make_unique<Listener>();
    _listener->layer = layer;
    _listener->handler = [handler copy];
    _session = std::make_unique<Session>(address.UTF8String, c, s, *_listener,
                                         paths ? std::make_shared<Paths>(paths) : nullptr);
    _session->start();
    return self;
}
- (void)restAtTheEnd { _session->restAtTheEnd(); }
- (void)stop { _session->stop(); }
- (void)limit:(NSInteger)kbps { _session->limit(static_cast<unsigned>(kbps)); }
- (RPLine*)line { return [[RPLine alloc] initWith:_session->statistics()]; }
- (void)setButtons:(uint32_t)buttons l2:(float)l2 r2:(float)r2 leftX:(float)lx leftY:(float)ly rightX:(float)rx rightY:(float)ry {
    const auto stick = [](float v) { return static_cast<int16_t>(std::clamp(v, -1.0f, 1.0f) * 32767); };
    const auto trigger = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255); };
    _session->setPad({buttons, trigger(l2), trigger(r2), stick(lx), stick(ly), stick(rx), stick(ry), {_fingers[0], _fingers[1]}});
}
- (void)setFinger:(NSInteger)index down:(BOOL)down x:(float)x y:(float)y {
    if (index < 0 || index > 1) return;
    _fingers[index] = {down == YES, static_cast<uint16_t>(std::clamp(x, 0.0f, 1.0f) * 1919),
                       static_cast<uint16_t>(std::clamp(y, 0.0f, 1.0f) * 1078)};
}
@end
