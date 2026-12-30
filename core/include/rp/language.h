#pragma once

namespace rp {

// What the messages for the person playing are in. English unless set.
enum class Language { English, Japanese };
void setLanguage(Language language);
Language language();
inline const char* say(const char* english, const char* japanese) {
    return language() == Language::Japanese ? japanese : english;
}

}  // namespace rp
