#include "rp/language.h"

#include <algorithm>
#include <atomic>
#include <iterator>
#include <string>
#include <unordered_map>

namespace rp {
namespace {

std::atomic<Language> current{Language::English};

struct Phrase { const char* english; const char* other[8]; };
constexpr Phrase kPhrases[] = {
#include "translations.inc"
};

}  // namespace

void setLanguage(Language l) { current = l; }
Language language() { return current; }

bool languageOf(std::string_view name, Language& language) {
    std::string n(name);
    std::transform(n.begin(), n.end(), n.begin(), [](char c) {
        return c == '_' ? '-' : c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    });
    const auto first = n.substr(0, n.find('-'));
    if (first == "zh") {
        // Where the script isn't said, it goes by the place.
        const bool traditional = n.find("hans") == std::string::npos &&
            (n.find("hant") != std::string::npos || n.find("-tw") != std::string::npos ||
             n.find("-hk") != std::string::npos || n.find("-mo") != std::string::npos);
        language = traditional ? Language::ChineseTraditional : Language::ChineseSimplified;
        return true;
    }
    static const std::unordered_map<std::string, Language> known = {
        {"en", Language::English}, {"ja", Language::Japanese}, {"ko", Language::Korean}, {"de", Language::German},
        {"fr", Language::French}, {"es", Language::Spanish}, {"pt", Language::Portuguese}, {"it", Language::Italian}};
    const auto found = known.find(first);
    if (found == known.end()) return false;
    language = found->second;
    return true;
}

const char* say(const char* english, const char* japanese) {
    const auto l = language();
    if (l == Language::English) return english;
    if (l == Language::Japanese) return japanese;
    static const auto table = [] {
        std::unordered_map<std::string_view, const Phrase*> t;
        for (const auto& p : kPhrases) t.emplace(p.english, &p);
        return t;
    }();
    const auto found = table.find(english);
    return found == table.end() ? english : found->second->other[static_cast<int>(l) - 2];
}

}  // namespace rp
