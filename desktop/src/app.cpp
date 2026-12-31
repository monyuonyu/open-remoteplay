#include "app.h"

extern "C" {
#include <libavutil/frame.h>
}

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <stdexcept>

#include "../../core/src/text.h"
#include "account.h"
#include "rp/language.h"

namespace rp {
namespace {

// What a picture may cost, and how that's put. The same as on Android.
struct Quality {
    unsigned kbps;
    const char *english, *japanese, *detail, *detailJapanese;
};
constexpr Quality kQualities[] = {
    {StreamSettings::kLeastKbps, "Least", "最小", "Keeps finding the least data that still plays", "遊べるぎりぎりまで、自動で減らし続けます"},
    {8000, "Saver", "節約", "Up to 8 Mbps", "8 Mbps まで"},
    {15000, "Standard", "標準", "Up to 15 Mbps", "15 Mbps まで"},
    {StreamSettings::kMostKbps, "High", "高画質", "The best picture, the soonest. For playing at home", "いちばんきれいで、いちばん速い。家の中向き"},
};
constexpr Uint64 kNever = ~Uint64{0};

std::vector<std::string> qualityNames() {
    std::vector<std::string> out;
    for (const auto& q : kQualities) out.push_back(say(q.english, q.japanese));
    return out;
}

int qualityOf(unsigned kbps) {
    for (size_t i = 0; i < std::size(kQualities); ++i)
        if (kQualities[i].kbps == kbps) return static_cast<int>(i);
    return -1;
}

std::string speedText(int kbps) {
    char s[32];
    std::snprintf(s, sizeof s, "%.1f Mbps", kbps / 1000.0);
    return s;
}

std::string amountText(uint64_t bytes) {
    char s[32];
    if (bytes < 1000000000) std::snprintf(s, sizeof s, "%d MB", static_cast<int>(bytes / 1000000));
    else std::snprintf(s, sizeof s, "%.2f GB", static_cast<double>(bytes) / 1e9);
    return s;
}

bool isAddress(const std::string& s) {
    int parts = 0;
    for (size_t at = 0; at <= s.size(); ++parts) {
        const auto end = std::min(s.find('.', at), s.size());
        unsigned value = 0;
        if (end - at > 3 || !text::parseWhole(std::string_view(s).substr(at, end - at), value) || value > 255) return false;
        at = end + 1;
    }
    return parts == 4;
}

std::string keyName(SDL_Scancode code) {
    // By where they are: another layout has other letters there.
    const char* const name = SDL_GetKeyName(SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, false));
    return name && *name ? name : SDL_GetScancodeName(code);
}

}  // namespace

App::App(Backend& backend, Options options)
    : backend_(backend), options_(std::move(options)), settings_(loadSettings()), config_(loadConfig()), account_(loadAccount()),
      fixed_(options_.stream), event_(SDL_RegisterEvents(1)) {
    if (config_ && !options_.address.empty()) config_->address = options_.address;
    // On Windows a window is as large as its pixels, elsewhere the system enlarges it.
    const float content = std::max(1.f, SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()));
    SDL_Rect room{0, 0, 1280, 720};
    SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &room);
    const int w = std::min(static_cast<int>(1120 * content), std::max(640, room.w * 9 / 10));
    const int h = std::min(static_cast<int>(700 * content), std::max(400, room.h * 9 / 10));
    window_ = SDL_CreateWindow("open-remoteplay", w, h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    renderer_ = window_ ? SDL_CreateRenderer(window_, nullptr) : nullptr;
    if (!renderer_) {
        const std::string why = SDL_GetError();
        SDL_DestroyWindow(window_);
        throw std::runtime_error(why);
    }
    SDL_SetWindowMinimumSize(window_, 480, 320);
    // Pictures are drawn as they come; waiting for the display would add delay.
    SDL_SetRenderVSync(renderer_, 0);
    canvas_ = std::make_unique<Canvas>(renderer_);
    if (!canvas_->canWrite(language())) setLanguage(Language::English);
    ui_ = std::make_unique<Ui>(*canvas_);
    SDL_AddEventWatch(whileResizing, this);
    show(config_ ? Page::Home : Page::Welcome);
    if (options_.play && config_) play();
}

App::~App() {
    SDL_RemoveEventWatch(whileResizing, this);
    SDL_HideWindow(window_);  // what still has to end does so out of sight
    if (link_) link_->stop();
    link_.reset();
    for (auto& j : jobs_) j.thread.join();
    SDL_DestroyTexture(video_);
    ui_.reset();
    canvas_.reset();
    SDL_DestroyRenderer(renderer_);
    SDL_DestroyWindow(window_);
}

// While a window is being resized, some systems don't let go of the loop below.
bool App::whileResizing(void* self, SDL_Event* e) {
    if (e->type == SDL_EVENT_WINDOW_EXPOSED && e->window.data1 == 1) static_cast<App*>(self)->draw();
    return true;
}

int App::run() {
    while (step(1000)) {}
    return code_;
}

// --- Other threads -----------------------------------------------------------

void App::wake() {
    if (told_.exchange(true)) return;
    SDL_Event e{};
    e.type = event_;
    SDL_PushEvent(&e);
}

void App::run(std::function<std::function<void()>()> job) {
    for (auto j = jobs_.begin(); j != jobs_.end();) {
        if (*j->over) {
            j->thread.join();
            j = jobs_.erase(j);
        } else {
            ++j;
        }
    }
    auto over = std::make_shared<std::atomic<bool>>(false);
    jobs_.push_back({std::thread([this, over, job = std::move(job)] {
        std::function<void()> done;
        try {
            done = job();
        } catch (const std::exception& e) {
            done = [this, why = std::string(e.what())] { message_ = why; };
        }
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            done_.push_back(std::move(done));
        }
        wake();
        *over = true;
    }), over});
}

void App::work(const std::string& message, std::function<std::function<void()>()> job) {
    message_ = message;
    busy_ = true;
    run([this, visit = visit_, job = std::move(job)]() -> std::function<void()> {
        std::function<void()> done;
        std::string why;
        try {
            done = job();
        } catch (const std::exception& e) {
            why = e.what();
        }
        return [this, visit, done, why] {
            if (visit != visit_) return;
            busy_ = false;
            message_ = why;
            if (done) done();
        };
    });
}

// --- The loop ----------------------------------------------------------------

