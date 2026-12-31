// Goes through every screen in both languages, with a console that only this
// test plays, and photographs each. Nothing goes out on the network.
//   screens_test CLIP [FOLDER]
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "../../core/tests/check.h"
#include "app.h"
#include "config.h"
#include "rp/language.h"
#include "video.h"

using namespace rp;

namespace {

std::vector<Bytes> clip;
std::string folder, keep;  // for the pictures, and in the place of the home folder

struct Fake : Backend {
    std::atomic<int> state{1};  // 0 isn't there, 1 is on, 2 rests
    std::atomic<int> sessions{0}, living{0}, wakes{0}, limited{0}, pages{0};
    std::atomic<int> rests{0};
    std::atomic<unsigned> target{15000}, enough{0}, buttons{0};
    std::atomic<bool> stuck{false}, silent{false};
    std::atomic<int> ending{-1};  // how the running session should end
    std::mutex mutex;
    StreamSettings last;

    static Console console(PowerState s) {
        Console c;
        c.state = s;
        c.address = "192.0.2.1";
        c.id = "0123456789AB";
        c.name = "PS5-リビング";
        return c;
    }
    std::vector<Console> search(const std::string& address, unsigned ms) override {
        SDL_Delay(ms > 1000 ? 120 : 20);
        if (state == 0) return {};
        std::vector<Console> out = {console(state == 1 ? PowerState::Ready : PowerState::Standby)};
        if (address.empty()) {
            out.push_back(console(PowerState::Standby));
            out[1].address = "192.0.2.77";
            out[1].id = "BA9876543210";
            out[1].name = "PS5-077";
        }
        return out;
    }
    void wake(const std::string&, const std::string& key) override {
        CHECK(key == "abcd1234");
        if (++wakes >= 2) state = 1;
    }
    RegisterResult registerWith(const std::string& address, const AccountId& account, const std::string& pin) override {
        CHECK(address == "192.0.2.1" && account[0] == 7);
        SDL_Delay(150);
        RegisterResult r;
        if (pin != "12345678") {
            r.error = RegisterError::Refused;
            return r;
        }
        r.credentials.registKey = "abcd1234";
        r.credentials.sessionKey[0] = 9;
        r.credentials.name = "from the console";
        return r;
    }
    AccountId accountFrom(const std::string& address) override {
        SDL_Delay(100);
        if (address.find("code=good") == std::string::npos) throw std::runtime_error(say("Not this one", "これではありません"));
        return {7};
    }
    bool openPage(const char* url) override { return ++pages, std::string(url).rfind("https://auth.api.sony", 0) == 0; }
    bool atHome(const std::string&) override { return true; }
    std::unique_ptr<Stream> play(const std::string&, const Credentials&, const StreamSettings& s, SessionListener& l) override;
};

struct FakeStream : Stream {
    FakeStream(Fake& f, SessionListener& l, const StreamSettings& s) : fake(f), listener(l), settings(s) {
        ++fake.sessions;
        CHECK(++fake.living == 1);  // the console takes only one at a time
    }
    ~FakeStream() override { stop(); --fake.living; }
    void start() override {
        thread = std::thread([this] {
            SDL_Delay(100);
            if (!fake.silent) {
                listener.onConnected();
                SDL_Delay(100);
                listener.onVideoFormat(1280, 720, {});
            }
            for (size_t i = 0; !over && fake.ending < 0; ++i) {
                if (!fake.silent) listener.onVideoFrame({clip[i % clip.size()].data(), clip[i % clip.size()].size(), i % clip.size() == 0, {}});
                bytes += 25000;
                SDL_Delay(16);
            }
            const int how = fake.ending.exchange(-1);
            listener.onEnded(over ? Ending::Stopped : static_cast<Ending>(how), "a test");
        });
    }
    void stop() override {
        over = true;
        if (thread.joinable()) thread.join();
    }
    void setPad(const PadState& pad) override { fake.buttons = pad.buttons; }
    void limit(unsigned kbps) override { fake.limited = static_cast<int>(kbps); }
    void restAtTheEnd() override { ++fake.rests; }
    Statistics statistics() const override {
        Statistics s;
        s.bytes = bytes;
        s.targetKbps = fake.target;
        s.enoughKbps = settings.thrifty ? fake.enough.load() : 0;
        s.stuck = settings.thrifty && fake.stuck;
        return s;
    }
    Fake& fake;
    SessionListener& listener;
    const StreamSettings settings;
    std::atomic<bool> over{false};
    std::atomic<uint64_t> bytes{0};
    std::thread thread;
};

std::unique_ptr<Stream> Fake::play(const std::string& address, const Credentials& c, const StreamSettings& s, SessionListener& l) {
    CHECK(address == "192.0.2.1" && c.registKey == "abcd1234");
    const std::lock_guard<std::mutex> lock(mutex);
    last = s;
    return std::make_unique<FakeStream>(*this, l, s);
}

struct Tester {
    Fake fake;
    std::unique_ptr<App> app;
    int photos = 0;
    std::string prefix;

