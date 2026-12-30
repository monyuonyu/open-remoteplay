#pragma once
#include <memory>
#include <string>
#include <vector>

#include <stb_truetype.h>

#include "rp/language.h"

namespace rp {

// One of the system's own fonts. None come with this program.
struct Font {
    std::vector<unsigned char> data;
    stbtt_fontinfo info{};
    bool has(int letter) const { return stbtt_FindGlyphIndex(&info, letter) != 0; }
};

// The fonts to write with, best first: what the first lacks, the next may have.
std::vector<std::unique_ptr<Font>> systemFonts(Language language, bool bold);

// One that only a font for that language has.
int letterOf(Language language);

}  // namespace rp