int App::nextTime(Uint64 now) const {
    Uint64 at = kNever;
    if (page_ == Page::Home) at = std::min(at, lookAt_);
    if (page_ == Page::Play) {
        if (steps_.visible() && !steps_.failed()) at = std::min(at, now + 33);
        if (playing_) at = std::min(at, secondAt_);
        for (const auto t : {panelUntil_, badgeUntil_, cursorUntil_})
            if (t) at = std::min(at, t);
        // While the badge fades
        if (badgeUntil_ && badgeUntil_ != kNever && badgeUntil_ < now + 600) at = std::min(at, now + 33);
    }
    return at == kNever ? -1 : at <= now ? 0 : static_cast<int>(std::min<Uint64>(at - now, 60000));
}

bool App::step(int waitMs) {
    const int next = nextTime(SDL_GetTicks());
    if (next >= 0) waitMs = std::min(waitMs, next);
    SDL_Event e;
    const auto acted = [&] { return input_.pressed || input_.released || input_.go != Go::None; };
    if (SDL_WaitEventTimeout(&e, dirty_ ? 0 : waitMs)) {
        do handle(e);
        while (!acted() && SDL_PollEvent(&e));
    }
    std::vector<std::function<void()>> done;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        done.swap(done_);
    }
    for (const auto& d : done) {
        try {
            d();
        } catch (const std::exception& e) {
            message_ = e.what();  // such as a disk that's full
        }
        dirty_ = true;
    }
    const auto now = SDL_GetTicks();
    if (page_ == Page::Home && now >= lookAt_ && !looking_) look();
    if (page_ == Page::Play) {
        hear();
        if (playing_ && now >= secondAt_) second();
        if (panelUntil_ && now >= panelUntil_) hidePanel();
        if (badgeUntil_ && now >= badgeUntil_) badgeUntil_ = 0, dirty_ = true;
        if (badgeUntil_ && badgeUntil_ != kNever && badgeUntil_ < now + 600) dirty_ = true;
        if (cursorUntil_ && now >= cursorUntil_) {
            cursorUntil_ = 0;
            SDL_HideCursor();
        }
        sendPad();
        if (steps_.visible() && !steps_.failed()) dirty_ = true;
    }
    const bool act = acted();
    if (act || dirty_) {
        dirty_ = false;
        draw();
        if (act) dirty_ = true;  // to show what it changed
        input_ = {input_.mouse, false, false, Go::None};
    }
    return running_;
}

void App::handle(const SDL_Event& event) {
    SDL_Event e = event;
    if (e.type == event_) {
        told_ = false;
        return;
    }
    pad_.handle(e);
    SDL_ConvertEventToRenderCoordinates(renderer_, &e);
    const float scale = canvas_->scale();
    switch (e.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: running_ = false; break;
        case SDL_EVENT_WINDOW_EXPOSED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: dirty_ = true; break;
        case SDL_EVENT_RENDER_DEVICE_RESET:
        case SDL_EVENT_RENDER_TARGETS_RESET:
            canvas_->forget();
            SDL_DestroyTexture(video_);
            video_ = nullptr;
            dirty_ = true;
            break;
        case SDL_EVENT_MOUSE_MOTION: {
            input_.mouse = {e.motion.x / scale, e.motion.y / scale};
            if (page_ != Page::Play || steps_.visible()) {
                dirty_ = true;
                break;
            }
            // Not when it's only been bumped into.
            moved_.x += std::abs(e.motion.xrel);
            moved_.y += std::abs(e.motion.yrel);
            if (moved_.x + moved_.y < 12) break;
            if (!cursorUntil_) SDL_ShowCursor();
            cursorUntil_ = SDL_GetTicks() + 3000;
            if (!panelKeys_) showPanel(false);
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            input_.mouse = {e.button.x / scale, e.button.y / scale};
            if (e.button.button != SDL_BUTTON_LEFT) break;
            (e.button.down ? input_.pressed : input_.released) = true;
            if (panelUntil_ && !panelKeys_) panelUntil_ = SDL_GetTicks() + 6000;
            break;
        case SDL_EVENT_KEY_DOWN: key(e.key); break;
        case SDL_EVENT_TEXT_INPUT: type(e.text.text); break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
            const auto b = e.gbutton.button;
            if (page_ == Page::Play && playing_ && !steps_.visible()) {
                constexpr uint32_t kPanel = L1 | R1 | rp::Options;
                if ((pad_.state().buttons & kPanel) == kPanel) {
                    panelKeys_ ? hidePanel() : showPanel(true);
                    break;
                }
                if (!panelKeys_) break;
            }
            go(b == SDL_GAMEPAD_BUTTON_DPAD_LEFT ? Go::Left : b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT ? Go::Right
               : b == SDL_GAMEPAD_BUTTON_DPAD_UP ? Go::Up : b == SDL_GAMEPAD_BUTTON_DPAD_DOWN ? Go::Down
               : b == SDL_GAMEPAD_BUTTON_SOUTH ? Go::Accept : b == SDL_GAMEPAD_BUTTON_EAST ? Go::Back : Go::None);
            break;
        }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            if (e.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTX && e.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTY) break;
            const auto s = pad_.state();
            const auto far = [](int v) { return v < -20000 ? -1 : v > 20000 ? 1 : 0; };
            const int x = far(s.leftX), y = far(s.leftY), way = x ? x : y * 2;
            if (std::abs(s.leftX) > 12000 && !way) break;  // on its way back: not another push yet
            if (way == stick_) break;
            stick_ = way;
            if (page_ == Page::Play && !steps_.visible() && !panelKeys_) break;
            go(way == -1 ? Go::Left : way == 1 ? Go::Right : way == -2 ? Go::Up : way == 2 ? Go::Down : Go::None);
            break;
        }
        default: break;
    }
}