    template <typename F>
    bool until(F f, int ms = 8000) {
        for (const auto end = SDL_GetTicks() + static_cast<Uint64>(ms); SDL_GetTicks() < end;) {
            app->step(20);
            if (f()) {
                app->step(0);
                return true;
            }
        }
        return false;
    }
    void rest(int ms) { until([] { return false; }, ms); }
    void press(SDL_Scancode code, SDL_Keymod mod = SDL_KMOD_NONE) {
        for (const bool down : {true, false}) {
            SDL_Event e{};
            e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            e.key.windowID = SDL_GetWindowID(app->window());
            e.key.scancode = code;
            e.key.key = SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, true);
            e.key.mod = mod;
            e.key.down = down;
            SDL_PushEvent(&e);
        }
        for (int i = 0; i < 4; ++i) app->step(0);
    }
    void type(const char* text) {
        SDL_Event e{};
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.windowID = SDL_GetWindowID(app->window());
        e.text.text = text;
        SDL_PushEvent(&e);
        for (int i = 0; i < 3; ++i) app->step(0);
    }
    void moveTo(Point p) {
        // Events are in the window's own units, and boxes in the canvas's.
        const float by = app->ui().c.scale() / SDL_GetWindowPixelDensity(app->window());
        for (int i = 0; i < 2; ++i) {
            SDL_Event e{};
            e.type = SDL_EVENT_MOUSE_MOTION;
            e.motion.windowID = SDL_GetWindowID(app->window());
            e.motion.x = p.x * by + float(i);
            e.motion.y = p.y * by;
            e.motion.xrel = 20;
            SDL_PushEvent(&e);
        }
        app->step(0);
    }
    bool click(const std::string& name) {
        const Box* const b = app->ui().find(name);
        if (!b) {
            std::fprintf(stderr, "no button \"%s\"\n", name.c_str());
            return false;
        }
        const Point p = b->middle();
        moveTo(p);
        const float by = app->ui().c.scale() / SDL_GetWindowPixelDensity(app->window());
        for (const bool down : {true, false}) {
            SDL_Event e{};
            e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.windowID = SDL_GetWindowID(app->window());
            e.button.button = SDL_BUTTON_LEFT;
            e.button.down = down;
            e.button.x = p.x * by;
            e.button.y = p.y * by;
            SDL_PushEvent(&e);
        }
        for (int i = 0; i < 4; ++i) app->step(0);
        return true;
    }
    void photo(const std::string& name) {
        app->step(0);
        SDL_Surface* const s = app->photograph();
        CHECK(s != nullptr && app->ui().c.unwritten() == 0);
        if (s && !folder.empty()) {
            const auto number = std::to_string(100 + ++photos).substr(1);
            CHECK(SDL_SavePNG(s, (folder + "/" + prefix + "-" + number + "-" + name + ".png").c_str()));
        }
        SDL_DestroySurface(s);
    }
    void open(App::Options o = {}) {
        app.reset();
        o.full = false;
        app = std::make_unique<App>(fake, o);
    }
};

