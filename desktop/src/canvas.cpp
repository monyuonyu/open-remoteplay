#include "canvas.h"

#include <algorithm>
#include <cmath>

#include "font.h"
#include "rp/language.h"

namespace rp {
namespace {

constexpr int kAtlas = 1024;
constexpr float kPi = 3.14159265f;

SDL_FColor colour(Colour c) { return {float(c.r) / 255, float(c.g) / 255, float(c.b) / 255, float(c.a) / 255}; }

// The next letter of UTF-8 text. Anything malformed becomes a question mark.
uint32_t next(const std::string& s, size_t& i) {
    const auto c = static_cast<uint8_t>(s[i++]);
    if (c < 0x80) return c;
    const int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : -1;
    if (more < 0) return '?';
    uint32_t v = c & (0x3f >> more);
    for (int k = 0; k < more; ++k) {
        if (i >= s.size() || (static_cast<uint8_t>(s[i]) & 0xc0) != 0x80) return '?';
        v = v << 6 | (static_cast<uint8_t>(s[i++]) & 0x3f);
    }
    return v;
}

std::vector<Point> rounded(const Box& b, float r) {
    r = std::min({r, b.w / 2, b.h / 2});
    std::vector<Point> out;
    const Point corners[] = {{b.x + b.w - r, b.y + b.h - r}, {b.x + r, b.y + b.h - r}, {b.x + r, b.y + r}, {b.x + b.w - r, b.y + r}};
    constexpr int kSteps = 10;
    for (int i = 0; i < 4; ++i)
        for (int k = 0; k <= kSteps; ++k) {
            const float a = (float(i) + float(k) / kSteps) * kPi / 2;
            const Point p{corners[i].x + r * std::cos(a), corners[i].y + r * std::sin(a)};
            // Two in one place wouldn't say which way is out.
            if (out.empty() || std::hypot(p.x - out.back().x, p.y - out.back().y) > .01f) out.push_back(p);
        }
    if (std::hypot(out.front().x - out.back().x, out.front().y - out.back().y) <= .01f) out.pop_back();
    return out;
}

// Which way is outwards at each point, scaled so that the sides move by one.
std::vector<Point> normals(const std::vector<Point>& p, bool closed) {
    const size_t n = p.size();
    std::vector<Point> sides(n), out(n);
    for (size_t i = 0; i < n; ++i) {
        const auto &a = p[i], &b = p[(i + 1) % n];
        const float dx = b.x - a.x, dy = b.y - a.y, length = std::max(std::hypot(dx, dy), 1e-4f);
        sides[i] = {dy / length, -dx / length};
    }
    if (!closed && n > 1) sides[n - 1] = sides[n - 2];
    for (size_t i = 0; i < n; ++i) {
        const auto& before = i ? sides[i - 1] : closed ? sides[n - 1] : sides[0];
        const float x = before.x + sides[i].x, y = before.y + sides[i].y;
        const float by = 2 / std::max(x * x + y * y, .5f);
        out[i] = {x * by, y * by};
    }
    return out;
}

}  // namespace

Canvas::Canvas(SDL_Renderer* renderer) : renderer_(renderer) {
    begin();
}

Canvas::~Canvas() { SDL_DestroyTexture(atlas_); }

void Canvas::begin() {
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(renderer_, &w, &h);
    const float pw = float(std::max(w, 1)), ph = float(std::max(h, 1));
    const float density = SDL_GetWindowDisplayScale(SDL_GetRenderWindow(renderer_));
    // Larger on a display that fills a wall, and smaller in a small window: everything has to fit.
    const float wanted = std::max(density > 0 ? density : 1, std::min(pw / 1600, ph / 900));
    scale_ = std::max(.3f, std::min({wanted, pw / 820, ph / 540}));
    width_ = pw / scale_;
    height_ = ph / scale_;
}

void Canvas::forget() {
    SDL_DestroyTexture(atlas_);
    atlas_ = nullptr;
    glyphs_.clear();
}

void Canvas::draw(const std::vector<SDL_Vertex>& vertices, const std::vector<int>& indices) {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(renderer_, nullptr, vertices.data(), static_cast<int>(vertices.size()), indices.data(),
                       static_cast<int>(indices.size()));
}

// A convex shape whose outermost pixel fades away, which is what makes it smooth.
template <typename Paint>
static void smooth(const std::vector<Point>& points, float scale, Paint paint, std::vector<SDL_Vertex>& vertices, std::vector<int>& indices) {
    const auto out = normals(points, true);
    // Which way around the points go decides which side is outside.
    float area = 0;
    const int n = static_cast<int>(points.size());
    for (int i = 0; i < n; ++i) {
        const auto &a = points[size_t(i)], &b = points[size_t((i + 1) % n)];
        area += a.x * b.y - b.x * a.y;
    }
    const float side = area > 0 ? .5f : -.5f;
    for (int i = 0; i < n; ++i) {
        const auto &p = points[size_t(i)], &o = out[size_t(i)];
        auto c = colour(paint(p));
        vertices.push_back({{p.x * scale - o.x * side, p.y * scale - o.y * side}, c, {}});
        c.a = 0;
        vertices.push_back({{p.x * scale + o.x * side, p.y * scale + o.y * side}, c, {}});
        const int a = i * 2, b = (i + 1) % n * 2;
        if (i > 1) indices.insert(indices.end(), {0, a - 2, a});
        indices.insert(indices.end(), {a, a + 1, b, b, a + 1, b + 1});
    }
}

void Canvas::fill(const Box& b, float radius, Colour left, Colour right) {
    if (measuring || b.w <= 0 || b.h <= 0) return;
    std::vector<SDL_Vertex> v;
    std::vector<int> i;
    smooth(rounded(b, radius), scale_, [&](Point p) {
        const float t = std::clamp((p.x - b.x) / b.w, 0.f, 1.f);
        const auto mix = [t](uint8_t from, uint8_t to) { return static_cast<uint8_t>(float(from) + (float(to) - float(from)) * t); };
        return Colour{mix(left.r, right.r), mix(left.g, right.g), mix(left.b, right.b), mix(left.a, right.a)};
    }, v, i);
    draw(v, i);
}

void Canvas::shape(const std::vector<Point>& convex, Colour c) {
    if (measuring) return;
    std::vector<SDL_Vertex> v;
    std::vector<int> i;
    smooth(convex, scale_, [&](Point) { return c; }, v, i);
    draw(v, i);
}

void Canvas::disc(Point m, float r, Colour c) { fill({m.x - r, m.y - r, 2 * r, 2 * r}, r, c); }

void Canvas::edge(const Box& b, float radius, float width, Colour c) {
    const float in = width / 2;
    line(rounded({b.x + in, b.y + in, b.w - width, b.h - width}, radius - in), width, c, true);
}

void Canvas::line(const std::vector<Point>& points, float width, Colour c, bool closed) {
    if (measuring || points.size() < 2) return;
    const auto out = normals(points, closed);
    const float half = width * scale_ / 2;
    const float across[] = {-half - .5f, -std::max(half - .5f, 0.f), std::max(half - .5f, 0.f), half + .5f};
    std::vector<SDL_Vertex> v;
    std::vector<int> index;
    const int n = static_cast<int>(points.size());
    for (int i = 0; i < n; ++i) {
        for (int k = 0; k < 4; ++k) {
            auto shade = colour(c);
            if (k == 0 || k == 3) shade.a = 0;
            const auto &p = points[size_t(i)], &o = out[size_t(i)];
            v.push_back({{p.x * scale_ + o.x * across[k], p.y * scale_ + o.y * across[k]}, shade, {}});
        }
        if (!closed && i == n - 1) break;
        const int a = i * 4, b = (i + 1) % n * 4;
        for (int k = 0; k < 3; ++k) index.insert(index.end(), {a + k, a + k + 1, b + k, b + k, a + k + 1, b + k + 1});
    }
    draw(v, index);
}

void Canvas::arc(Point m, float r, float from, float turn, float width, Colour c) {
    std::vector<Point> points;
    const int steps = std::max(8, static_cast<int>(std::abs(turn) / 6));
    for (int i = 0; i <= steps; ++i) {
        const float a = (from + turn * float(i) / float(steps)) * kPi / 180;
        points.push_back({m.x + r * std::cos(a), m.y + r * std::sin(a)});
    }
    const bool whole = std::abs(turn) >= 360;
    if (whole) points.pop_back();
    line(points, width, c, whole);
}

void Canvas::glow(Point m, float r, Colour c) {
    if (measuring) return;
    constexpr int kSteps = 72;
    std::vector<SDL_Vertex> v = {{{m.x * scale_, m.y * scale_}, colour(c), {}}};
    std::vector<int> index;
    for (int i = 0; i < kSteps; ++i) {
        const float a = float(i) * 2 * kPi / kSteps;
        v.push_back({{(m.x + r * std::cos(a)) * scale_, (m.y + r * std::sin(a)) * scale_}, colour(c.faint(0)), {}});
        index.insert(index.end(), {0, i + 1, (i + 1) % kSteps + 1});
    }
    draw(v, index);
}

void Canvas::shade(Colour top, Colour bottom) {
    if (measuring) return;
    const float w = width_ * scale_, h = height_ * scale_;
    const auto a = colour(top), b = colour(bottom);
    draw({{{0, 0}, a, {}}, {{w, 0}, a, {}}, {{w, h}, b, {}}, {{0, h}, b, {}}}, {0, 1, 2, 0, 2, 3});
}

// --- Text --------------------------------------------------------------------

bool Canvas::canWrite(Language language) {
    if (fonts_[0].empty()) fonts_[0] = systemFonts(language, false);
    const bool can = !fonts_[0].empty() && fonts_[0][0]->has(letterOf(language));
    if (!can) fonts_[0].clear();
    return can;
}

Font* Canvas::fontWith(uint32_t letter, bool bold) {
    auto& fonts = fonts_[bold];
    if (fonts.empty()) fonts = systemFonts(language(), bold);
    for (const auto& f : fonts)
        if (f->has(static_cast<int>(letter))) return f.get();
    ++unwritten_;
    return fonts.empty() ? nullptr : fonts[0].get();
}

const Canvas::Glyph& Canvas::glyph(uint32_t letter, int pixels, bool bold) {
    const uint64_t key = uint64_t{bold} << 63 | uint64_t(pixels) << 32 | letter;
    if (const auto known = glyphs_.find(key); known != glyphs_.end()) return known->second;
    Glyph g;
    if (const Font* const font = fontWith(letter, bold)) {
        const auto* const info = &font->info;
        const float size = stbtt_ScaleForMappingEmToPixels(info, float(pixels));
        const int index = stbtt_FindGlyphIndex(info, static_cast<int>(letter));
        int advance = 0, bearing = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetGlyphHMetrics(info, index, &advance, &bearing);
        stbtt_GetGlyphBitmapBox(info, index, size, size, &x0, &y0, &x1, &y1);
        g.advance = float(advance) * size;
        const int w = x1 - x0, h = y1 - y0;
        if (w > 0 && h > 0 && w < kAtlas / 2 && h < kAtlas / 2) {
            if (shelfX_ + w + 1 > kAtlas) {
                shelfY_ += shelfHeight_ + 1;
                shelfX_ = shelfHeight_ = 0;
            }
            if (!atlas_ || shelfY_ + h + 1 > kAtlas) {
                if (!atlas_) atlas_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, kAtlas, kAtlas);
                SDL_SetTextureBlendMode(atlas_, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(atlas_, SDL_SCALEMODE_NEAREST);
                // Full: from the beginning again. What was drawn already is safe.
                glyphs_.clear();
                shelfX_ = shelfY_ = shelfHeight_ = 0;
            }
            std::vector<unsigned char> grey(size_t(w) * size_t(h)), pixels4(grey.size() * 4, 255);
            stbtt_MakeGlyphBitmap(info, grey.data(), w, h, w, size, size, index);
            for (size_t i = 0; i < grey.size(); ++i) pixels4[i * 4 + 3] = grey[i];
            const SDL_Rect to{shelfX_, shelfY_, w, h};
            SDL_UpdateTexture(atlas_, &to, pixels4.data(), w * 4);
            g.from = {float(to.x), float(to.y), float(w), float(h)};
            g.left = float(x0);
            g.top = float(y0);
            shelfX_ += w + 1;
            shelfHeight_ = std::max(shelfHeight_, h);
        }
    }
    return glyphs_[key] = g;
}

float Canvas::text(const std::string& s, Point at, float size, Colour c, bool bold) {
    const int pixels = std::max(6, static_cast<int>(std::lround(size * scale_)));
    float x = std::round(at.x * scale_);
    const float start = x;
    // Capitals are about .72 high, and stand in the middle of the line.
    const float base = std::round((at.y + lineHeight(size) / 2) * scale_ + float(pixels) * .36f);
    for (size_t i = 0; i < s.size();) {
        const auto g = glyph(next(s, i), pixels, bold);
        if (g.from.w > 0 && !measuring && atlas_) {
            const SDL_FRect to{std::round(x + g.left), base + g.top, g.from.w, g.from.h};
            SDL_SetTextureColorMod(atlas_, c.r, c.g, c.b);
            SDL_SetTextureAlphaMod(atlas_, c.a);
            SDL_RenderTexture(renderer_, atlas_, &g.from, &to);
        }
        x += g.advance;
    }
    return (x - start) / scale_;
}

float Canvas::measure(const std::string& s, float size, bool bold) {
    const bool was = measuring;
    measuring = true;
    const float width = text(s, {}, size, {}, bold);
    measuring = was;
    return width;
}

std::vector<std::string> Canvas::wrap(const std::string& s, float size, float width, bool bold) {
    // What Japanese doesn't begin a line with.
    static const std::string kNotFirst = "、。，．・：；！？）」』】ーぁぃぅぇぉっゃゅょァィゥェォッャュョ…,.!?)";
    std::vector<std::string> lines(1);
    float used = 0;
    for (size_t i = 0; i < s.size();) {
        // A piece that stays together: a word with the space before it, or one letter of Japanese.
        size_t end = i;
        while (end < s.size() && s[end] == ' ') ++end;
        for (bool first = true; end < s.size(); first = false) {
            size_t after = end;
            const auto letter = next(s, after);
            if (letter == ' ' || letter == '\n') break;
            const bool wide = letter >= 0x2e80;
            if (!first && wide && kNotFirst.find(s.substr(end, after - end)) == std::string::npos) break;
            const bool stays = !wide;
            end = after;
            if (stays) continue;
            // What mustn't come first stays with this one.
            while (end < s.size()) {
                after = end;
                next(s, after);
                if (s[end] == ' ' || kNotFirst.find(s.substr(end, after - end)) == std::string::npos) break;
                end = after;
            }
            break;
        }
        if (end == i) {
            lines.emplace_back();  // a new line
            used = 0;
            ++i;
            continue;
        }
        auto piece = s.substr(i, end - i);
        i = end;
        float w = measure(piece, size, bold);
        if (used > 0 && used + w > width) {
            lines.emplace_back();
            used = 0;
            piece.erase(0, piece.find_first_not_of(' '));
            w = measure(piece, size, bold);
        }
        lines.back() += piece;
        used += w;
    }
    return lines;
}

}  // namespace rp