void App::key(const SDL_KeyboardEvent& e) {
    const bool command = (e.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
    if (e.scancode == SDL_SCANCODE_F11) {
        if (!e.repeat) setFull(!(SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN));
        return;
    }
    if (page_ == Page::Play && !steps_.visible()) {
        if (e.scancode == SDL_SCANCODE_F1 && !e.repeat) {
            panelKeys_ ? hidePanel() : showPanel(true);
            return;
        }
        if (!panelKeys_) {
            if (e.scancode == SDL_SCANCODE_ESCAPE && !e.repeat) leave();
            return;
        }
    }
    if (command && e.scancode != SDL_SCANCODE_ESCAPE) {
        if (e.key == SDLK_V && !e.repeat) paste();
        return;
    }
    switch (e.scancode) {
        case SDL_SCANCODE_LEFT: return go(Go::Left);
        case SDL_SCANCODE_RIGHT: return go(Go::Right);
        case SDL_SCANCODE_UP: return go(Go::Up);
        case SDL_SCANCODE_DOWN: return go(Go::Down);
        case SDL_SCANCODE_TAB: return go(e.mod & SDL_KMOD_SHIFT ? Go::Previous : Go::Next);
        case SDL_SCANCODE_BACKSPACE:
            erase();
            return;
        case SDL_SCANCODE_ESCAPE:
            if (!e.repeat) go(Go::Back);
            return;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
        case SDL_SCANCODE_SPACE:
            if (e.repeat) return;
            // After typing, it's what was typed that's meant.
            if (page_ == Page::Number && number_.size() == 8 && !ui_->usingKeys) return registerConsole();
            if (page_ == Page::Number && !ui_->usingKeys) return;
            if (page_ == Page::Find && !ui_->usingKeys && !typedAddress_.empty()) {
                if (isAddress(typedAddress_)) useAddress();
                return;
            }
            if (page_ == Page::SignIn && !ui_->usingKeys && !url_.empty()) return signIn();
            return go(Go::Accept);
        default: return;
    }
}

void App::go(Go way) {
    input_.go = way;
    if (way != Go::Back) return;
    switch (page_) {
        case Page::Play: panelKeys_ ? hidePanel() : leave(); break;
        case Page::SignIn:
        case Page::Find: show(config_ ? Page::Home : Page::Welcome); break;
        case Page::Number: show(Page::Find); break;
        case Page::Keys: show(Page::Home); break;
        default: break;
    }
}

// --- What changes ------------------------------------------------------------

void App::show(Page page, const std::string& message) {
    page_ = page;
    message_ = message;
    busy_ = false;
    ++visit_;
    dirty_ = true;
    number_.clear();
    url_.clear();
    typedAddress_.clear();
    if (page == Page::Home) {
        power_ = Power::Unknown;
        lookAt_ = 0;
        looking_ = false;
    }
    // Not while playing: a Japanese keyboard would hold back what's typed.
    if (page == Page::SignIn || page == Page::Find || page == Page::Number) SDL_StartTextInput(window_);
    else SDL_StopTextInput(window_);
    if (page == Page::Find) findConsoles();
    if (page == Page::Play) return;
    SDL_EnableScreenSaver();
    SDL_ShowCursor();
    cursorUntil_ = 0;
}

void App::begin() { show(account_ ? Page::Find : Page::SignIn); }

void App::save() {
    try {
        saveSettings(settings_);
    } catch (const std::exception& e) {
        SDL_Log("%s", e.what());
    }
}

void App::setFull(bool full) {
    SDL_SetWindowFullscreen(window_, full);
    if (page_ == Page::Play && !options_.full) {
        settings_.full = full;
        save();
    }
    dirty_ = true;
}

// Asks whether the console is on, without waking it.
void App::look() {
    if (!config_) return;
    looking_ = true;
    run([this, visit = visit_, address = config_->address, id = config_->id, anywhere = options_.address.empty() && !config_->id.empty()] {
        const auto same = [&](const Console& c) { return id.empty() ? c.address == address : c.id == id; };
        std::vector<Console> found;
        auto it = found.end();
        try {
            found = backend_.search(address, 1500);
            it = std::find_if(found.begin(), found.end(), same);
            if (it == found.end() && anywhere) {
                found = backend_.search({}, 2000);
                it = std::find_if(found.begin(), found.end(), same);
            }
        } catch (const std::exception& e) {
            SDL_Log("%s", e.what());  // no network at all
            it = found.end();
        }
        const auto power = it == found.end() ? Power::Missing : it->state == PowerState::Ready ? Power::On : Power::Resting;
        return std::function<void()>([this, visit, power, name = it == found.end() ? std::string() : it->name] {
            if (visit != visit_) return;
            looking_ = false;
            power_ = power;
            lookAt_ = SDL_GetTicks() + 8000;
            if (config_ && config_->console.name.empty()) config_->console.name = name;
        });
    });
}

void App::findConsoles() {
    found_.clear();
    searched_ = false;
    work(say("Looking for your PS5…", "PS5 を探しています…"), [this]() -> std::function<void()> {
        auto found = backend_.search({}, 3000);
        return [this, found = std::move(found)] {
            found_ = found;
            searched_ = true;
            if (found.empty())
                message_ = say("No PS5 found. Check that it's on and on the same network", "PS5 が見つかりません。電源とネットワークを確かめてください");
        };
    });
}

void App::paste() {
    char* const clipboard = SDL_GetClipboardText();
    const std::string got(text::trim(clipboard ? clipboard : ""));
    SDL_free(clipboard);
    if (busy_) return;
    if (page_ == Page::SignIn) {
        if (got.empty()) {
            message_ = say("The clipboard has no text in it", "クリップボードに文字がありません");
            return;
        }
        url_ = got.substr(0, 8000);
        if (url_.find("code=") != std::string::npos) signIn();
    } else {
        type(got.substr(0, 40));
    }
}

// Every page has one field at the most, and what's typed goes there.
void App::type(const std::string& s) {
    if (busy_) return;
    dirty_ = true;
    if (page_ == Page::SignIn) {
        if (url_.size() < 8000) url_ += s;
        return;
    }
    if (page_ != Page::Number && page_ != Page::Find) return;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        // With a Japanese keyboard they may be wide ones: U+FF10 to U+FF19, and U+FF0E.
        if (s.compare(i, 2, "\xef\xbc") == 0 && i + 2 < s.size()) c = static_cast<char>(static_cast<unsigned char>(s[i += 2]) - 0x90 + '0');
        const bool digit = c >= '0' && c <= '9';
        if (page_ == Page::Number && digit && number_.size() < 8) number_ += c;
        if (page_ == Page::Find && (digit || c == '.') && typedAddress_.size() < 15) typedAddress_ += c;
    }
    ui_->usingKeys = false;
}

