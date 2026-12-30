#include "setup.h"

#include <SDL3/SDL.h>

#include <iostream>
#include <stdexcept>
#include <string>

#include "../../core/src/text.h"
#include "account.h"
#include "config.h"
#include "rp/discovery.h"

namespace rp {
namespace {

std::string ask(const std::string& question) {
    std::cout << question << std::flush;
    std::string answer;
    std::getline(std::cin, answer);
    return std::string(text::trim(answer));
}

AccountId signIn() {
    std::cout << "\nThe console wants to know whose account this is. Sign in on Sony's page, which\n"
                 "opens in your browser. When it only says \"redirect\", copy the whole address of\n"
                 "that page and paste it here. Your password never comes near this program, and\n"
                 "only the number of your account is kept.\n\n" << kSignInPage << "\n\n";
    SDL_OpenURL(kSignInPage);
    return accountFrom(ask("Address: "));
}

}  // namespace

bool setUp() {
    std::cout << "Looking for consoles...\n";
    std::vector<Console> consoles;
    for (auto& c : search())
        if (c.model == Model::PS5) consoles.push_back(std::move(c));
    for (size_t i = 0; i < consoles.size(); ++i)
        std::cout << "  " << i + 1 << ". " << consoles[i].name << "  " << consoles[i].address << "\n";
    Console chosen;
    if (consoles.size() == 1) {
        chosen = consoles[0];
    } else {
        const auto answer = ask(consoles.empty() ? "None found. Its address, if you know it: " : "Which one? ");
        size_t choice = 0;
        if (text::parseWhole(std::string_view(answer), choice) && choice >= 1 && choice <= consoles.size()) chosen = consoles[choice - 1];
        else chosen.address = answer;
    }
    if (chosen.address.empty()) return false;

    auto account = loadAccount();
    if (!account) {
        try {
            account = signIn();
        } catch (const std::runtime_error& e) {
            std::cout << e.what() << "\n";
            return false;
        }
        saveAccount(*account);
    }
    std::cout << "\nOn the console, open Settings > System > Remote Play > Link Device.\n";
    auto r = registerWith(chosen.address, *account, ask("The number it shows: "));
    std::cout << describe(r.error) << "\n";
    if (r.error != RegisterError::None) return false;
    if (!chosen.name.empty()) r.credentials.name = chosen.name;
    saveConfig({chosen.address, chosen.id, r.credentials});
    return true;
}

}  // namespace rp
