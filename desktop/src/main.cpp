// open-remoteplay [setup | play] [--address A] [--h264] [--720] [--least] [--kbps N] [--window]
// Without arguments it begins with the screen to choose on, and with any it plays at once.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

#include "app.h"
#include "rp/language.h"
#include "setup.h"

using namespace rp;

namespace {

int fail(const std::string& text) {
    SDL_Log("%s", text.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "open-remoteplay", text.c_str(), nullptr);
    return 1;
}

void chooseLanguage() {
    int count = 0;
    SDL_Locale** const locales = SDL_GetPreferredLocales(&count);
    for (int i = 0; i < count; ++i) {
        const std::string name = std::string(locales[i]->language ? locales[i]->language : "") + "-" +
                                 (locales[i]->country ? locales[i]->country : "");
        Language l;
        if (!languageOf(name, l)) continue;
        setLanguage(l);
        break;
    }
    SDL_free(locales);
}

// A program with windows has no terminal on Windows, unless it asks for one.
void useTerminal(bool toType) {
#ifdef _WIN32
    const auto sent = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE));
    if (!toType && (sent == FILE_TYPE_PIPE || sent == FILE_TYPE_DISK)) return;  // it's read by something else
    if (toType ? !AllocConsole() : !AttachConsole(ATTACH_PARENT_PROCESS)) return;
    FILE* file = nullptr;
    freopen_s(&file, "CONOUT$", "w", stdout);
    if (toType) freopen_s(&file, "CONIN$", "r", stdin);
#else
    (void)toType;
#endif
}

}  // namespace

int main(int argc, char** argv) {
    App::Options options;
    StreamSettings settings;
    settings.codec = Codec::Hevc;
    bool setup = false, fixed = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        options.play = true;
        const bool more = i + 1 < argc;
        if (a == "--h264") settings.codec = Codec::H264, fixed = true;
        else if (a == "--720") settings.width = 1280, settings.height = 720, settings.bitrateKbps = 10000, fixed = true;
        else if (a == "--least") settings.limit(StreamSettings::kLeastKbps), fixed = true;
        else if (a == "--kbps" && more && std::atoi(argv[i + 1]) > 0) settings.bitrateKbps = static_cast<unsigned>(std::atoi(argv[++i])), fixed = true;
        else if (a == "--window") options.full = false;
        else if (a == "--address" && more) options.address = argv[++i];
        else if (a == "play") continue;
        else if (a == "setup") setup = true;
        else if (a == "--version") {
            useTerminal(false);
            std::printf("open-remoteplay %s\n", RP_VERSION);
            std::fflush(stdout);
            return 0;
        } else {
            useTerminal(false);
            std::printf("open-remoteplay [setup | play] [--address A] [--h264] [--720] [--least] [--kbps N] [--window]\n"
                        "open-remoteplay --version\n");
            std::fflush(stdout);
            return a == "--help" ? 0 : 2;
        }
    }
    if (fixed) options.stream = settings;

    SDL_SetAppMetadata("open-remoteplay", RP_VERSION, "org.helloidea.openremoteplay");
    if (!SDL_Init(SDL_INIT_VIDEO)) return fail(SDL_GetError());
    const struct Quit { ~Quit() { SDL_Quit(); } } quit;
    // Without sound or controllers there's still a picture.
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) SDL_Log("no sound: %s", SDL_GetError());
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) SDL_Log("no controllers: %s", SDL_GetError());
    chooseLanguage();
    if (setup) {
        useTerminal(true);
        try {
            if (!setUp()) return 1;
        } catch (const std::exception& e) {
            return fail(e.what());
        }
    }
    try {
        Backend backend;
        return App(backend, options).run();
    } catch (const std::exception& e) {
        return fail(e.what());
    }
}
