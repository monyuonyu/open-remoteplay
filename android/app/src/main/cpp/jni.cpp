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
           std::string decoderName)
        : callback(env->NewGlobalRef(listener)), window(w), settings(s), decoder(std::move(decoderName)),
          session(std::move(address), std::move(c), s, *this) {
        const auto type = env->GetObjectClass(listener);
        onEvent = env->GetMethodID(type, "onEvent", "(ILjava/lang/String;)V");
        session.start();
    }
    void close(JNIEnv* env) {
        session.stop();
        video.reset();
        audio.reset();
        ANativeWindow_release(window);
        env->DeleteGlobalRef(callback);
    }
    void tell(int what, const std::string& detail) {
        JNIEnv* env = nullptr;
        if (javaVm->AttachCurrentThread(&env, nullptr) != JNI_OK) return;
        env->CallVoidMethod(callback, onEvent, what, javaText(env, detail));
        if (env->ExceptionCheck()) env->ExceptionClear();
        javaVm->DetachCurrentThread();
    }
    void onVideoFormat(unsigned w, unsigned h, const Bytes& headers) override {
        video.reset();
        video = std::make_unique<VideoOutput>(window, decoder, settings.codec, w, h, settings.fps);
        video->setHeaders(headers);
        tell(0, {});
    }
    bool onVideoFrame(const VideoFrame& f) override { return video && video->submit(f); }
    void onAudioFormat(const AudioFormat& f) override { audio = std::make_unique<AudioOutput>(f); }
    void onAudioPacket(const uint8_t* p, size_t n) override { if (audio) audio->submit(p, n); }
    void onRumble(uint8_t low, uint8_t high) override { tell(3, std::to_string(std::max(low, high))); }
    void onLog(const std::string& s) override { RP_LOG("%s", s.c_str()); }
    void onEnded(Ending e, const std::string& detail) override {
        RP_LOG("%s %s", describe(e), detail.c_str());
        if (e != Ending::Stopped) tell(e == Ending::Lost || e == Ending::InUse ? 2 : 1, describe(e));
    }

    jobject callback;
    jmethodID onEvent;
    ANativeWindow* window;
    StreamSettings settings;
    std::string decoder;
    std::unique_ptr<VideoOutput> video;
    std::unique_ptr<AudioOutput> audio;
    Session session;
};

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

}  // namespace

#define NATIVE(type, name) extern "C" JNIEXPORT type JNICALL Java_org_helloidea_openremoteplay_Native_##name

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
    javaVm = vm;
    return JNI_VERSION_1_6;
}

// Each console as "address\nstate\nid\nname".
NATIVE(jobjectArray, search)(JNIEnv* env, jobject, jstring address, jint ms) {
    SearchOptions o;
    if (const auto a = native(env, address); !a.empty()) o.targets = {a};
    o.timeout = std::chrono::milliseconds(ms);
    const auto found = search(o);
    const auto out = env->NewObjectArray(static_cast<jsize>(found.size()), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; i < found.size(); ++i) {
        const auto& c = found[i];
        env->SetObjectArrayElement(out, static_cast<jsize>(i), javaText(env,
            c.address + "\n" + (c.state == PowerState::Ready ? "ready" : "standby") + "\n" + c.id + "\n" + c.name));
    }
    return out;
}

NATIVE(void, wake)(JNIEnv* env, jobject, jstring address, jstring key) {
    wake(Model::PS5, native(env, address), native(env, key));
}

// "ok\nregist key\nsession key\nmac", or what went wrong.
NATIVE(jstring, register)(JNIEnv* env, jobject, jstring address, jbyteArray account, jstring pin) {
    AccountId id{};
    if (env->GetArrayLength(account) != static_cast<jsize>(id.size())) return javaText(env, "account");
    env->GetByteArrayRegion(account, 0, static_cast<jsize>(id.size()), reinterpret_cast<jbyte*>(id.data()));
    const auto r = registerWith(native(env, address), id, native(env, pin));
    if (r.error != RegisterError::None) return javaText(env, describe(r.error));
    return javaText(env, "ok\n" + r.credentials.registKey + "\n" + hex(r.credentials.sessionKey) + "\n" +
                             hex(r.credentials.mac));
}

NATIVE(jlong, start)(JNIEnv* env, jobject, jobject surface, jstring address, jstring key, jstring session,
                     jint kbps, jstring decoder, jobject listener) {
    Credentials c;
    c.registKey = native(env, key);
    ANativeWindow* const window = ANativeWindow_fromSurface(env, surface);
    if (!window || !fill(c.sessionKey, native(env, session))) return 0;
    StreamSettings s;
    s.codec = Codec::Hevc;
    s.limit(static_cast<unsigned>(kbps));
    return reinterpret_cast<jlong>(new Player(env, listener, window, native(env, address), c, s,
                                              native(env, decoder)));
}

// How the line does: ms that packets wait on the way, and the console's limit in kbit/s.
NATIVE(jintArray, line)(JNIEnv* env, jobject, jlong player) {
    const auto s = reinterpret_cast<Player*>(player)->session.statistics();
    const jint values[] = {static_cast<jint>(s.queueMs), static_cast<jint>(s.targetKbps)};
    const auto out = env->NewIntArray(2);
    env->SetIntArrayRegion(out, 0, 2, values);
    return out;
}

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
