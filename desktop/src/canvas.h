#pragma once
#include <SDL3/SDL.h>

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "rp/language.h"

namespace rp {

struct Colour {
    uint8_t r = 255, g = 255, b = 255, a = 255;
    Colour faint(float by) const { return {r, g, b, static_cast<uint8_t>(static_cast<float>(a) * by)}; }
};
struct Point { float x = 0, y = 0; };
struct Box {
    float x = 0, y = 0, w = 0, h = 0;
    bool has(Point p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
    Point middle() const { return {x + w / 2, y + h / 2}; }
};

struct Font;

// Draws smooth shapes and text on a renderer. Sizes are in units that look
// about the same on every display; scale() pixels make one.
class Canvas {
public:
    explicit Canvas(SDL_Renderer* renderer);
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    // Whether there's a font on this computer to write Japanese with.
    bool canWrite(Language language);

    void begin();  // looks at how large the window is by now
    void forget();  // what the graphics card has lost
    unsigned unwritten() const { return unwritten_; }  // letters that no font had
    float scale() const { return scale_; }
    float width() const { return width_; }
    float height() const { return height_; }
    bool measuring = false;  // goes through the motions, and draws nothing

    void fill(const Box& b, float radius, Colour left, Colour right);
    void fill(const Box& b, float radius, Colour c) { fill(b, radius, c, c); }
    void edge(const Box& b, float radius, float width, Colour c);
    void disc(Point centre, float radius, Colour c);
    void glow(Point centre, float radius, Colour c);  // fades to nothing at the edge
    void shade(Colour top, Colour bottom);  // the whole window
    void shape(const std::vector<Point>& convex, Colour c);
    void line(const std::vector<Point>& points, float width, Colour c, bool closed = false);
    void arc(Point centre, float radius, float from, float turn, float width, Colour c);  // in degrees

    // `y` is the top of a line that is lineHeight(size) high.
    float text(const std::string& s, Point at, float size, Colour c, bool bold = false);  // how wide it was
    float measure(const std::string& s, float size, bool bold = false);
    static float lineHeight(float size) { return size * 1.4f; }
    std::vector<std::string> wrap(const std::string& s, float size, float width, bool bold = false);

private:
    struct Glyph { SDL_FRect from{}; float left = 0, top = 0, advance = 0; };
    const Glyph& glyph(uint32_t letter, int pixels, bool bold);
    Font* fontWith(uint32_t letter, bool bold);
    void draw(const std::vector<SDL_Vertex>& vertices, const std::vector<int>& indices);

    SDL_Renderer* const renderer_;
    SDL_Texture* atlas_ = nullptr;
    int shelfX_ = 0, shelfY_ = 0, shelfHeight_ = 0;
    std::unordered_map<uint64_t, Glyph> glyphs_;
    std::vector<std::unique_ptr<Font>> fonts_[2];  // plain and bold, best first
    unsigned unwritten_ = 0;
    float scale_ = 1, width_ = 0, height_ = 0;
};

}  // namespace rp
