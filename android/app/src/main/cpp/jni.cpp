#include <chrono>
#include <atomic>
#include <android/native_window_jni.h>
#include <jni.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <string>

#include "../../../../../core/src/text.h"
#include "audio.h"
#include "log.h"
#include "rp/discovery.h"
#include "rp/far_path.h"
#include "rp/language.h"
#include "rp/session.h"
#include "video.h"

using namespace rp;

namespace {

JavaVM* javaVm = nullptr;

std::string native(JNIEnv* env, jstring s) {
    const char* const c = env->GetStringUTFChars(s, nullptr);
    std::string out = c ? c : "";
    env->ReleaseStringUTFChars(s, c);
    return out;
}

// Java's strings can't take just any bytes, and names come from the network.
jstring javaText(JNIEnv* env, const std::string& s) {
    const auto bytes = env->NewByteArray(static_cast<jsize>(s.size()));
    env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(s.size()), reinterpret_cast<const jbyte*>(s.data()));
    const auto type = env->FindClass("java/lang/String");
    return static_cast<jstring>(env->NewObject(type, env->GetMethodID(type, "<init>", "([BLjava/lang/String;)V"),
                                               bytes, env->NewStringUTF("UTF-8")));
}

struct Player : SessionListener {
    Player(JNIEnv* env, jobject listener, ANativeWindow* w, std::string address, Credentials c, StreamSettings s,
           std::string decoderName, std::shared_ptr<PathOpener> paths)
        : callback(env->NewGlobalRef(listener)), window(w), settings(s), decoder(std::move(decoderName)),
          session(std::move(address), std::move(c), s, *this, std::move(paths)) {
        const auto type = env->GetObjectClass(listener);
        onEvent = env->GetMethodID(type, "onEvent", "(ILjava/lang/String;)V");
    }
    // The surface is about to go. The rest can take longer than the screen may wait.
    void letGo() {
        const std::lock_guard lock(screen);
        gone = true;
        video.reset();
    }
    void close(JNIEnv* env) {
        session.stop();
        letGo();
        audio.reset();
        ANativeWindow_release(window);
        env->DeleteGlobalRef(callback);
    }
    void tell(int what, const std::string& detail) {
        JNIEnv* env = nullptr;
        if (!onEvent || javaVm->AttachCurrentThread(&env, nullptr) != JNI_OK) return;
        env->CallVoidMethod(callback, onEvent, what, javaText(env, detail));
        if (env->ExceptionCheck()) env->ExceptionClear();
        javaVm->DetachCurrentThread();
    }
    void onVideoFormat(unsigned w, unsigned h, const Bytes& headers) override {
        {
            const std::lock_guard lock(screen);
            if (gone) return;
            video.reset();
            video = std::make_unique<VideoOutput>(window, decoder, settings.codec, w, h, settings.fps);
            video->setHeaders(headers);
        }
        tell(0, {});
    }
    bool onVideoFrame(const VideoFrame& f) override {
        largest = std::max(largest, f.size);
        const auto now = std::chrono::steady_clock::now();
        if (now - told > std::chrono::seconds(5)) {
            told = now;
            const auto s = session.statistics();
            RP_LOG("%llu kbit/s, target %u, enough %u, lost %llu, unusable %llu, whole pictures %llu, largest %zu bytes, queue %.0f ms",
                   static_cast<unsigned long long>((s.bytes - last.bytes) * 8 / 5000), s.targetKbps, s.enoughKbps,
                   static_cast<unsigned long long>(s.lost - last.lost), static_cast<unsigned long long>(s.skipped - last.skipped),
                   static_cast<unsigned long long>(s.keyframes - last.keyframes), largest, s.queueMs);
            last = s;
            largest = 0;
        }
        const std::lock_guard lock(screen);
        return gone || (video && video->submit(f));
    }
    void onAudioFormat(const AudioFormat& f) override { audio = std::make_unique<AudioOutput>(f); }
    void onAudioPacket(const uint8_t* p, size_t n) override { if (audio) audio->submit(p, n); }
    void onConnected() override { tell(4, {}); }
    void onRumble(uint8_t low, uint8_t high) override { tell(3, std::to_string(std::max(low, high))); }
    void onLog(const std::string& s) override { RP_LOG("%s", s.c_str()); }
    void onEnded(Ending e, const std::string& detail) override {
        RP_LOG("%s %s", describe(e), detail.c_str());
        if (e != Ending::Stopped) tell(e == Ending::Lost || e == Ending::InUse ? 2 : 1, describe(e));
    }

