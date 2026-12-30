#include "config.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "../../core/src/text.h"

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
    const char* home = std::getenv("HOME");
#ifdef _WIN32
    if (!home) home = std::getenv("USERPROFILE");
#endif
    return std::filesystem::path(home ? home : ".") / ".config/open-remoteplay";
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
    if (!out) throw std::runtime_error("can't write " + draft.string());
    fs::rename(draft, path);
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
    return c;
}

void saveConfig(const Config& c) {
    // The name is left out: it can hold anything, and nothing needs it.
    write("console.json", "{\"regist_key\": \"" + c.console.registKey + "\", \"session_key\": \"" +
                              hex(c.console.sessionKey) + "\", \"mac\": \"" + hex(c.console.mac) +
                              "\", \"address\": \"" + c.address + "\"}");
}

std::optional<AccountId> loadAccount() {
    AccountId id;
    if (!fill(id, text::parseBase64(field(read("account.json"), "psn_account_id")))) return std::nullopt;
    return id;
}

void saveAccount(const AccountId& id) {
    write("account.json", "{\"psn_account_id\": \"" + text::toBase64(id.data(), id.size()) + "\"}");
}

}  // namespace rp