void App::erase() {
    if (busy_) return;
    dirty_ = true;
    auto& s = page_ == Page::SignIn ? url_ : page_ == Page::Find ? typedAddress_ : number_;
    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xc0) == 0x80) s.pop_back();
    if (!s.empty()) s.pop_back();
}

void App::useAddress() {
    chosen_ = {};
    chosen_.address = typedAddress_;
    show(Page::Number);
}

void App::signIn() {
    if (busy_ || url_.empty()) return;
    work(say("Checking…", "確かめています…"), [this, url = url_]() -> std::function<void()> {
        const auto id = backend_.accountFrom(url);
        return [this, id] {
            saveAccount(id);
            account_ = id;
            show(Page::Find);
        };
    });
}

void App::registerConsole() {
    if (busy_ || !account_ || number_.size() != 8) return;
    work(say("Setting up…", "登録しています…"), [this, console = chosen_, account = *account_, number = number_]() -> std::function<void()> {
        auto r = backend_.registerWith(console.address, account, number);
        if (r.error != RegisterError::None) throw std::runtime_error(describe(r.error));
        Config c{console.address, console.id, r.credentials};
        if (!console.name.empty()) c.console.name = console.name;
        if (c.id.empty())
            for (const auto& f : backend_.search(console.address, 1500)) c.id = f.id, c.console.name = f.name;
        return [this, c] {
            saveConfig(c);
            config_ = c;
            show(Page::Home, say("Your PS5 is set up", "PS5 を登録しました"));
        };
    });
}

// --- Playing -----------------------------------------------------------------

unsigned App::kbps() const { return fixed_ ? fixed_->bitrateKbps : settings_.kbps; }

StreamSettings App::stream() const {
    if (fixed_) return *fixed_;
    StreamSettings s;
    s.codec = Codec::Hevc;
    // The most at first, then what the line has taken.
    s.limit(settings_.kbps == StreamSettings::kMostKbps && settings_.reachKbps ? settings_.reachKbps : settings_.kbps);
    if (settings_.kbps <= StreamSettings::kLeastKbps) {
        // Begins a little above what was enough the last time.
        s.thrifty = true;
        s.enoughKbps = settings_.enoughKbps;
        s.bitrateKbps = settings_.enoughKbps == 0 ? 2500 : std::clamp(settings_.enoughKbps * 23 / 20, 1200u, 3500u);
    }
    return s;
}

void App::play(bool quietly) {
    if (!config_) return;
    if (page_ != Page::Play) {
        show(Page::Play);
        earlier_ = 0;
        renewed_ = 0;
        home_ = backend_.atHome(config_->address);
        wasFull_ = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
        SDL_SetWindowFullscreen(window_, options_.full.value_or(settings_.full));
        SDL_DisableScreenSaver();
    } else if (link_) {
        earlier_ += link_->bytes();
    }
    hidePanel();
    if (!quietly) badgeUntil_ = 0;
    playing_ = false;
    steps_.quiet = quietly;
    if (!quietly) {
        SDL_DestroyTexture(video_);
        video_ = nullptr;
    }
    bytesAt_ = 0;
    sent_ = {};
    const auto s = stream();
    began_ = s.bitrateKbps;
    try {
        link_ = std::make_unique<Link>(backend_, Link::Plan{*config_, s, options_.address.empty()}, [this] { wake(); }, std::move(link_));
    } catch (const std::exception& e) {
        steps_.begin(say("Connecting to your PS5", "PS5 につないでいます"), {});
        steps_.fail(e.what());
    }
}

void App::leave() {
    if (page_ != Page::Play) return;
    if (options_.play) {
        code_ = steps_.failed() ? 1 : 0;
        running_ = false;
        return;
    }
    hidePanel();
    badgeUntil_ = 0;
    playing_ = false;
    pad_.rumble(0, 0);
    if (link_) link_->stop();
    SDL_SetWindowFullscreen(window_, wasFull_);
    show(Page::Home);
}

void App::hear() {
    if (!link_) return;
    for (const auto& n : link_->news()) {
        dirty_ = true;
        switch (n.what) {
            case Link::What::Looking:
                playing_ = false;
                hidePanel();
                steps_.begin(say("Connecting to your PS5", "PS5 につないでいます"),
                             {say("Look for the PS5", "PS5 を探す"), say("Connect", "接続する"), say("Receive the picture", "映像を受け取る")});
                break;
            case Link::What::Waking: steps_.go(0, say("Wake the PS5", "PS5 を起こす")); break;
            case Link::What::Connecting: steps_.go(1); break;
            case Link::What::Connected: steps_.go(2); break;
            case Link::What::Playing: {
                steps_.finish();
                playing_ = muted_ = true;
                wasNarrow_ = false;
                moved_ = {};
                pictures_ = seconds_ = 0;
                bytesAt_ = 0;
                secondAt_ = SDL_GetTicks();
                cursorUntil_ = secondAt_ + 1500;
                badge(home_ ? say("At home", "家の中") : say("From away", "外から"), false, 3000);
                break;
            }
            case Link::What::Rumble: pad_.rumble(static_cast<uint8_t>(n.value >> 8), static_cast<uint8_t>(n.value)); break;
            case Link::What::Found:
                config_->id = n.console.id;
                config_->console.name = n.console.name;
                config_->address = n.console.address;
                try {
                    if (options_.address.empty()) saveConfig(*config_);
                } catch (const std::exception& e) {
                    SDL_Log("%s", e.what());
                }
                break;
            case Link::What::Failed:
                if (playing_) steps_.begin(say("The connection ended", "接続が終わりました"), {});
                playing_ = false;
                hidePanel();
                badgeUntil_ = 0;
                SDL_ShowCursor();
                cursorUntil_ = 0;
                pad_.rumble(0, 0);
                steps_.fail(n.detail);
                break;
        }
    }
    const auto p = link_->picture();
    if (!p) return;
    ++pictures_;
    dirty_ = true;
    if (p->format != AV_PIX_FMT_NV12 && p->format != AV_PIX_FMT_YUV420P && p->format != AV_PIX_FMT_YUVJ420P) return;
    const auto format = p->format == AV_PIX_FMT_NV12 ? SDL_PIXELFORMAT_NV12 : SDL_PIXELFORMAT_IYUV;
    if (!video_ || video_->w != p->width || video_->h != p->height || video_->format != format) {
        SDL_DestroyTexture(video_);
        const auto props = SDL_CreateProperties();
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, format);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STREAMING);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, p->width);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, p->height);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_BT709_LIMITED);
        video_ = SDL_CreateTextureWithProperties(renderer_, props);
        SDL_DestroyProperties(props);
    }
    if (format == SDL_PIXELFORMAT_NV12) SDL_UpdateNVTexture(video_, nullptr, p->data[0], p->linesize[0], p->data[1], p->linesize[1]);
    else SDL_UpdateYUVTexture(video_, nullptr, p->data[0], p->linesize[0], p->data[1], p->linesize[1], p->data[2], p->linesize[2]);
}