void registering(Tester& t) {
    const bool ja = language() == Language::Japanese;
    t.open();
    CHECK(t.app->page() == App::Page::Welcome);
    t.photo("welcome");
    t.press(SDL_SCANCODE_RETURN);
    CHECK(t.app->page() == App::Page::SignIn);
    t.photo("sign-in");
    CHECK(t.click(ja ? "ソニーのサインインのページを開く" : "Open Sony's sign-in page") && t.fake.pages == 1);
    t.type("https://remoteplay.dl.playstation.net/remoteplay/redirect?code=bad&cid=0123456789abcdef0123456789abcdef0123456789");
    CHECK(t.click(ja ? "次へ" : "Next"));
    CHECK(t.until([&] { return t.app->message() == say("Not this one", "これではありません"); }));
    t.photo("sign-in-refused");
    SDL_SetClipboardText(" https://remoteplay.dl.playstation.net/remoteplay/redirect?code=good&cid=1\n");
    t.press(SDL_SCANCODE_V, SDL_KMOD_CTRL);
    CHECK(t.until([&] { return t.app->page() == App::Page::Find; }));
    t.photo("looking");
    CHECK(t.until([&] { return t.app->message().empty(); }));
    t.photo("found");
    t.fake.state = 0;
    CHECK(t.click(ja ? "もう一度探す" : "Look again"));
    CHECK(t.until([&] { return t.app->message().find(ja ? "見つかりません" : "No PS5") != std::string::npos; }));
    t.type("192.0.2.300");
    t.press(SDL_SCANCODE_RETURN);
    CHECK(t.app->page() == App::Page::Find);
    t.press(SDL_SCANCODE_BACKSPACE);
    t.photo("not-found");
    t.press(SDL_SCANCODE_ESCAPE);
    CHECK(t.app->page() == App::Page::Welcome);
    t.fake.state = 1;
    t.press(SDL_SCANCODE_RETURN);
    CHECK(t.until([&] { return t.app->page() == App::Page::Find && t.app->message().empty(); }));
    CHECK(t.click(std::string("PS5-リビング  192.0.2.1  ") + (ja ? "起動中" : "On")));
    CHECK(t.app->page() == App::Page::Number);
    t.type("1234 ");
    t.photo("number");
    t.type("５６７９");  // as a Japanese keyboard types them
    t.press(SDL_SCANCODE_RETURN);
    CHECK(t.until([&] { return t.app->message() == describe(RegisterError::Refused); }));
    t.photo("number-refused");
    t.press(SDL_SCANCODE_BACKSPACE);
    CHECK(t.click("8"));
    // Nowhere to keep it: it says so and goes on
    const auto place = std::filesystem::path(std::filesystem::u8path(keep)) / ".config/open-remoteplay/console.json.new";
    std::filesystem::create_directories(place);
    CHECK(t.click(ja ? "登録する" : "Set up"));
    CHECK(t.until([&] { return t.app->message().find("console.json") != std::string::npos; }) && t.app->page() == App::Page::Number);
    std::filesystem::remove_all(place);
    CHECK(t.click(ja ? "登録する" : "Set up"));
    CHECK(t.until([&] { return t.app->page() == App::Page::Home; }));
    const auto c = loadConfig();
    CHECK(c && c->id == "0123456789AB" && c->console.name == "PS5-リビング" && c->console.sessionKey[0] == 9);
}

void home(Tester& t) {
    const bool ja = language() == Language::Japanese;
    const std::string words = ja ? "全画面で遊ぶ" : "Play on the full screen";
    t.rest(300);
    t.photo("home");
    const bool full = t.app->settings().full;
    CHECK(t.click(words) && t.app->settings().full != full && loadSettings().full != full);
    CHECK(t.click(words) && t.app->settings().full == full);
    t.fake.state = 2;
    t.press(SDL_SCANCODE_UP);
    t.press(SDL_SCANCODE_RIGHT);
    t.press(SDL_SCANCODE_LEFT);
    CHECK(t.click(ja ? "キーの割り当て" : "Keys") && t.app->page() == App::Page::Keys);
    t.photo("keys");
    t.press(SDL_SCANCODE_ESCAPE);
    CHECK(t.app->page() == App::Page::Home);
    CHECK(t.click(ja ? "最小" : "Least") && t.app->settings().kbps == 2000);
    t.rest(300);
    t.press(SDL_SCANCODE_DOWN);
    t.photo("home-resting-least");
    const auto kept = loadSettings();
    CHECK(kept.kbps == 2000);
    CHECK(t.click(ja ? "標準" : "Standard"));
    t.fake.state = 0;
    t.press(SDL_SCANCODE_ESCAPE);
    t.open();
    t.rest(300);
    t.photo("home-missing");
    // As small as it goes, and like a large television
    SDL_SetWindowSize(t.app->window(), 480, 320);
    t.rest(200);
    t.photo("home-small");
    SDL_SetWindowSize(t.app->window(), 1900, 1060);
    t.rest(200);
    t.photo("home-large");
    SDL_SetWindowSize(t.app->window(), 1120, 700);
    t.rest(200);
}

