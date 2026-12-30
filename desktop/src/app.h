#pragma once
#include <SDL3/SDL.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "backend.h"
#include "canvas.h"
#include "config.h"
#include "link.h"
#include "pad.h"
#include "steps.h"
#include "ui.h"

namespace rp {

// Everything there is to see. Runs on the main thread; what takes time is done
// by others, which wake this one.
class App {
public:
    struct Options {
        bool play = false;  // begin with the game, and quit after it
        std::optional<StreamSettings> stream;  // instead of the quality that was chosen
        std::string address;  // over a VPN, say, where the console can't be looked for
        std::optional<bool> full;
    };
    enum class Page { Welcome, Home, SignIn, Find, Number, Keys, Play };

    App(Backend& backend, Options options);  // throws when there's no window to be had
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    int run();
    bool step(int waitMs);  // false when it's time to quit

    // For tests
    Page page() const { return page_; }
    bool failed() const { return page_ == Page::Play && steps_.failed(); }
    bool playing() const { return playing_; }
    bool panelShown() const { return panelUntil_ != 0; }
    const std::string& message() const { return message_; }
    const Settings& settings() const { return settings_; }
    SDL_Window* window() const { return window_; }
    const Ui& ui() const { return *ui_; }
    SDL_Surface* photograph();  // what's on the window, drawn anew

private:
    // What was asked of another thread. `done` runs on this one, unless the page has changed.
    void work(const std::string& message, std::function<std::function<void()>()> job);
    void run(std::function<std::function<void()>()> job);
    void wake();
    static bool SDLCALL whileResizing(void* app, SDL_Event* e);

    void handle(const SDL_Event& e);
    void key(const SDL_KeyboardEvent& e);
    void go(Go go);
    void draw(bool present = true);
    void show(Page page, const std::string& message = {});
    void begin();  // registering, from where it's needed

    void drawWelcome();
    void drawHome();
    void drawSignIn();
    void drawFind();
    void drawNumber();
    void drawKeys();
    void drawPlay();
    void drawPanel();
    void drawBadge();
    void drawVideo();
    void drawMessage(const Box& card);

    void look();  // whether the console is on
    void findConsoles();
    void signIn();
    void registerConsole();
    void paste();
    void type(const std::string& text);
    void erase();
    void useAddress();  // the one that was typed
    void save();
    void setFull(bool full);

    void play(bool quietly = false);
    void hear();  // what the link has to say
    void leave();
    void second();  // how the line does, once a second
    void change(size_t quality);
    void sendPad();
    void showPanel(bool withKeys);
    void hidePanel();
    void badge(const std::string& words, bool narrow, Uint64 ms);
    StreamSettings stream() const;
    unsigned kbps() const;
    bool narrow(const Statistics& s) const;
    int nextTime(Uint64 now) const;  // ms until something moves by itself, or -1

    Backend& backend_;
    const Options options_;
    Settings settings_;
    std::optional<Config> config_;
    std::optional<AccountId> account_;
    std::optional<StreamSettings> fixed_;

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* video_ = nullptr;
    std::unique_ptr<Canvas> canvas_;
    std::unique_ptr<Ui> ui_;
    Input input_;
    Uint32 event_ = 0;
    std::atomic<bool> told_{false};
    bool running_ = true, dirty_ = true, drawing_ = false;
    int code_ = 0;

    Page page_ = Page::Welcome;
    unsigned visit_ = 0;  // so that an answer from before doesn't change a newer page
    std::string message_;
    bool busy_ = false;
    std::mutex mutex_;
    std::vector<std::function<void()>> done_;
    struct Job { std::thread thread; std::shared_ptr<std::atomic<bool>> over; };
    std::vector<Job> jobs_;

    enum class Power { Unknown, On, Resting, Missing } power_ = Power::Unknown;
    Uint64 lookAt_ = 0;
    bool looking_ = false;
    std::string url_, number_, typedAddress_;
    std::vector<Console> found_;
    bool searched_ = false;
    Console chosen_;

    Pad pad_;
    int stick_ = 0;  // which way the left stick was pushed, as one step
    Steps steps_;
    std::unique_ptr<Link> link_;
    bool playing_ = false, muted_ = false, home_ = true, wasFull_ = false;
    PadState sent_;
    Uint64 secondAt_ = 0, panelUntil_ = 0, badgeUntil_ = 0, cursorUntil_ = 0, renewed_ = 0;
    bool panelKeys_ = false, wasNarrow_ = false, badgeNarrow_ = false;
    std::string badge_;
    uint64_t earlier_ = 0, bytes_ = 0;
    Uint64 bytesAt_ = 0;
    int speed_ = -1;  // kbit/s
    unsigned began_ = 0;
    unsigned pictures_ = 0, seconds_ = 0;
    Point moved_;
};

}  // namespace rp