// The console has come down to less than half of what it was allowed.
bool App::narrow(const Statistics& s) const {
    return kbps() > StreamSettings::kLeastKbps && s.targetKbps > 0 && s.targetKbps < std::min({kbps(), began_, 30000u}) / 2;
}

void App::second() {
    const auto now = SDL_GetTicks();
    secondAt_ = now + 1000;
    const auto s = link_->statistics();
    const auto bytes = link_->bytes();
    speed_ = bytesAt_ == 0 || bytes < bytes_ || now == bytesAt_ ? -1 : static_cast<int>((bytes - bytes_) * 8 / (now - bytesAt_));
    bytes_ = bytes;
    bytesAt_ = now;
    if (panelUntil_ || settings_.meter) dirty_ = true;
    if (++seconds_ % 5 == 0) {
        SDL_Log("%.0f fps  %s  decoding %.1f ms  lost %llu", pictures_ / 5.0, speedText(std::max(speed_, 0)).c_str(), link_->decodeMs(),
                static_cast<unsigned long long>(s.lost));
        pictures_ = 0;
    }
    const bool isNarrow = narrow(s);
    if (isNarrow != wasNarrow_ && !panelUntil_)
        badge(std::string(home_ ? say("At home", "家の中") : say("From away", "外から")) +
                  (isNarrow ? say(" · the line is busy, so the picture is simpler", "・回線が混んでいるので画質を下げています") : ""), isNarrow, 3000);
    wasNarrow_ = isNarrow;
    // What the line takes goes on to the next time, and so does what was enough.
    if (!fixed_ && settings_.kbps == StreamSettings::kMostKbps && s.nextKbps && s.nextKbps != settings_.reachKbps) {
        settings_.reachKbps = s.nextKbps;
        save();
    }
    if (fixed_ || settings_.kbps > StreamSettings::kLeastKbps || s.enoughKbps == 0) return;
    if (s.enoughKbps != settings_.enoughKbps) {
        settings_.enoughKbps = s.enoughKbps;
        save();
    }
    // Now and then a scene wants more than the console gives by itself.
    if (!s.stuck || (renewed_ && now - renewed_ < 120000)) return;
    renewed_ = now;
    SDL_Log("too little data for this scene; starting again from %u", s.enoughKbps);
    play(true);
    badge(say("Adjusting the picture…", "画質を整えています…"), false, 0);
}

// Less mostly goes on without a break. For more the console has to be asked anew, which takes a moment.
void App::change(size_t i) {
    const auto& q = kQualities[i];
    const auto old = kbps();
    if (q.kbps == old && !fixed_) return;
    const bool anew = fixed_.has_value() || q.kbps > old || i == 0;
    fixed_.reset();
    settings_.kbps = q.kbps;
    save();
    if (page_ != Page::Play || !link_) return;
    if (!anew) return link_->limit(q.kbps);
    // The last picture stays where it is meanwhile.
    play(true);
    badge(say("Changing the quality…", "画質を切り替えています…"), false, 0);
}

void App::sendPad() {
    if (!link_ || !playing_) return;
    auto now = pad_.state();
    const bool still = now.buttons == 0 && now.l2 == 0 && now.r2 == 0;
    // What was pressed for a button on the screen isn't meant for the game.
    if (still) muted_ = false;
    if (panelKeys_) muted_ = true;
    if (muted_ || steps_.visible()) now = {};
    if (!(now == sent_)) link_->setPad(sent_ = now);
}

void App::showPanel(bool withKeys) {
    if (!playing_) return;
    panelKeys_ = withKeys;
    if (withKeys) ui_->usingKeys = true;
    panelUntil_ = withKeys ? kNever : SDL_GetTicks() + 6000;
    if (badgeUntil_ != kNever) badgeUntil_ = 0;
    dirty_ = true;
}

void App::hidePanel() {
    if (panelUntil_) dirty_ = true;
    if (panelKeys_) muted_ = true;
    panelUntil_ = 0;
    panelKeys_ = false;
    moved_ = {};
}

void App::badge(const std::string& words, bool narrow, Uint64 ms) {
    badge_ = words;
    badgeNarrow_ = narrow;
    badgeUntil_ = ms ? SDL_GetTicks() + ms : kNever;
    dirty_ = true;
}

// --- Drawing -----------------------------------------------------------------

SDL_Surface* App::photograph() {
    draw(false);
    SDL_Surface* const s = SDL_RenderReadPixels(renderer_, nullptr);
    SDL_RenderPresent(renderer_);
    return s;
}

void App::draw(bool present) {
    if (drawing_) return;
    drawing_ = true;
    canvas_->begin();
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    ui_->begin(input_);
    ui_->listens = page_ != Page::Play || steps_.visible() || panelKeys_;
    if (page_ != Page::Play) look::backdrop(*canvas_);
    switch (page_) {
        case Page::Welcome: drawWelcome(); break;
        case Page::Home: drawHome(); break;
        case Page::SignIn: drawSignIn(); break;
        case Page::Find: drawFind(); break;
        case Page::Number: drawNumber(); break;
        case Page::Keys: drawKeys(); break;
        case Page::Play: drawPlay(); break;
    }
    ui_->end();
    if (present) SDL_RenderPresent(renderer_);
    drawing_ = false;
}

void App::drawMessage(const Box& card) {
    if (message_.empty()) return;
    auto& ui = *ui_;
    const float width = std::min(720.f, ui.c.width() - 40);
    ui.paragraph(message_, {(ui.c.width() - width) / 2, card.y + card.h + 14}, width, 15, busy_ ? look::soft : look::ink, true);
}

