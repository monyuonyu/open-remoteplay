#pragma once
#include <string_view>

namespace rp {

// What the messages for the person playing are in. English unless set.
// After Japanese in the order of tools/translate.py.
enum class Language {
    English, Japanese, ChineseSimplified, ChineseTraditional, Korean, German, French, Spanish, Portuguese, Italian,
};
void setLanguage(Language language);
Language language();

// The one to use for a system's name of it: "de", "zh-Hant-TW", "pt_BR"... Unknown when there's nothing for that.
bool languageOf(std::string_view name, Language& language);

// The text in the language that's set. The others besides Japanese come from translations/, by the English one.
const char* say(const char* english, const char* japanese);

}  // namespace rp
