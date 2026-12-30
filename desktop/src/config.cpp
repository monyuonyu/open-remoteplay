#include "config.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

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

}  // namespace

std::optional<Config> loadConfig(std::string& error) {
    const char* home = std::getenv("HOME");
#ifdef _WIN32
    if (!home) home = std::getenv("USERPROFILE");
#endif
    const auto path = std::filesystem::path(home ? home : ".") / ".config/open-remoteplay/console.json";
    std::ifstream in(path, std::ios::binary);
    const std::string json((std::istreambuf_iterator<char>(in)), {});
    Config c;
    c.address = field(json, "address");
    c.console.registKey = field(json, "regist_key");
    const auto session = text::parseHex(field(json, "session_key"));
    const auto mac = text::parseHex(field(json, "mac"));
    if (c.address.empty() || c.console.registKey.empty() || !session ||
        session->size() != c.console.sessionKey.size() || !mac || mac->size() != c.console.mac.size()) {
        error = "先に PS5 を登録してください（tools/register.py）\n" + path.string();
        return std::nullopt;
    }
    std::copy(session->begin(), session->end(), c.console.sessionKey.begin());
    std::copy(mac->begin(), mac->end(), c.console.mac.begin());
    return c;
}

}  // namespace rp