void App::drawWelcome() {
    auto& ui = *ui_;
    const std::string start = say("Set up a PS5", "PS5 を登録する");
    ui.page("welcome", start);
    drawMessage(ui.card(520, [&](Box in) {
        float y = in.y;
        ui.label(say("Your PS5, on this screen.", "PS5 を、この画面で。"), {in.x, y}, 28, look::ink, true);
        y += 50;
        y += ui.paragraph(say("First, set up the PS5 you have at home. Turn it on, and connect it to the same network as this computer.",
                              "はじめに、家の PS5 を登録します。電源を入れて、このパソコンと同じネットワークにつないでください。"), {in.x, y}, in.w, 15);
        y += 22;
        if (ui.button({in.x, y, in.w, 58}, start, Ui::Kind::Primary, 18)) begin();
        return y + 58 - in.y;
    }, 50));
}

void App::drawHome() {
    auto& ui = *ui_;
    const std::string start = say("Play", "遊ぶ");
    ui.page("home", start);
    const auto card = ui.card(780, [&](Box in) {
        auto& c = ui.c;
        const float half = (in.w - 36) / 2;
        const auto& name = config_->console.name.empty() ? std::string("PS5") : config_->console.name;
        float y = in.y;
        float size = 30;
        if (const float w = c.measure(name, size, true); w > half) size *= half / w;
        ui.label(name, {in.x, y + (42 - Canvas::lineHeight(size)) / 2}, size, look::ink, true);
        y += 48;
        const struct { Colour colour; const char* words; } states[] = {
            {look::missing, say("Checking…", "確かめています…")},
            {look::good, say("On", "起動中")},
            {look::asleep, say("Resting · playing wakes it", "スタンバイ・遊ぶと起こします")},
            {look::missing, say("Not found at home", "家の中に見つかりません")},
        };
        const auto& state = states[static_cast<int>(power_)];
        c.disc({in.x + 5, y + 10.5f}, 4.5f, state.colour);
        ui.label(state.words, {in.x + 18, y}, 15, look::soft);
        y += 42;
        if (ui.play({in.x, y, half, 60}, start)) play();
        y += 70;
        if (ui.check({in.x, y, half, 36}, say("Play on the full screen", "全画面で遊ぶ"), settings_.full)) {
            settings_.full = !settings_.full;
            save();
        }
        const float left = y + 36 - in.y;

        const float x = in.x + half + 36;
        y = in.y + 4;
        ui.label(say("Quality", "画質"), {x, y}, 15, look::soft);
        y += 30;
        const int now = qualityOf(settings_.kbps);
        const int pressed = ui.choices({x, y, half, 50}, qualityNames(), now);
        if (pressed >= 0) {
            fixed_.reset();
            settings_.kbps = kQualities[pressed].kbps;
            save();
        }
        y += 58;
        if (now >= 0) {
            const std::string detail = say(kQualities[now].detail, kQualities[now].detailJapanese);
            const float w = c.measure(detail, 13);
            ui.label(detail, {x, y}, w > half ? 13 * half / w : 13, look::soft);
        }
        y += 34;
        if (ui.button({x, y, half, 40}, say("Set up again", "PS5 を登録し直す"), Ui::Kind::Quiet, 14)) begin();
        return std::max(left, y + 40 - in.y);
    }, 50);
    drawMessage(card);
    auto& c = ui.c;
    const float y = c.height() - 46;
    ui.label("open-remoteplay " RP_VERSION, {24, y + 8}, 12, look::soft.faint(.7f));
    const std::string keys = say("Keys", "キーの割り当て"), quit = say("Quit", "終了");
    const float wide = c.measure(quit, 14) + 32, wider = c.measure(keys, 14) + 32;
    if (ui.button({c.width() - 16 - wide - wider, y, wider, 34}, keys, Ui::Kind::Quiet, 14)) show(Page::Keys);
    if (ui.button({c.width() - 16 - wide, y, wide, 34}, quit, Ui::Kind::Quiet, 14)) running_ = false;
}

void App::drawSignIn() {
    auto& ui = *ui_;
    const std::string open = say("Open Sony's sign-in page", "ソニーのサインインのページを開く");
    ui.page("sign in", open);
    drawMessage(ui.card(640, [&](Box in) {
        float y = in.y;
        ui.label(say("Your PSN account", "PSN のアカウント"), {in.x, y}, 24, look::ink, true);
        y += 44;
        const char* const steps[] = {
            say("Sign in on Sony's own page, in your browser.", "ブラウザで、ソニーのページにサインインします。"),
            say("When the page only says \"redirect\", copy its whole address.", "「redirect」とだけ出たら、そのページの URL を全部コピーします。"),
            say("Come back and paste it here.", "戻ってきて、ここに貼り付けます。"),
        };
        for (int i = 0; i < 3; ++i) {
            ui.label(std::to_string(i + 1), {in.x + 2, y}, 15, look::ink, true);
            y += ui.paragraph(steps[i], {in.x + 24, y}, in.w - 24, 15) + 3;
        }
        y += 11;
        if (ui.button({in.x, y, in.w, 50}, open, Ui::Kind::Primary, 16) && !backend_.openPage(kSignInPage))
            message_ = say("No browser could be opened", "ブラウザを開けませんでした");
        y += 62;
        const std::string paste = say("Paste", "貼り付け");
        ui.field({in.x, y, in.w - 126, 46}, url_, say("The address after signing in", "サインイン後の URL"));
        if (ui.button({in.x + in.w - 116, y, 116, 46}, paste, Ui::Kind::Key, 15, false, !busy_)) this->paste();
        y += 60;
        y += ui.paragraph(say("This program never sees your password. Only the number of your account is kept.",
                              "パスワードはこのアプリには渡りません。残すのは、アカウントの番号だけです。"), {in.x, y}, in.w, 13);
        y += 14;
        const float half = (in.w - 12) / 2;
        if (ui.button({in.x, y, half, 44}, say("Back", "戻る"), Ui::Kind::Quiet, 15)) show(config_ ? Page::Home : Page::Welcome);
        if (ui.button({in.x + half + 12, y, half, 44}, say("Next", "次へ"), Ui::Kind::Primary, 15, false, !url_.empty() && !busy_)) signIn();
        return y + 44 - in.y;
    }, 50));
}