void playing(Tester& t) {
    const bool ja = language() == Language::Japanese;
    const auto start = [&] { return t.click(say("Play", "遊ぶ")); };
    // Not there, and then resting
    CHECK(start() && t.app->page() == App::Page::Play);
    CHECK(t.until([&] { return t.app->failed(); }));
    t.photo("play-not-found");
    t.fake.state = 2;
    t.fake.wakes = 0;
    CHECK(t.click(ja ? "もう一度" : "Try again"));
    CHECK(t.until([&] { return t.fake.wakes > 0; }));
    t.photo("play-waking");
    CHECK(t.until([&] { return t.app->playing(); }, 12000));
    t.rest(200);
    t.photo("play-begins");
    CHECK(t.fake.last.bitrateKbps == 15000 && !t.fake.last.thrifty);

    // The panel, by key
    t.rest(2100);
    t.press(SDL_SCANCODE_F1);
    CHECK(t.app->panelShown());
    t.photo("panel");
    t.press(SDL_SCANCODE_LEFT);
    t.press(SDL_SCANCODE_RETURN);  // Saver, which goes on without a break
    CHECK(t.app->settings().kbps == 8000 && t.fake.limited == 8000 && t.fake.sessions == 1);
    CHECK(t.click(say("Always show data use", "通信量をいつも小さく出す")) && t.app->settings().meter);
    t.fake.target = 3000;  // the line gets narrow
    t.rest(1200);
    t.photo("panel-narrow");
    t.press(SDL_SCANCODE_F1);
    CHECK(!t.app->panelShown());
    t.photo("meter");
    t.fake.target = 8000;
    t.rest(1200);
    t.fake.target = 3000;
    t.rest(1200);
    t.photo("badge-narrow");
    t.fake.target = 15000;

    // More takes another session, behind the last picture
    t.moveTo({200, 300});
    CHECK(t.app->panelShown());
    CHECK(t.click(say("Least", "最小")));
    t.rest(60);
    t.photo("changing");
    CHECK(t.until([&] { return t.fake.sessions == 2 && t.app->playing(); }));
    CHECK(t.fake.last.thrifty && t.fake.last.bitrateKbps == 2500 && t.fake.last.packetSize == 400);
    t.fake.enough = 1500;
    CHECK(t.until([&] { return t.app->settings().enoughKbps == 1500; }) && loadSettings().enoughKbps == 1500);
    // It needs a new session to get enough again, and that only once in two minutes
    t.fake.stuck = true;
    CHECK(t.until([&] { return t.fake.sessions == 3 && t.app->playing(); }));
    CHECK(t.fake.last.bitrateKbps == 1725 && t.fake.last.enoughKbps == 1500);
    t.rest(2500);
    CHECK(t.fake.sessions == 3 && t.app->playing());
    t.fake.stuck = false;

    // The connection breaks: it comes back by itself
    t.fake.ending = static_cast<int>(Ending::Lost);
    CHECK(t.until([&] { return !t.app->playing(); }));
    CHECK(t.until([&] { return t.fake.sessions == 4 && t.app->playing(); }));
    // The console is turned off: it says so
    t.fake.ending = static_cast<int>(Ending::ConsoleEnded);
    CHECK(t.until([&] { return t.app->failed(); }));
    t.photo("play-ended");
    // Leaving while it's still connecting
    t.fake.silent = true;
    t.press(SDL_SCANCODE_RETURN);
    CHECK(t.until([&] { return t.fake.sessions == 5; }));
    t.rest(100);
    t.photo("play-connecting");
    t.press(SDL_SCANCODE_ESCAPE);
    CHECK(t.app->page() == App::Page::Home);
    t.fake.silent = false;
    // At once again, while the last one still ends
    CHECK(start() && t.until([&] { return t.app->playing(); }));
    t.press(SDL_SCANCODE_ESCAPE);
    CHECK(t.app->page() == App::Page::Home);
}

