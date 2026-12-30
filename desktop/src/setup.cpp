#include "setup.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "../../core/src/text.h"
#include "config.h"
#include "rp/cipher.h"
#include "rp/discovery.h"

#ifdef _WIN32
#define popen _popen
#define pclose _pclose
#endif

namespace rp {
namespace {

// Sony's own remote play client for Windows, as every open source client says.
constexpr char kClient[] = "ba495a24-818c-472b-b12d-ff231c1b5745:mvaiZkRsAsI1IBkY";
constexpr char kRedirect[] = "https://remoteplay.dl.playstation.net/remoteplay/redirect";
constexpr char kSignIn[] =
    "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?service_entity=urn:service-entity:psn"
    "&response_type=code&client_id=ba495a24-818c-472b-b12d-ff231c1b5745"
    "&redirect_uri=https://remoteplay.dl.playstation.net/remoteplay/redirect&scope=psn:clientapp"
    "&ui=pr&service_logo=ps&layout_type=popup&smcid=remoteplay&prompt=always&PlatformPrivacyWs1=minimal";
constexpr char kToken[] = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/token";

std::string ask(const std::string& question) {
    std::cout << question << std::flush;
    std::string answer;
    std::getline(std::cin, answer);
    return std::string(text::trim(answer));
}

// Letters that can stand in curl's settings and in a URL as they are.
bool isPlain(const std::string& s) {
    return !s.empty() && s.size() < 4096 && s.find_first_not_of(
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~%") == std::string::npos;
}

// curl comes with Windows, macOS and nearly every Linux. What to fetch goes
// in a file, since anyone on the computer can see a command's arguments.
std::string fetch(const std::string& url, const std::string& form) {
    namespace fs = std::filesystem;
    const auto name = randomBlock();
    const auto path = fs::temp_directory_path() /
        ("remoteplay-" + text::toHex({reinterpret_cast<const char*>(name.data()), name.size()}));
    std::ofstream(path).close();
    fs::permissions(path, fs::perms::owner_read | fs::perms::owner_write);
    std::ofstream(path) << "silent\nfail\nproto = \"=https\"\nmax-time = 20\nuser = \"" << kClient << "\"\nurl = \""
                        << url << "\"\n" << (form.empty() ? "" : "data = \"" + form + "\"\n");
    std::string out;
    if (FILE* const p = popen(("curl -q --config \"" + path.string() + "\"").c_str(), "r")) {
        char buffer[1024];
        while (const size_t n = std::fread(buffer, 1, sizeof buffer, p)) out.append(buffer, n);
        if (pclose(p) != 0) out.clear();
    }
    std::error_code ignored;
    fs::remove(path, ignored);
    return out;
}

std::string jsonField(const std::string& json, const std::string& name) {
    const auto key = json.find('"' + name + '"');
    const auto open = key == std::string::npos ? key : json.find('"', json.find(':', key));
    const auto close = open == std::string::npos ? open : json.find('"', open + 1);
    return close == std::string::npos ? std::string() : json.substr(open + 1, close - open - 1);
}

std::optional<AccountId> signIn() {
    std::cout << "\nThe console wants to know whose account this is. Sign in on Sony's page, which\n"
                 "opens in your browser. When it only says \"redirect\", copy the whole address of\n"
                 "that page and paste it here. Your password never comes near this program, and\n"
                 "only the number of your account is kept.\n\n" << kSignIn << "\n\n";
    SDL_OpenURL(kSignIn);
    const auto url = ask("Address: ");
    const auto at = url.find("code=");
    if (url.rfind(kRedirect, 0) != 0 || at == std::string::npos) {
        std::cout << "That isn't the page after signing in.\n";
        return std::nullopt;
    }
    const auto code = url.substr(at + 5, url.find('&', at) - at - 5);
    if (!isPlain(code)) return std::nullopt;
    const auto token = jsonField(
        fetch(kToken, "grant_type=authorization_code&code=" + code + "&redirect_uri=" + kRedirect), "access_token");
    if (!isPlain(token)) {
        std::cout << "Sony didn't accept it. The address works once, for a few minutes.\n";
        return std::nullopt;
    }
    uint64_t number = 0;
    if (!text::parseWhole(std::string_view(jsonField(fetch(std::string(kToken) + "/" + token, {}), "user_id")), number))
        return std::nullopt;
    AccountId id;
    for (size_t i = 0; i < id.size(); ++i) id[i] = static_cast<uint8_t>(number >> (8 * i));
    return id;
}

}  // namespace

bool setUp() {
    std::cout << "Looking for consoles...\n";
    std::vector<Console> consoles;
    for (auto& c : search())
        if (c.model == Model::PS5) consoles.push_back(std::move(c));
    for (size_t i = 0; i < consoles.size(); ++i)
        std::cout << "  " << i + 1 << ". " << consoles[i].name << "  " << consoles[i].address << "\n";
    std::string address = consoles.size() == 1 ? consoles[0].address : "";
    if (address.empty()) {
        const auto answer = ask(consoles.empty() ? "None found. Its address, if you know it: " : "Which one? ");
        size_t choice = 0;
        address = text::parseWhole(std::string_view(answer), choice) && choice >= 1 && choice <= consoles.size()
                      ? consoles[choice - 1].address : answer;
    }
    if (address.empty()) return false;

    auto account = loadAccount();
    if (!account) {
        account = signIn();
        if (!account) return false;
        saveAccount(*account);
    }
    std::cout << "\nOn the console, open Settings > System > Remote Play > Link Device.\n";
    const auto r = registerWith(address, *account, ask("The number it shows: "));
    std::cout << describe(r.error) << "\n";
    if (r.error != RegisterError::None) return false;
    saveConfig({address, r.credentials});
    return true;
}

}  // namespace rp