void App::drawFind() {
    auto& ui = *ui_;
    const std::string again = say("Look again", "もう一度探す");
    ui.page(searched_ ? "found" : "find", again);
    // A copy, since pressing one changes the page and the list.
    const auto found = found_;
    drawMessage(ui.card(560, [&](Box in) {
        float y = in.y;
        ui.label(say("The PS5 to set up", "登録する PS5"), {in.x, y}, 24, look::ink, true);
        y += 46;
        for (size_t i = 0; i < std::min<size_t>(found.size(), 4); ++i) {
            const auto& c = found[i];
            const bool on = c.state == PowerState::Ready;
            const auto name = (c.name.empty() ? "PS5" : c.name) + "  " + c.address + "  " + (on ? say("On", "起動中") : say("Resting", "スタンバイ"));
            if (ui.button({in.x, y, in.w, 50}, name, Ui::Kind::Key, 16)) {
                chosen_ = c;
                show(Page::Number);
            }
            y += 58;
        }
        if (searched_ && !found.empty())
            y += 4 + ui.paragraph(say("If it's resting, turn it on first.", "スタンバイの PS5 は、先に電源を入れてください。"),
                                  {in.x, y}, in.w, 13) + 8;
        if (searched_) {
            const std::string use = say("Use", "これを使う");
            ui.field({in.x, y, in.w - 126, 46}, typedAddress_, say("Or type its IP address", "または、PS5 の IP アドレス"));
            if (ui.button({in.x + in.w - 116, y, 116, 46}, use, Ui::Kind::Key, 15, false, isAddress(typedAddress_))) useAddress();
            y += 60;
        }
        const float half = (in.w - 12) / 2;
        if (ui.button({in.x, y, half, 44}, say("Back", "戻る"), Ui::Kind::Quiet, 15)) show(config_ ? Page::Home : Page::Welcome);
        if (ui.button({in.x + half + 12, y, half, 44}, again, found.empty() ? Ui::Kind::Primary : Ui::Kind::Quiet, 15, false, !busy_)) findConsoles();
        y += 50;
        if (ui.button({in.x, y, in.w, 34}, say("Use another PSN account", "別の PSN アカウントを使う"), Ui::Kind::Quiet, 13)) show(Page::SignIn);
        return y + 34 - in.y;
    }, 50));
}

void App::drawNumber() {
    auto& ui = *ui_;
    const std::string go = say("Set up", "登録する");
    ui.page("number", "1");
    const auto before = number_.size();
    drawMessage(ui.card(560, [&](Box in) {
        auto& c = ui.c;
        float y = in.y;
        ui.label(say("The 8-digit number on your PS5", "PS5 に出ている8桁の番号"), {in.x, y}, 24, look::ink, true);
        y += 42;
        y += ui.paragraph(say("On the PS5: Settings → System → Remote Play → Link Device",
                              "PS5 の 設定 → システム → リモートプレイ → 機器をペアリング"), {in.x, y}, in.w, 15);
        y += 12;
        const float w = (in.w - 7 * 8 - 16) / 8;
        for (size_t i = 0; i < 8; ++i) {
            const Box b{in.x + float(i) * (w + 8) + (i >= 4 ? 16.f : 0.f), y, w, 54};
            c.fill(b, 12, {0, 0, 0, 90});
            c.edge(b, 12, 1.4f, i == number_.size() && !busy_ ? Colour{122, 150, 255} : Colour{255, 255, 255, 40});
            if (i >= number_.size()) continue;
            const std::string digit(1, number_[i]);
            ui.label(digit, {b.x + (b.w - c.measure(digit, 24, true)) / 2, b.y + (b.h - Canvas::lineHeight(24)) / 2}, 24, look::ink, true);
        }
        y += 68;
        // For whoever has only a controller or a mouse at hand.
        const float key = (in.w - 5 * 8) / 6;
        const auto place = [&](int i) { return Box{in.x + float(i % 6) * (key + 8), y + float(i / 6) * 48, key, 40}; };
        for (int i = 0; i < 10; ++i) {
            const char digit = "1234567890"[i];
            if (ui.button(place(i < 5 ? i : i + 1), {digit}, Ui::Kind::Key, 17) && !busy_ && number_.size() < 8) number_ += digit;
        }
        if (ui.button(place(5), say("Erase", "消す"), Ui::Kind::Key, 14)) erase();
        if (ui.button(place(11), say("Paste", "貼り付け"), Ui::Kind::Key, 14)) paste();
        y += 104;
        const float half = (in.w - 12) / 2;
        if (ui.button({in.x, y, half, 46}, say("Back", "戻る"), Ui::Kind::Quiet, 15)) show(Page::Find);
        if (ui.button({in.x + half + 12, y, half, 46}, go, Ui::Kind::Primary, 16, false, number_.size() == 8 && !busy_)) registerConsole();
        return y + 46 - in.y;
    }, 50));
    // The next thing to press, once it's complete.
    if (number_.size() == 8 && before != 8) ui.choose(go);
}