void controller(Tester& t) {
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    const auto id = SDL_AttachVirtualJoystick(&d);
    SDL_Joystick* const stick = SDL_OpenJoystick(id);
    if (!stick) {
        std::fprintf(stderr, "no virtual controller here: %s\n", SDL_GetError());
        return;
    }
    const auto hold = [&](SDL_GamepadButton b, bool down) {
        SDL_SetJoystickVirtualButton(stick, b, down);
        t.rest(60);
    };
    const auto push = [&](SDL_GamepadButton b) { hold(b, true); hold(b, false); };
    t.open();
    t.rest(300);
    SDL_Log("the window is %s", SDL_GetKeyboardFocus() ? "in front" : "behind");
    push(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    t.photo("home-by-controller");
    push(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    hold(SDL_GAMEPAD_BUTTON_SOUTH, true);  // still held when the game begins
    CHECK(t.until([&] { return t.app->playing(); }));
    t.rest(100);
    CHECK(t.fake.buttons == 0);
    hold(SDL_GAMEPAD_BUTTON_SOUTH, false);
    hold(SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(t.fake.buttons == Cross);
    hold(SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(t.fake.buttons == 0);
    hold(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true);
    hold(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, true);
    push(SDL_GAMEPAD_BUTTON_START);
    CHECK(t.app->panelShown() && t.fake.buttons == 0);
    hold(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, false);
    hold(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, false);
    push(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    t.photo("panel-by-controller");
    push(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    push(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    push(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    push(SDL_GAMEPAD_BUTTON_SOUTH);  // Stop playing
    CHECK(t.app->page() == App::Page::Home);
    SDL_CloseJoystick(stick);
    SDL_DetachVirtualJoystick(id);
}

// A picture that can't be decoded mustn't leave the screen standing still for good.
void recovering() {
    std::atomic<int> pictures{0};
    Video v(Codec::Hevc, [&] { ++pictures; });
    const auto give = [&](const Bytes& b, bool key) { return v.submit({b.data(), b.size(), key, {}}); };
    const auto comes = [&](int before) {
        for (int i = 0; i < 300 && pictures <= before; ++i) SDL_Delay(10);
        return pictures > before;
    };
    CHECK(give(clip[0], true) && comes(0));
    Bytes broken = {0, 0, 0, 1, 2, 1};  // a picture's beginning, and then nothing that makes sense
    broken.resize(400, 0xff);
    CHECK(give(broken, false));
    bool refused = false;
    for (int i = 0; i < 100 && !refused; ++i) {
        SDL_Delay(10);
        refused = !give(broken, false);
    }
    CHECK(refused && !give(clip[1], false) && !give(clip[2], false));  // until there's a whole one
    int before = pictures;
    CHECK(give(clip[0], true) && comes(before));
    before = pictures;
    CHECK(give(clip[1], false) && comes(before));
    // More at once than it can take: some are refused, and it goes on.
    int taken = 0;
    for (size_t i = 0; i < 60; ++i) taken += give(clip[0], true);
    SDL_Delay(500);
    before = pictures;
    CHECK(taken < 60 && give(clip[0], true) && comes(before));
}

// The other languages: that there are fonts for them, no letter is missing, and to see whether the words fit.
void languages() {
    const std::pair<const char*, Language> all[] = {
        {"zh-Hans", Language::ChineseSimplified}, {"zh-Hant", Language::ChineseTraditional}, {"ko", Language::Korean},
        {"de", Language::German}, {"fr", Language::French}, {"es", Language::Spanish}, {"pt", Language::Portuguese}, {"it", Language::Italian}};
    for (const auto& [name, l] : all) {
        setLanguage(l);
        Tester t;
        t.prefix = name;
        t.open();
        if (language() != l) {  // no font for it, so it's in English
#ifdef __linux__
            CHECK(language() == l);
#endif
            std::fprintf(stderr, "no font for %s here\n", name);
            continue;
        }
        t.rest(300);
        t.photo("home");
        SDL_SetWindowSize(t.app->window(), 480, 320);
        t.rest(200);
        t.photo("home-small");
        SDL_SetWindowSize(t.app->window(), 1120, 700);
        t.rest(200);
        CHECK(t.click(say("Keys", "")));
        t.photo("keys");
        t.press(SDL_SCANCODE_ESCAPE);
        CHECK(t.click(say("Set up again", "")));
        t.rest(200);
        t.photo("set-up");
        t.press(SDL_SCANCODE_ESCAPE);
        if (t.app->page() != App::Page::Home) t.press(SDL_SCANCODE_ESCAPE);
        CHECK(t.click(say("Play", "")) && t.until([&] { return t.app->playing(); }));
        t.press(SDL_SCANCODE_F1);
        t.rest(200);
        t.photo("panel");
        CHECK(t.click(say("Put the PS5 in rest mode and stop", "")) && t.fake.rests == 1 && t.app->page() == App::Page::Home);
        for (int i = 0; i < 2 && t.app->page() != App::Page::Home; ++i) t.press(SDL_SCANCODE_ESCAPE);  // the panel first
        t.fake.state = 0;
        CHECK(t.app->page() == App::Page::Home && t.click(say("Play", "")));
        CHECK(t.until([&] { return t.app->ui().find(say("Try again", "")) != nullptr; }));
        t.photo("not-found");
    }
}

// As from a script: it plays at once, and quits after that.
void byArguments(Tester& t) {
    App::Options o;
    o.play = true;
    o.stream = StreamSettings();
    o.stream->bitrateKbps = 7000;
    o.stream->codec = Codec::Hevc;
    t.open(o);
    CHECK(t.app->page() == App::Page::Play);
    CHECK(t.until([&] { return t.app->playing(); }));
    CHECK(t.fake.last.bitrateKbps == 7000);
    t.press(SDL_SCANCODE_ESCAPE);
    CHECK(!t.app->step(0) && t.app->run() == 0);
    t.app.reset();
    CHECK(t.fake.living == 0);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::ifstream in(argv[1], std::ios::binary);
    const Bytes all((std::istreambuf_iterator<char>(in)), {});
    for (size_t i = 0; i < all.size(); ++i) {
        // Each picture begins with a delimiter.
        if (i + 4 < all.size() && all[i] == 0 && all[i + 1] == 0 && all[i + 2] == 0 && all[i + 3] == 1 && all[i + 4] >> 1 == 35) clip.emplace_back();
        if (clip.empty()) break;
        clip.back().push_back(all[i]);
    }
    if (clip.size() < 10) return std::fprintf(stderr, "no clip\n"), 2;
    if (argc > 2) std::filesystem::create_directories(folder = argv[2]);
    // A window that isn't in front gets nothing from a controller, as it should be. But on CI's Mac no window is.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) return std::fprintf(stderr, "%s\n", SDL_GetError()), 1;
    recovering();
    for (const auto l : {Language::Japanese, Language::English}) {
        // Never the settings of whoever runs this.
        const auto home_ = std::filesystem::temp_directory_path() / ("remoteplay-test-" + std::to_string(SDL_GetPerformanceCounter()));
        std::filesystem::create_directories(home_);
#ifdef _WIN32
        _wputenv_s(L"HOME", home_.c_str());
#else
        setenv("HOME", home_.c_str(), 1);
#endif
        keep = home_.u8string();
        setLanguage(l);
        {
            Tester t;
            t.prefix = l == Language::Japanese ? "ja" : "en";
            registering(t);
            CHECK(language() == l);
            home(t);
            playing(t);
            controller(t);
            byArguments(t);
        }
        if (l == Language::English) languages();
        std::error_code ignored;
        std::filesystem::remove_all(home_, ignored);
    }
    SDL_Quit();
    return finish();
}