    jobject callback;
    jmethodID onEvent = nullptr;
    std::mutex screen;  // for the next two
    bool gone = false;
    ANativeWindow* window;
    StreamSettings settings;
    std::string decoder;
    std::unique_ptr<VideoOutput> video;  // after `gone`
    std::chrono::steady_clock::time_point told = std::chrono::steady_clock::now();
    Statistics last;
    size_t largest = 0;
    std::unique_ptr<AudioOutput> audio;
    Session session;
};

// Runs something with the environment that this thread has, or gets for as long.
template <typename F>
auto withJava(F f) {
    JNIEnv* env = nullptr;
    const bool attached = javaVm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK;
    if (!attached) javaVm->AttachCurrentThread(&env, nullptr);
    struct Detach { bool wanted; ~Detach() { if (wanted) javaVm->DetachCurrentThread(); } } detach{!attached};
    return f(env);
}

// Ends the looking for a path. There's only ever one session.
std::atomic<bool> leaving{false};

// The paths that Psn.kt opens.
struct JavaPaths : PathOpener {
    JavaPaths(JNIEnv* env, jobject p) : paths(env->NewGlobalRef(p)), type(env->GetObjectClass(p)) {
        leaving = false;
        controlMethod = env->GetMethodID(type, "control", "()J");
        streamMethod = env->GetMethodID(type, "stream", "()J");
        secretsMethod = env->GetMethodID(type, "secrets", "()[B");
        stopMethod = env->GetMethodID(type, "stop", "()V");
    }
    ~JavaPaths() override { withJava([&](JNIEnv* env) { env->DeleteGlobalRef(paths); }); }
    std::optional<std::intptr_t> open(jmethodID method) {
        return withJava([&](JNIEnv* env) -> std::optional<std::intptr_t> {
            const auto socket = env->CallLongMethod(paths, method);
            if (env->ExceptionCheck()) {
                // Not described in the log: it may quote what PSN sent. The Kotlin side keeps it.
                env->ExceptionClear();
                return std::nullopt;
            }
            if (socket < 0) return std::nullopt;
            return static_cast<std::intptr_t>(socket);
        });
    }
    std::optional<std::intptr_t> control() override { return open(controlMethod); }
    std::optional<std::intptr_t> stream() override { return open(streamMethod); }
    RemoteSecrets secrets() override {
        return withJava([&](JNIEnv* env) {
            RemoteSecrets s;
            const auto bytes = static_cast<jbyteArray>(env->CallObjectMethod(paths, secretsMethod));
            if (env->ExceptionCheck() || !bytes || env->GetArrayLength(bytes) != 56) {
                env->ExceptionClear();
                return s;
            }
            jsize at = 0;
            const auto take = [&](auto& to) {
                env->GetByteArrayRegion(bytes, at, static_cast<jsize>(to.size()), reinterpret_cast<jbyte*>(to.data()));
                at += static_cast<jsize>(to.size());
            };
            take(s.account);
            take(s.ours);
            take(s.ours2);
            take(s.theirs);
            return s;
        });
    }
    void stop() override {
        leaving = true;
        withJava([&](JNIEnv* env) {
            env->CallVoidMethod(paths, stopMethod);
            env->ExceptionClear();
        });
    }
    jobject paths;
    jclass type;
    jmethodID controlMethod, streamMethod, secretsMethod, stopMethod;
};

std::string placeText(const Place& p) { return p.address + ":" + std::to_string(p.port); }
std::optional<Place> placeFrom(const std::string& s) {
    const auto colon = s.find(':');
    Place p;
    if (colon == std::string::npos || !text::parseWhole(std::string_view(s).substr(colon + 1), p.port)) return std::nullopt;
    p.address = s.substr(0, colon);
    return p;
}
Peer peerFrom(JNIEnv* env, jbyteArray name, jint id) {
    Peer p;
    if (env->GetArrayLength(name) >= static_cast<jsize>(p.name.size()))
        env->GetByteArrayRegion(name, 0, static_cast<jsize>(p.name.size()), reinterpret_cast<jbyte*>(p.name.data()));
    p.id = static_cast<uint16_t>(id);
    return p;
}

