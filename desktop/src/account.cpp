#include "account.h"

#include <stdexcept>
#include <string_view>

#include "../../core/src/text.h"
#include "command.h"
#include "rp/language.h"

namespace rp {
namespace {

// Sony's own remote play client for Windows, as every open source client says.
constexpr char kClient[] = "ba495a24-818c-472b-b12d-ff231c1b5745:mvaiZkRsAsI1IBkY";
constexpr char kRedirect[] = "https://remoteplay.dl.playstation.net/remoteplay/redirect";
constexpr char kToken[] = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/token";

// Letters that can stand in curl's settings and in a URL as they are.
bool isPlain(const std::string& s) {
    return !s.empty() && s.size() < 4096 && s.find_first_not_of(
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~%") == std::string::npos;
}

// curl comes with Windows, macOS and nearly every Linux. What to fetch goes
// through its input, since anyone on the computer can see a command's arguments.
std::string fetch(const std::string& url, const std::string& form) {
    const auto reply = runCommand({"curl", "-q", "--config", "-"},
        std::string("silent\nproto = \"=https\"\nmax-time = 20\nwrite-out = \"\\n%{http_code}\"\nuser = \"") + kClient +
            "\"\nurl = \"" + url + "\"\n" + (form.empty() ? "" : "data = \"" + form + "\"\n"));
    if (reply.empty())
        throw std::runtime_error(say("This needs curl, which isn't on this computer", "この操作には curl が要りますが、見つかりません"));
    const auto line = reply.rfind('\n');
    const auto status = reply.substr(line + 1);
    if (line == std::string::npos || status == "000")
        throw std::runtime_error(say("Can't reach PSN. Check the internet connection", "PSN につながりません。インターネットの接続を確かめてください"));
    if (status != "200")
        throw std::runtime_error(say("Sony didn't accept it. The address works only once and for a few minutes: sign in again",
                                     "ソニー側で断られました。URL は1回だけ、数分間しか使えません。サインインからやり直してください"));
    return reply.substr(0, line);
}

// The value of a string in a JSON object.
std::string field(const std::string& json, const std::string& name) {
    const auto key = json.find('"' + name + '"');
    const auto open = key == std::string::npos ? key : json.find('"', json.find(':', key));
    const auto close = open == std::string::npos ? open : json.find('"', open + 1);
    return close == std::string::npos ? std::string() : json.substr(open + 1, close - open - 1);
}

}  // namespace

const char kSignInPage[] =
    "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?service_entity=urn:service-entity:psn"
    "&response_type=code&client_id=ba495a24-818c-472b-b12d-ff231c1b5745"
    "&redirect_uri=https://remoteplay.dl.playstation.net/remoteplay/redirect&scope=psn:clientapp"
    "&ui=pr&service_logo=ps&layout_type=popup&smcid=remoteplay&prompt=always&PlatformPrivacyWs1=minimal";

AccountId accountFrom(const std::string& address) {
    const std::string url(text::trim(address));
    const auto at = url.find("code=");
    const auto code = url.rfind(kRedirect, 0) != 0 || at == std::string::npos ? std::string() : url.substr(at + 5, url.find('&', at) - at - 5);
    if (!isPlain(code))
        throw std::runtime_error(say("That isn't the address of the page after signing in", "サインイン後のページの URL ではないようです"));
    const auto token = field(fetch(kToken, "grant_type=authorization_code&code=" + code + "&redirect_uri=" + kRedirect), "access_token");
    uint64_t number = 0;
    if (!isPlain(token) || !text::parseWhole(std::string_view(field(fetch(std::string(kToken) + "/" + token, {}), "user_id")), number))
        throw std::runtime_error(say("Sony's answer couldn't be read", "ソニーの返事を読めませんでした"));
    AccountId id;
    for (size_t i = 0; i < id.size(); ++i) id[i] = static_cast<uint8_t>(number >> (8 * i));
    return id;
}

}  // namespace rp
