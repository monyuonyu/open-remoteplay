#include "config.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "../../core/src/text.h"
#include "rp/session.h"

namespace rp {
namespace {

// The value of a string in a flat JSON object that we wrote ourselves.
std::string field(const std::string& json, const std::string& name) {
    const auto key = json.find('"' + name + '"');
    if (key == std::string::npos) return {};
    const auto open = json.find('"', json.find(':', key));
    const auto close = open == std::string::npos ? open : json.find('"', open + 1);
    return close == std::string::npos ? std::string() : json.substr(open + 1, close - open - 1);
}

std::filesystem::path folder() {
#ifdef _WIN32
    // As wide text: a name in another alphabet doesn't survive the narrow one.
    const wchar_t* home = _wgetenv(L"HOME");
    if (!home) home = _wgetenv(L"USERPROFILE");
    if (!home) home = L".";
#else
    const char* home = std::getenv("HOME");
    if (!home) home = ".";
#endif
    return std::filesystem::path(home) / ".config/open-remoteplay";
}

std::string read(const char* name) {
    std::ifstream in(folder() / name, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// Readable by nobody else: with these keys anyone can use the console.
void write(const char* name, const std::string& text) {
    namespace fs = std::filesystem;
    fs::create_directories(folder());
    const auto path = folder() / name, draft = folder() / (std::string(name) + ".new");
    std::ofstream(draft, std::ios::binary | std::ios::trunc).close();
    fs::permissions(draft, fs::perms::owner_read | fs::perms::owner_write);
    std::ofstream out(draft, std::ios::binary | std::ios::trunc);
    out << text;
    out.close();
    if (!out) throw std::runtime_error(std::string("can't write ") + name);
    fs::rename(draft, path);
}

unsigned number(const std::string& json, const std::string& name, unsigned otherwise) {
    unsigned value = 0;
    return text::parseWhole(std::string_view(field(json, name)), value) ? value : otherwise;
}

// A name comes from the network and can hold anything: only whole letters that need no escaping are kept.
std::string harmless(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        const size_t size = c < 0x80 ? 1 : c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc2 ? 2 : 0;
        bool good = size > 0 && i + size <= s.size() && c >= 32 && c != '"' && c != '\\' && c != 127 && c < 0xf5;
        for (size_t k = 1; good && k < size; ++k) good = (static_cast<unsigned char>(s[i + k]) & 0xc0) == 0x80;
        if (good && out.size() + size > 64) break;
        if (good) out += s.substr(i, size);
        i += good ? size : 1;
    }
    return out;
}

template <size_t N>
std::string hex(const std::array<uint8_t, N>& a) {
    return text::toHex({reinterpret_cast<const char*>(a.data()), a.size()});
}

template <size_t N>
bool fill(std::array<uint8_t, N>& to, const std::optional<Bytes>& from) {
    if (!from || from->size() != N) return false;
    std::copy(from->begin(), from->end(), to.begin());
    return true;
}

}  // namespace

std::optional<Config> loadConfig() {
    const auto json = read("console.json");
    Config c;
    c.address = field(json, "address");
    c.console.registKey = field(json, "regist_key");
    if (c.address.empty() || c.console.registKey.empty() ||
        !fill(c.console.sessionKey, text::parseHex(field(json, "session_key"))) ||
        !fill(c.console.mac, text::parseHex(field(json, "mac"))))
        return std::nullopt;
    c.id = field(json, "id");
    // tools/register.py doesn't write it. It's the hardware address.
    if (c.id.empty()) {
        c.id = text::toHex({reinterpret_cast<const char*>(c.console.mac.data()), c.console.mac.size()});
        for (auto& digit : c.id) if (digit >= 'a') digit = static_cast<char>(digit - 32);
    }
    // The scripts write another alphabet as \u..., which isn't worth reading: the console says its name again.
    c.console.name = field(json, "name");
    if (c.console.name.find('\\') != std::string::npos) c.console.name.clear();
    return c;
}

void saveConfig(const Config& c) {
    write("console.json", "{\"regist_key\": \"" + c.console.registKey + "\", \"session_key\": \"" +
                              hex(c.console.sessionKey) + "\", \"mac\": \"" + hex(c.console.mac) +
                              "\", \"address\": \"" + harmless(c.address) + "\", \"id\": \"" + harmless(c.id) +
                              "\", \"name\": \"" + harmless(c.console.name) + "\"}");
}

std::optional<AccountId> loadAccount() {
    AccountId id;
    if (!fill(id, text::parseBase64(field(read("account.json"), "psn_account_id")))) return std::nullopt;
    return id;
}

void saveAccount(const AccountId& id) {
    write("account.json", "{\"psn_account_id\": \"" + text::toBase64(id.data(), id.size()) + "\"}");
}

Settings loadSettings() {
    const auto json = read("settings.json");
    Settings s;
    s.kbps = number(json, "kbps", s.kbps);
    if (s.kbps == 30000) s.kbps = StreamSettings::kMostKbps;  // what "High" used to be
    s.reachKbps = number(json, "reach_kbps", 0);
    s.enoughKbps = number(json, "enough_kbps", 0);
    s.meter = number(json, "meter", 0) != 0;
    s.full = number(json, "full_screen", 1) != 0;
    return s;
}

void saveSettings(const Settings& s) {
    write("settings.json", "{\"kbps\": \"" + std::to_string(s.kbps) + "\", \"reach_kbps\": \"" + std::to_string(s.reachKbps) + "\", \"enough_kbps\": \"" + std::to_string(s.enoughKbps) +
                               "\", \"meter\": \"" + (s.meter ? "1" : "0") + "\", \"full_screen\": \"" + (s.full ? "1" : "0") + "\"}");
}

}  // namespace rp
