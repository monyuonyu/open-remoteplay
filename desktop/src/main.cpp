// open-remoteplay [setup] [--address A] [--h264] [--720] [--least] [--kbps N] [--window]
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
extern "C" {
#include <libavutil/frame.h>
}

#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#include "audio.h"
#include "config.h"
#include "pad.h"
#include "rp/discovery.h"
#include "rp/session.h"
#include "setup.h"
#include "video.h"

using namespace rp;

namespace {

enum Message : Sint32 { NewPicture = 1, Rumble, Ended };

// Everything here is called on the session's thread, and passed on as events.
struct Listener : SessionListener {
    explicit Listener(Codec codec, Uint32 type) : event(type), video(codec, [this] { post(NewPicture); }) {}
    void post(Message m, intptr_t a = 0) {
        SDL_Event e{};
        e.type = event;
        e.user.code = m;
        e.user.data1 = reinterpret_cast<void*>(a);
        SDL_PushEvent(&e);
    }
    void onVideoFormat(unsigned w, unsigned h, const Bytes& headers) override {
        SDL_Log("映像 %ux%u", w, h);
        video.setHeaders(headers);
    }
    bool onVideoFrame(const VideoFrame& f) override { return video.submit(f); }
    void onAudioFormat(const AudioFormat& f) override { audio = std::make_unique<Audio>(f); }
    void onAudioPacket(const uint8_t* p, size_t n) override { if (audio) audio->submit(p, n); }
    void onRumble(uint8_t low, uint8_t high) override { post(Rumble, low << 8 | high); }
    void onLog(const std::string& s) override { SDL_Log("%s", s.c_str()); }
    void onEnded(Ending e, const std::string& detail) override {
        SDL_Log("%s %s", describe(e), detail.c_str());
        ending = e;
        post(Ended);
    }
    const Uint32 event;
    Video video;
    std::unique_ptr<Audio> audio;
    std::atomic<Ending> ending{Ending::Stopped};
};

struct Screen {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* texture = nullptr;
    ~Screen() {
        SDL_DestroyTexture(texture);
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
    }
    void show(const AVFrame& f) {
        const auto format = f.format == AV_PIX_FMT_NV12 ? SDL_PIXELFORMAT_NV12 : SDL_PIXELFORMAT_IYUV;
        if (f.format != AV_PIX_FMT_NV12 && f.format != AV_PIX_FMT_YUV420P) return;
        if (!texture || texture->w != f.width || texture->h != f.height || texture->format != format) {
            SDL_DestroyTexture(texture);
            const auto p = SDL_CreateProperties();
            SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, format);
            SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STREAMING);
            SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, f.width);
            SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, f.height);
            SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_BT709_LIMITED);
            texture = SDL_CreateTextureWithProperties(renderer, p);
            SDL_DestroyProperties(p);
            SDL_SetRenderLogicalPresentation(renderer, f.width, f.height, SDL_LOGICAL_PRESENTATION_LETTERBOX);
        }
        if (format == SDL_PIXELFORMAT_NV12)
            SDL_UpdateNVTexture(texture, nullptr, f.data[0], f.linesize[0], f.data[1], f.linesize[1]);
        else
            SDL_UpdateYUVTexture(texture, nullptr, f.data[0], f.linesize[0], f.data[1], f.linesize[1],
                                 f.data[2], f.linesize[2]);
        draw();
    }
    void draw() {
        SDL_RenderClear(renderer);
        if (texture) SDL_RenderTexture(renderer, texture, nullptr, nullptr);
        SDL_RenderPresent(renderer);
    }
};

int fail(const std::string& text) {
    SDL_Log("%s", text.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "open-remoteplay", text.c_str(), nullptr);
    return 1;
}