void App::drawKeys() {
    auto& ui = *ui_;
    const std::string back = say("Back", "戻る");
    ui.page("keys", back);
    const auto four = [](SDL_Scancode a, SDL_Scancode b, SDL_Scancode c, SDL_Scancode d) {
        return keyName(a) + " " + keyName(b) + " " + keyName(c) + " " + keyName(d);
    };
    const auto two = [](SDL_Scancode a, SDL_Scancode b) { return keyName(a) + " / " + keyName(b); };
    const std::pair<std::string, std::string> rows[] = {
        {say("Cross", "× ボタン"), say("Enter", "Enter")},
        {say("Circle", "○ ボタン"), "Backspace"},
        {say("Square", "□ ボタン"), keyName(SDL_SCANCODE_LEFTBRACKET)},
        {say("Triangle", "△ ボタン"), keyName(SDL_SCANCODE_RIGHTBRACKET)},
        {say("Directions", "方向キー"), say("Arrows", "矢印")},
        {say("Left stick", "左スティック"), four(SDL_SCANCODE_W, SDL_SCANCODE_A, SDL_SCANCODE_S, SDL_SCANCODE_D)},
        {say("Right stick", "右スティック"), four(SDL_SCANCODE_I, SDL_SCANCODE_J, SDL_SCANCODE_K, SDL_SCANCODE_L)},
        {"L1 / R1", two(SDL_SCANCODE_Q, SDL_SCANCODE_E)},
        {"L2 / R2", two(SDL_SCANCODE_1, SDL_SCANCODE_3)},
        {"L3 / R3", two(SDL_SCANCODE_Z, SDL_SCANCODE_C)},
        {"OPTIONS / CREATE", two(SDL_SCANCODE_O, SDL_SCANCODE_P)},
        {say("Touchpad", "タッチパッド"), keyName(SDL_SCANCODE_T)},
        {say("PS button", "PS ボタン"), "Home"},
        {say("Connection and quality", "つながり方と画質"), "F1"},
        {say("Full screen", "全画面"), "F11"},
        {say("Stop playing", "遊ぶのをやめる"), "Esc"},
    };
    ui.card(760, [&](Box in) {
        float y = in.y;
        ui.label(say("Keys while playing", "遊んでいるときのキー"), {in.x, y}, 24, look::ink, true);
        y += 46;
        const float half = (in.w - 40) / 2;
        const size_t each = std::size(rows) / 2;
        for (size_t i = 0; i < std::size(rows); ++i) {
            const Point at{in.x + (i < each ? 0 : half + 40), y + float(i % each) * 30};
            ui.label(rows[i].first, at, 14, look::soft);
            ui.label(rows[i].second, {at.x + half - ui.c.measure(rows[i].second, 14, true), at.y}, 14, look::ink, true);
        }
        y += float(each) * 30 + 8;
        y += ui.paragraph(say("On a controller, L1 + R1 + OPTIONS opens the panel with the connection and quality.",
                              "コントローラーでは、L1 + R1 + OPTIONS で、つながり方と画質のパネルが開きます。"), {in.x, y}, in.w, 13) + 12;
        if (ui.button({in.x + in.w / 2 - 100, y, 200, 44}, back, Ui::Kind::Primary, 15)) show(Page::Home);
        return y + 44 - in.y;
    });
}

void App::drawVideo() {
    if (!video_) return;
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(renderer_, &w, &h);
    const float by = std::min(float(w) / float(video_->w), float(h) / float(video_->h));
    const SDL_FRect to{(float(w) - float(video_->w) * by) / 2, (float(h) - float(video_->h) * by) / 2, float(video_->w) * by, float(video_->h) * by};
    SDL_RenderTexture(renderer_, video_, nullptr, &to);
}

void App::drawPlay() {
    if (steps_.visible()) {
        switch (steps_.draw(*ui_, SDL_GetTicks())) {
            case Steps::Pressed::Again: play(); break;
            case Steps::Pressed::Back: leave(); break;
            case Steps::Pressed::Nothing: break;
        }
        return;
    }
    drawVideo();
    auto& c = *canvas_;
    if (settings_.meter && playing_ && speed_ >= 0) {
        const auto words = speedText(speed_) + " · " + amountText(earlier_ + bytes_);
        for (const Point p : {Point{13, 7}, Point{11, 7}, Point{12, 8}, Point{12, 6}}) c.text(words, p, 12, {0, 0, 0, 130});
        c.text(words, {12, 7}, 12, {255, 255, 255, 210});
    }
    if (panelUntil_) drawPanel();
    else ui_->page("game", "");
    if (badgeUntil_) drawBadge();
}

void App::drawPanel() {
    auto& ui = *ui_;
    auto& c = ui.c;
    const auto names = qualityNames();
    const int now = fixed_ ? -1 : qualityOf(settings_.kbps);
    ui.page("panel", names[now >= 0 ? size_t(now) : 2]);
    const Box b{(c.width() - 460) / 2, 12, 460, 286};
    c.fill(b, 24, look::night.faint(.86f));
    c.edge(b, 24, 1, {255, 255, 255, 40});
    const float x = b.x + 16, w = b.w - 32;
    float y = b.y + 13;
    const std::string where = home_ ? say("At home", "家の中") : say("From away", "外から");
    const std::string sep = say(" · ", "・");
    ui.label(where + sep + (wasNarrow_ ? say("Busy", "混んでいます") : say("Good", "良好")), {x, y}, 15, wasNarrow_ ? look::asleep : look::ink, true);
    const auto use = (speed_ < 0 ? std::string() : speedText(speed_) + " · ") + say("this time ", "今回 ") + amountText(earlier_ + bytes_);
    ui.label(use, {x + w - c.measure(use, 14), y + .5f}, 14, look::soft);
    y += 32;
    const int pressed = ui.choices({x, y, w, 46}, names, now, 14);
    y += 54;
    if (ui.check({x, y, w, 36}, say("Always show data use", "通信量をいつも小さく出す"), settings_.meter)) {
        settings_.meter = !settings_.meter;
        save();
    }
    y += 38;
    const bool full = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
    if (ui.check({x, y, w, 36}, say("Full screen", "全画面") + std::string("  (F11)"), full)) setFull(!full);
    y += 42;
    const float half = (w - 12) / 2;
    const bool hide = ui.button({x, y, half, 42}, say("Hide", "隠す"), Ui::Kind::Key, 14);
    const bool quit = ui.button({x + half + 12, y, half, 42}, say("Stop playing", "遊ぶのをやめる"), Ui::Kind::Key, 14);
    if (pressed >= 0) change(static_cast<size_t>(pressed));
    y += 48;
    const bool rest = ui.button({x, y, w, 42}, say("Put the PS5 in rest mode and stop", "PS5 をスタンバイにして終わる"), Ui::Kind::Key, 14);
    if (hide) hidePanel();
    if (rest && link_) link_->restAtTheEnd();
    if (quit || rest) leave();
}

void App::drawBadge() {
    auto& c = *canvas_;
    const auto now = SDL_GetTicks();
    const float strength = badgeUntil_ == kNever ? 1.f : std::clamp(float(badgeUntil_ - std::min(badgeUntil_, now)) / 600, 0.f, 1.f);
    const float w = c.measure(badge_, 13) + 46;
    const Box b{(c.width() - w) / 2, 12, w, 30};
    c.fill(b, 15, Colour{0, 0, 0, 150}.faint(strength));
    const auto colour = (badgeNarrow_ ? look::asleep : Colour{}).faint(strength);
    if (home_) look::house(c, {b.x + 18, b.middle().y}, 7, colour);
    else look::globe(c, {b.x + 18, b.middle().y}, 7, colour);
    c.text(badge_, {b.x + 32, b.middle().y - Canvas::lineHeight(13) / 2}, 13, Colour{}.faint(strength));
}

}  // namespace rp
