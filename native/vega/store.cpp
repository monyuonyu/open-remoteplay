#include "store.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>
#include <stdexcept>

#include "../../core/src/text.h"
#include "log.h"
#include "rp/language.h"

namespace rp {
namespace {

// Packed into the app by tools/setup_tv.py, once. Nobody else gets that package.
constexpr char kSetup[] = "/pkg/assets/raw/setup";

std::string hex(const uint8_t* data, size_t size) {
    return text::toHex({reinterpret_cast<const char*>(data), size});
}

template <size_t N>
bool fill(std::array<uint8_t, N>& out, std::string_view value) {
    const auto bytes = text::parseHex(value);
    if (!bytes || bytes->size() != N) return false;
    std::copy(bytes->begin(), bytes->end(), out.begin());
    return true;
}

std::string folder() {
    for (const char* name : {"XDG_DATA_HOME", "HOME"})
        if (const char* const value = std::getenv(name); value && *value && std::string(value) != "/")
            if (::access(value, W_OK) == 0) return value;
    return "/data";
}
std::string file() { return folder() + "/console"; }

Settings parse(const std::string& text) {
    Settings s;
    AccountId account{};
    Credentials console;
    bool key = false;
    text::eachField(text, [&](std::string_view name, std::string_view value) {
        if (name == "account" && fill(account, value)) s.account = account;
        if (name == "address") s.address = value;
        if (name == "name") console.name = value;
        if (name == "quality") s.quality = value;
        if (name == "mac") fill(console.mac, value);
        if (name == "regist-key") console.registKey = value;
        if (name == "session-key") key = fill(console.sessionKey, value);
        if (name == "autoplay") s.autoplay = value == "1";
        if (name == "meter") s.meter = value == "1";
        if (name == "enough") text::parseWhole(value, s.enoughKbps);
        if (name == "reach") text::parseWhole(value, s.reachKbps);
        if (name == "drop") text::parseWhole(value, s.dropOneIn);
    });
    if (key && !console.registKey.empty()) s.console = console;
    return s;
}

std::optional<std::string> read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    return std::string(std::istreambuf_iterator<char>(in), {});
}

std::mutex mutex;  // the screens and the player both use the file

void save(const Settings& s);

Settings load() {
    if (const auto setup = read(kSetup)) {
        const auto s = parse(*setup);
        save(s);
        log("took in the setup file; saved in " + folder());
        return s;
    }
    const auto text = read(file());
    return text ? parse(*text) : Settings{};
}

void save(const Settings& s) {
    std::string out;
    const auto line = [&](const char* name, const std::string& value) {
        out += std::string(name) + ": " + value + "\n";
    };
    if (s.account) line("account", hex(s.account->data(), s.account->size()));
    if (!s.address.empty()) line("address", s.address);
    if (!s.quality.empty()) line("quality", s.quality);
    if (s.console) {
        line("name", s.console->name);
        line("mac", hex(s.console->mac.data(), s.console->mac.size()));
        line("regist-key", s.console->registKey);
        line("session-key", hex(s.console->sessionKey.data(), s.console->sessionKey.size()));
    }
    if (s.autoplay) line("autoplay", "1");
    if (s.meter) line("meter", "1");
    if (s.enoughKbps) line("enough", std::to_string(s.enoughKbps));
    if (s.reachKbps) line("reach", std::to_string(s.reachKbps));
    if (s.dropOneIn) line("drop", std::to_string(s.dropOneIn));
    // Written next to it and then renamed, so it's never left half done.
    const auto path = file(), draft = path + ".new";
    const int fd = ::open(draft.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    const bool ok = fd >= 0 && ::write(fd, out.data(), out.size()) == static_cast<ssize_t>(out.size()) &&
                    ::fsync(fd) == 0;
    if (fd >= 0) ::close(fd);
    if (!ok || std::rename(draft.c_str(), path.c_str()) != 0)
        throw std::runtime_error(say("The settings couldn't be saved", "設定を保存できませんでした"));
}

}  // namespace

std::string Settings::consoleId() const {
    if (!console) return {};
    auto id = hex(console->mac.data(), console->mac.size());
    std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return std::toupper(c); });
    return id;
}

Settings loadSettings() {
    const std::lock_guard<std::mutex> lock(mutex);
    return load();
}

void changeSettings(const std::function<void(Settings&)>& change) {
    const std::lock_guard<std::mutex> lock(mutex);
    auto s = load();
    change(s);
    save(s);
}

}  // namespace rp
