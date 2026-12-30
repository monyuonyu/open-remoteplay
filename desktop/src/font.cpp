#include "font.h"

#include <SDL3/SDL.h>

#include <cstdlib>

#include "../../core/src/text.h"
#include "command.h"

namespace rp {
namespace {

struct Place { std::string path; int index = 0; };  // some files hold several fonts

std::vector<Place> places(Language language, bool bold) {
    std::vector<Place> own;  // for the languages of East Asia besides Japanese
#if defined(_WIN32)
    const char* const windows = std::getenv("WINDIR");
    const auto folder = std::string(windows ? windows : "C:\\Windows") + "\\Fonts\\";
    const std::vector<Place> latin = {{folder + (bold ? "segoeuib.ttf" : "segoeui.ttf")}, {folder + "arial.ttf"}};
    const std::vector<Place> kana = {{folder + (bold ? "YuGothB.ttc" : "YuGothM.ttc")}, {folder + (bold ? "meiryob.ttc" : "meiryo.ttc")},
                                     {folder + "msgothic.ttc"}};
    if (language == Language::ChineseSimplified) own = {{folder + (bold ? "msyhbd.ttc" : "msyh.ttc")}, {folder + "simsun.ttc"}};
    if (language == Language::ChineseTraditional) own = {{folder + (bold ? "msjhbd.ttc" : "msjh.ttc")}, {folder + "mingliu.ttc"}};
    if (language == Language::Korean) own = {{folder + (bold ? "malgunbd.ttf" : "malgun.ttf")}, {folder + "gulim.ttc"}};
#elif defined(__APPLE__)
    const std::string folder = "/System/Library/Fonts/";
    const std::vector<Place> latin = {{folder + "Helvetica.ttc", bold ? 1 : 0}, {folder + "Supplemental/Arial.ttf"}};
    const std::vector<Place> kana = {{folder + (bold ? "ヒラギノ角ゴシック W6.ttc" : "ヒラギノ角ゴシック W3.ttc")},
                                     {folder + "Supplemental/Arial Unicode.ttf"}, {"/Library/Fonts/Arial Unicode.ttf"}};
    const Place unicode = {folder + "Supplemental/Arial Unicode.ttf"};
    if (language == Language::ChineseSimplified) own = {{folder + "Hiragino Sans GB.ttc", bold ? 2 : 0}, {folder + "STHeiti Medium.ttc", 1}, unicode};
    if (language == Language::ChineseTraditional) own = {{folder + "STHeiti Medium.ttc"}, unicode};
    if (language == Language::Korean) own = {{folder + "AppleSDGothicNeo.ttc", bold ? 6 : 0}, unicode};
#else
    const auto ask = [&](const char* language) {
        std::vector<Place> found;
        const auto out = runCommand({"fc-match", "-s", "--format=%{file}|%{index}\n",
                                     std::string("sans:lang=") + language + (bold ? ":weight=180" : ":weight=80")});
        for (std::string_view rest = out; !rest.empty() && found.size() < 40;) {
            const auto line = rest.substr(0, rest.find('\n'));
            rest.remove_prefix(std::min(rest.size(), line.size() + 1));
            Place p;
            const auto bar = line.rfind('|');
            if (bar == std::string_view::npos || !text::parseWhole(line.substr(bar + 1), p.index)) continue;
            p.path = line.substr(0, bar);
            p.index &= 0xffff;  // above that is which kind of a variable font
            found.push_back(std::move(p));
        }
        return found;
    };
    auto latin = ask("en"), kana = ask("ja");
    if (language == Language::ChineseSimplified) own = ask("zh-cn");
    if (language == Language::ChineseTraditional) own = ask("zh-tw");
    if (language == Language::Korean) own = ask("ko");
    const std::string folder = "/usr/share/fonts/";
    for (const char* f : {"truetype/dejavu/DejaVuSans.ttf", "TTF/DejaVuSans.ttf", "dejavu-sans-fonts/DejaVuSans.ttf"})
        latin.push_back({folder + f});
    for (const char* f : {"opentype/noto/NotoSansCJK-Regular.ttc", "noto-cjk/NotoSansCJK-Regular.ttc",
                          "truetype/droid/DroidSansFallbackFull.ttf"})
        kana.push_back({folder + f});
#endif
    const bool japanese = language == Language::Japanese;
    for (const auto* more : {japanese ? &kana : &latin, japanese ? &latin : &kana}) own.insert(own.end(), more->begin(), more->end());
    return own;
}

std::unique_ptr<Font> load(const Place& p) {
    size_t size = 0;
    void* const data = SDL_LoadFile(p.path.c_str(), &size);
    if (!data) return nullptr;
    auto font = std::make_unique<Font>();
    const auto* const bytes = static_cast<const unsigned char*>(data);
    font->data.assign(bytes, bytes + size);
    SDL_free(data);
    if (size < 1024) return nullptr;
    int at = stbtt_GetFontOffsetForIndex(font->data.data(), p.index);
    if (at < 0) at = stbtt_GetFontOffsetForIndex(font->data.data(), 0);
    if (at < 0 || !stbtt_InitFont(&font->info, font->data.data(), at)) return nullptr;
    return font;
}

}  // namespace

int letterOf(Language language) {
    switch (language) {
        case Language::Japanese: return 0x3042;
        case Language::ChineseSimplified: return 0x8bbe;
        case Language::ChineseTraditional: return 0x8a2d;
        case Language::Korean: return 0xd55c;
        default: return 'A';
    }
}

// The name of a PS5 may be in Japanese whatever the language is.
std::vector<std::unique_ptr<Font>> systemFonts(Language language, bool bold) {
    constexpr int kLatin = 'A', kKana = 0x3042;
    std::vector<std::unique_ptr<Font>> fonts;
    bool latin = false, kana = false;
    for (const auto& p : places(language, bold)) {
        // Some kinds can't be read, such as variable ones with PostScript outlines.
        auto font = load(p);
        if (!font) continue;
        const bool a = font->has(kLatin), b = font->has(kKana);
        // The first one has to do for the language itself, and another fills in.
        const bool wanted = fonts.empty() ? a && font->has(letterOf(language)) : (a && !latin) || (b && !kana);
        if (!wanted) continue;
        latin |= a;
        kana |= b;
        fonts.push_back(std::move(font));
        if (latin && kana) break;
    }
    if (fonts.empty() && language != Language::English) return systemFonts(Language::English, bold);
    return fonts;
}

}  // namespace rp