// Waits for the console, waking it if it's resting.
bool ready(const Config& c) {
    SearchOptions o;
    o.targets = {c.address};
    o.timeout = std::chrono::milliseconds(500);
    for (int i = 0; i < 60; ++i) {
        const auto found = search(o);
        if (!found.empty() && found[0].state == PowerState::Ready) return true;
        if (found.empty() && i == 5) return false;
        if (!found.empty()) wake(Model::PS5, c.address, c.console.registKey);
        SDL_Delay(500);
    }
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    StreamSettings settings;
    settings.codec = Codec::Hevc;
    bool full = true, setup = false;
    std::string address;  // over a VPN, say, where the console can't be looked for
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--h264") settings.codec = Codec::H264;
        else if (a == "--720") settings.width = 1280, settings.height = 720, settings.bitrateKbps = 10000;
        else if (a == "--least") settings.limit(StreamSettings::kLeastKbps);
        else if (a == "--kbps" && i + 1 < argc) settings.bitrateKbps = static_cast<unsigned>(std::atoi(argv[++i]));
        else if (a == "--window") full = false;
        else if (a == "setup") setup = true;
        else if (a == "--address" && i + 1 < argc) address = argv[++i];
        else return SDL_Log("使い方: open-remoteplay [setup] [--address A] [--h264] [--720] [--least] [--kbps N] [--window]"), 2;
    }
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) return fail(SDL_GetError());
    const struct Quit { ~Quit() { SDL_Quit(); } } quit;
    auto config = loadConfig();
    if (setup || !config) {
        if (!setUp()) return 1;
        config = loadConfig();
    }
    if (!config) return fail("設定を読めません");
    if (!address.empty()) config->address = address;

    Screen screen;
    screen.window = SDL_CreateWindow("open-remoteplay", 1280, 720,
                                     SDL_WINDOW_RESIZABLE | (full ? SDL_WINDOW_FULLSCREEN : 0));
    screen.renderer = screen.window ? SDL_CreateRenderer(screen.window, nullptr) : nullptr;
    if (!screen.renderer) return fail(SDL_GetError());
    // Pictures are drawn as they come; waiting for the display would add delay.
    SDL_SetRenderVSync(screen.renderer, 0);
    screen.draw();
    if (full) SDL_HideCursor();
    if (!ready(*config)) return fail("PS5 が見つかりません");

    Pad pad;
    Listener listener(settings.codec, SDL_RegisterEvents(1));
    Session session(config->address, config->console, settings, listener);
    session.start();
    PadState last;
    Statistics before;
    unsigned shown = 0;
    Uint64 report = SDL_GetTicks() + 5000;
    for (bool running = true; running;) {
        SDL_Event e;
        if (!SDL_WaitEventTimeout(&e, 500)) continue;
        bool picture = false, moved = false;
        do {
            if (e.type == SDL_EVENT_QUIT || (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE))
                running = false;
            else if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F11 && !e.key.repeat)
                SDL_SetWindowFullscreen(screen.window, full = !full);
            else if (e.type == SDL_EVENT_WINDOW_EXPOSED) screen.draw();
            else if (e.type != listener.event) moved |= pad.handle(e);
            else if (e.user.code == NewPicture) picture = true;
            else if (e.user.code == Rumble) {
                const auto v = reinterpret_cast<intptr_t>(e.user.data1);
                pad.rumble(static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v));
            } else if (e.user.code == Ended) running = false;
        } while (SDL_PollEvent(&e));
        if (moved) {
            const auto now = pad.state();
            if (!(now == last)) session.setPad(last = now);
        }
        if (picture)
            if (const auto p = listener.video.take()) {
                screen.show(*p);
                ++shown;
            }
        if (SDL_GetTicks() >= report) {
            const auto s = session.statistics();
            SDL_Log("%.0f fps  %.1f Mbps  復号 %.1f ms  欠け %llu", shown / 5.0,
                    double(s.videoBytes - before.videoBytes) * 8 / 5e6, listener.video.decodeMs(),
                    static_cast<unsigned long long>(s.lost - before.lost));
            before = s;
            shown = 0;
            report = SDL_GetTicks() + 5000;
        }
    }
    session.stop();
    const auto ending = listener.ending.load();
    return ending == Ending::Stopped || ending == Ending::ConsoleEnded ? 0 : fail(describe(ending));
}