template <size_t N>
bool fill(std::array<uint8_t, N>& to, const std::string& hex) {
    const auto b = text::parseHex(hex);
    if (!b || b->size() != N) return false;
    std::copy(b->begin(), b->end(), to.begin());
    return true;
}
template <size_t N>
std::string hex(const std::array<uint8_t, N>& a) {
    return text::toHex({reinterpret_cast<const char*>(a.data()), N});
}

// An exception that got out to Java would end the app.
template <typename F, typename T>
T guarded(T otherwise, F f) {
    try {
        return f();
    } catch (const std::exception& e) {
        RP_LOG("%s", e.what());
        return otherwise;
    }
}

}  // namespace

#define NATIVE(type, name) extern "C" JNIEXPORT type JNICALL Java_org_helloidea_openremoteplay_Native_##name

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
    javaVm = vm;
    return JNI_VERSION_1_6;
}

NATIVE(void, speak)(JNIEnv* env, jobject, jstring name) {
    Language l;
    if (languageOf(native(env, name), l)) setLanguage(l);
}

// Each console as "address\nstate\nid\nname".
NATIVE(jobjectArray, search)(JNIEnv* env, jobject, jstring address, jint ms) {
    SearchOptions o;
    if (const auto a = native(env, address); !a.empty()) o.targets = {a};
    o.timeout = std::chrono::milliseconds(ms);
    auto found = guarded(std::vector<Console>{}, [&] { return search(o); });
    // PS4s answer, too, but can't be played on yet.
    found.erase(std::remove_if(found.begin(), found.end(), [](const Console& c) { return c.model != Model::PS5; }), found.end());
    const auto out = env->NewObjectArray(static_cast<jsize>(found.size()), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; i < found.size(); ++i) {
        const auto& c = found[i];
        env->SetObjectArrayElement(out, static_cast<jsize>(i), javaText(env,
            c.address + "\n" + (c.state == PowerState::Ready ? "ready" : "standby") + "\n" + c.id + "\n" + c.name));
    }
    return out;
}

NATIVE(void, wake)(JNIEnv* env, jobject, jstring address, jstring key) {
    guarded(false, [&] { return wake(Model::PS5, native(env, address), native(env, key)); });
}

// "ok\nregist key\nsession key\nmac", or what went wrong.
NATIVE(jstring, register)(JNIEnv* env, jobject, jstring address, jbyteArray account, jstring pin) {
    AccountId id{};
    if (env->GetArrayLength(account) != static_cast<jsize>(id.size())) return javaText(env, "account");
    env->GetByteArrayRegion(account, 0, static_cast<jsize>(id.size()), reinterpret_cast<jbyte*>(id.data()));
    RegisterResult failed;
    failed.error = RegisterError::ConnectionLost;
    const auto r = guarded(failed, [&] { return registerWith(native(env, address), id, native(env, pin)); });
    if (r.error != RegisterError::None) return javaText(env, describe(r.error));
    return javaText(env, "ok\n" + r.credentials.registKey + "\n" + hex(r.credentials.sessionKey) + "\n" +
                             hex(r.credentials.mac));
}

NATIVE(jlong, start)(JNIEnv* env, jobject, jobject surface, jstring address, jstring key, jstring session,
                     jint kbps, jint thrifty, jint enough, jstring decoder, jobject listener, jobject paths) {
    Credentials c;
    c.registKey = native(env, key);
    ANativeWindow* const window = ANativeWindow_fromSurface(env, surface);
    if (!window) return 0;
    if (!fill(c.sessionKey, native(env, session))) {
        ANativeWindow_release(window);
        return 0;
    }
    StreamSettings s;
    s.codec = Codec::Hevc;
    s.limit(static_cast<unsigned>(kbps));
    if (thrifty > 0) {  // where to begin looking for the least that will do
        s.thrifty = true;
        s.bitrateKbps = static_cast<unsigned>(thrifty);
        s.enoughKbps = static_cast<unsigned>(enough);
    }
    return guarded(jlong{0}, [&] {
        auto* const player = new Player(env, listener, window, native(env, address), c, s, native(env, decoder),
                            paths ? std::make_shared<JavaPaths>(env, paths) : nullptr);
        player->session.start();
        return reinterpret_cast<jlong>(player);
    });
}

