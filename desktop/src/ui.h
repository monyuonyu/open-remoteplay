#pragma once
#include <functional>
#include <string>
#include <vector>

#include "canvas.h"

namespace rp {

// How it all looks: the same as Look.kt on Android.
namespace look {
constexpr Colour ink{242, 244, 255}, soft{214, 220, 245, 170}, good{94, 226, 160}, asleep{255, 196, 92}, missing{150, 156, 180},
    bad{255, 112, 112}, start{74, 108, 255}, end{142, 84, 255}, night{12, 16, 34};
void backdrop(Canvas& c);
void card(Canvas& c, const Box& b);
void house(Canvas& c, Point middle, float size, Colour colour);
void globe(Canvas& c, Point middle, float size, Colour colour);
}  // namespace look

enum class Go { None, Left, Right, Up, Down, Next, Previous, Accept, Back };

// What was done since the last time, by whatever means.
struct Input {
    Point mouse{-1, -1};
    bool pressed = false, released = false;
    Go go = Go::None;
};

// Buttons and the like, drawn and asked in one go: button() returns true when
// it was pressed, with the mouse, the keyboard or a controller.
class Ui {
public:
    enum class Kind { Primary, Quiet, Segment, Key };

    explicit Ui(Canvas& canvas) : c(canvas) {}

    void begin(const Input& input);
    void end();  // moves between the buttons
    // Another page than before begins with `first` chosen.
    void page(const std::string& name, const std::string& first);
    // Runs `content` twice: to see how high it gets, and then in the middle of
    // the window, on a card, which is what it returns. It's given where the
    // card's inside begins, and says how high it is.
    Box card(float width, const std::function<float(Box)>& content, float below = 0);

    bool button(const Box& b, const std::string& label, Kind kind, float size = 15, bool chosen = false, bool enabled = true);
    bool play(const Box& b, const std::string& label);  // with a triangle
    bool check(const Box& b, const std::string& label, bool on);
    // A row of choices, of which one is marked. Which one was pressed, or -1.
    int choices(const Box& b, const std::vector<std::string>& labels, int chosen, float size = 15);
    void field(const Box& b, const std::string& value, const std::string& hint);

    float label(const std::string& s, Point at, float size, Colour colour = look::ink, bool bold = false) { return c.text(s, at, size, colour, bold); }
    float paragraph(const std::string& s, Point at, float width, float size, Colour colour = look::soft, bool centred = false);  // how high

    // Whether keys and controllers do anything here. Without it only the mouse does.
    bool listens = true;
    bool usingKeys = false;  // the last thing used wasn't the mouse
    const std::string& chosen() const { return focus_; }
    void choose(const std::string& name) { focus_ = name; }
    const Box* find(const std::string& name) const;  // as it was last drawn, for tests
    Canvas& c;

private:
    struct Item { std::string name; Box box; };
    bool item(const std::string& name, const Box& b, bool enabled, bool& under);
    void ring(const std::string& name, const Box& b, float radius);

    Input input_;
    std::vector<Item> items_;
    std::string page_, focus_, first_, held_;
};

}  // namespace rp
