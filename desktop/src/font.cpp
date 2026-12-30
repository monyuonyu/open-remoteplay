#include "font.h"

#include <SDL3/SDL.h>

#include <cstdlib>

#include "../../core/src/text.h"
#include "command.h"

namespace rp {
namespace {

struct Place { std::string path; int index = 0; };  // some files hold several fonts

std::vector<Place> places(bool japanese, bool bold) {
#if defined(_WIN32)
    const char* const windows = std::getenv("WINDIR");
    const auto folder = std::string(windows ? windows : "C:\\Windows") + "\\Fonts\\";
    const std::vector<Place> latin = {{folder + (bold ? "segoeuib.ttf" : "segoeui.ttf")}, {folder + "arial.ttf"}};
    const std::vector<Place> kana = {{folder + (bold ? "YuGothB.ttc" : "YuGothM.ttc")}, {folder + (bold ? "meiryob.ttc" : "meiryo.ttc")},
                                     {folder + "msgothic.ttc"}};
#elif defined(__APPLE__)
    const std::string folder = "/System/Library/Fonts/";
    const std::vector<Place> latin = {{folder + "Helvetica.ttc", bold ? 1 : 0}, {folder + "Supplemental/Arial.ttf"}};
    const std::vector<Place> kana = {{folder + (bold ? "ヒラギノ角ゴシック W6.ttc" : "ヒラギノ角ゴシック W3.ttc")},
                                     {folder + "Supplemental/Arial Unicode.ttf"}, {"/Library/Fonts/Arial Unicode.ttf"}};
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
    const std::string folder = "/usr/share/fonts/";
    for (const char* f : {"truetype/dejavu/DejaVuSans.ttf", "TTF/DejaVuSans.ttf", "dejavu-sans-fonts/DejaVuSans.ttf"})
        latin.push_back({folder + f});
    for (const char* f : {"opentype/noto/NotoSansCJK-Regular.ttc", "noto-cjk/NotoSansCJK-Regular.ttc",
                          "truetype/droid/DroidSansFallbackFull.ttf"})
        kana.push_back({folder + f});
#endif
    auto all = japanese ? kana : latin;
    const auto& others = japanese ? latin : kana;
    all.insert(all.end(), others.begin(), others.end());
    return all;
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

std::vector<std::unique_ptr<Font>> systemFonts(bool japanese, bool bold) {
    constexpr int kLatin = 'A', kKana = 0x3042;
    std::vector<std::unique_ptr<Font>> fonts;
    bool latin = false, kana = false;
    for (const auto& p : places(japanese, bold)) {
        // Some kinds can't be read, such as variable ones with PostScript outlines.
        auto font = load(p);
        if (!font) continue;
        const bool a = font->has(kLatin), b = font->has(kKana);
        // The first one has to do for the language itself, and another fills in.
        const bool wanted = fonts.empty() ? (japanese ? b && a : a) : (a && !latin) || (b && !kana);
        if (!wanted) continue;
        latin |= a;
        kana |= b;
        fonts.push_back(std::move(font));
        if (latin && kana) break;
    }
    if (fonts.empty() && japanese) return systemFonts(false, bold);
    return fonts;
}

}  // namespace rp