NATIVE(jlong, openSocket)(JNIEnv*, jobject) {
    const auto s = openPathSocket();
    return s ? static_cast<jlong>(*s) : -1;
}
NATIVE(void, closeSocket)(JNIEnv*, jobject, jlong socket) { closePathSocket(static_cast<std::intptr_t>(socket)); }
NATIVE(jstring, home)(JNIEnv* env, jobject, jlong socket) {
    return javaText(env, placeText(placeAtHome(static_cast<std::intptr_t>(socket))));
}
NATIVE(jobjectArray, outside)(JNIEnv* env, jobject, jlong socket) {
    const auto places = placesOutside(static_cast<std::intptr_t>(socket));
    const auto out = env->NewObjectArray(static_cast<jsize>(places.size()), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; i < places.size(); ++i)
        env->SetObjectArrayElement(out, static_cast<jsize>(i), javaText(env, placeText(places[i])));
    return out;
}
NATIVE(jstring, findPath)(JNIEnv* env, jobject, jlong socket, jbyteArray name, jint id, jbyteArray peer, jint peerId,
                          jobjectArray places) {
    std::vector<Place> to;
    for (jsize i = 0; i < env->GetArrayLength(places); ++i)
        if (const auto p = placeFrom(native(env, static_cast<jstring>(env->GetObjectArrayElement(places, i))))) to.push_back(*p);
    const auto path = findPath(static_cast<std::intptr_t>(socket), peerFrom(env, name, id), peerFrom(env, peer, peerId), to, leaving);
    return javaText(env, path ? placeText(*path) : "");
}
NATIVE(jboolean, settle)(JNIEnv* env, jobject, jlong socket, jbyteArray name, jint id, jbyteArray peer, jint peerId,
                         jstring path, jint ms) {
    const auto to = placeFrom(native(env, path));
    return to && settlePath(static_cast<std::intptr_t>(socket), peerFrom(env, name, id), peerFrom(env, peer, peerId), *to,
                            std::chrono::milliseconds(ms), leaving);
}

NATIVE(void, limit)(JNIEnv*, jobject, jlong player, jint kbps) {
    reinterpret_cast<Player*>(player)->session.limit(static_cast<unsigned>(kbps));
}

// How the line does: ms that packets wait on the way, the console's limit in kbit/s, the kilobytes so far;
// when thrifty also the least that was enough, and whether it takes a new start to get that again;
// at high rates what to begin with the next time.
NATIVE(jintArray, line)(JNIEnv* env, jobject, jlong player) {
    const auto s = reinterpret_cast<Player*>(player)->session.statistics();
    const jint values[] = {static_cast<jint>(s.queueMs), static_cast<jint>(s.targetKbps),
                           static_cast<jint>(s.bytes / 1000), static_cast<jint>(s.enoughKbps), s.stuck ? 1 : 0,
                           static_cast<jint>(s.nextKbps)};
    const auto out = env->NewIntArray(6);
    env->SetIntArrayRegion(out, 0, 6, values);
    return out;
}

NATIVE(void, letGo)(JNIEnv*, jobject, jlong player) { reinterpret_cast<Player*>(player)->letGo(); }

// stop() will put the console into rest mode first.
NATIVE(void, rest)(JNIEnv*, jobject, jlong player) { reinterpret_cast<Player*>(player)->session.restAtTheEnd(); }

NATIVE(void, stop)(JNIEnv* env, jobject, jlong player) {
    auto* const p = reinterpret_cast<Player*>(player);
    p->close(env);
    delete p;
}

NATIVE(void, setPad)(JNIEnv* env, jobject, jlong player, jint buttons, jint l2, jint r2, jintArray sticks,
                     jintArray fingers) {
    jint at[4] = {}, touch[2] = {-1, -1};
    env->GetIntArrayRegion(sticks, 0, 4, at);
    env->GetIntArrayRegion(fingers, 0, 2, touch);
    PadState s;
    s.buttons = static_cast<uint32_t>(buttons);
    s.l2 = static_cast<uint8_t>(l2);
    s.r2 = static_cast<uint8_t>(r2);
    s.leftX = static_cast<int16_t>(at[0]);
    s.leftY = static_cast<int16_t>(at[1]);
    s.rightX = static_cast<int16_t>(at[2]);
    s.rightY = static_cast<int16_t>(at[3]);
    for (int i = 0; i < 2; ++i)  // see Pad.finger in Pad.kt
        if (touch[i] >= 0) s.fingers[i] = {true, static_cast<uint16_t>(touch[i] >> 16), static_cast<uint16_t>(touch[i])};
    reinterpret_cast<Player*>(player)->session.setPad(s);
}
