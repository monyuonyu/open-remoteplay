#include "ui.h"

#include <algorithm>
#include <cmath>

namespace rp {

namespace look {

void backdrop(Canvas& c) {
    const float w = c.width(), h = c.height(), far = std::max(w, h);
    c.shade({14, 18, 40}, {5, 6, 14});
    c.glow({w * .12f, h * .05f}, far * .62f, {70, 92, 255, 110});
    c.glow({w * .95f, h * .98f}, far * .58f, {150, 70, 255, 80});
}

void card(Canvas& c, const Box& b) {
    c.fill(b, 28, {255, 255, 255, 20});
    c.edge(b, 28, 1, {255, 255, 255, 28});
}

void house(Canvas& c, Point m, float s, Colour colour) {
    c.line({{m.x - s, m.y}, {m.x, m.y - s}, {m.x + s, m.y}}, 1.6f, colour);
    c.line({{m.x - s * .7f, m.y - s * .2f}, {m.x - s * .7f, m.y + s * .85f}, {m.x + s * .7f, m.y + s * .85f}, {m.x + s * .7f, m.y - s * .2f}}, 1.6f, colour);
}

void globe(Canvas& c, Point m, float s, Colour colour) {
    c.arc(m, s, 0, 360, 1.6f, colour);
    std::vector<Point> oval;
    for (int i = 0; i < 32; ++i) {
        const float a = float(i) * 3.14159265f / 16;
        oval.push_back({m.x + s * .45f * std::cos(a), m.y + s * std::sin(a)});
    }
    c.line(oval, 1.6f, colour, true);
    c.line({{m.x - s, m.y}, {m.x + s, m.y}}, 1.6f, colour);
}

}  // namespace look

void Ui::begin(const Input& input) {
    input_ = input;
    items_.clear();
    if (input.pressed) usingKeys = false;
    else if (input.go != Go::None && listens) usingKeys = true;
}

void Ui::page(const std::string& name, const std::string& first) {
    first_ = first;
    if (name == page_) return;
    page_ = name;
    focus_ = first;
    held_.clear();
}

const Box* Ui::find(const std::string& name) const {
    for (const auto& i : items_)
        if (i.name == name) return &i.box;
    return nullptr;
}

void Ui::end() {
    if (input_.released) held_.clear();
    const auto now = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.name == focus_; });
    if (now == items_.end()) {
        // What was chosen has gone.
        const bool has = std::any_of(items_.begin(), items_.end(), [&](const Item& i) { return i.name == first_; });
        focus_ = has ? first_ : items_.empty() ? std::string() : items_[0].name;
        return;
    }
    if (!listens || input_.go == Go::None || input_.go == Go::Accept || input_.go == Go::Back) return;
    if (input_.go == Go::Next || input_.go == Go::Previous) {
        const auto n = items_.size(), i = static_cast<size_t>(now - items_.begin());
        focus_ = items_[(i + (input_.go == Go::Next ? 1 : n - 1)) % n].name;
        return;
    }
    const float dx = input_.go == Go::Left ? -1.f : input_.go == Go::Right ? 1.f : 0.f;
    const float dy = input_.go == Go::Up ? -1.f : input_.go == Go::Down ? 1.f : 0.f;
    const Item* best = nullptr;
    float least = 1e9f;
    for (const auto& i : items_) {
        if (&i == &*now) continue;
        // The gap between the two that way, and how far it is to the side.
        const auto &a = now->box, &b = i.box;
        const float ahead = dx != 0 ? (dx > 0 ? b.x - (a.x + a.w) : a.x - (b.x + b.w)) : (dy > 0 ? b.y - (a.y + a.h) : a.y - (b.y + b.h));
        if (ahead < -2) continue;
        const float from = dx != 0 ? a.y : a.x, to = dx != 0 ? a.y + a.h : a.x + a.w;
        const float low = dx != 0 ? b.y : b.x, high = dx != 0 ? b.y + b.h : b.x + b.w;
        const float aside = std::max({0.f, low - to, from - high});
        const float off = dx != 0 ? std::abs(b.middle().y - a.middle().y) : std::abs(b.middle().x - a.middle().x);
        const float cost = ahead + aside * 3 + off * .1f + (aside > 0 ? 40.f : 0.f);
        if (cost < least) {
            least = cost;
            best = &i;
        }
    }
    if (best) focus_ = best->name;
}

Box Ui::card(float width, const std::function<float(Box)>& content, float below) {
    constexpr float kSide = 32, kTop = 26;
    width = std::min(width, c.width() - 40);
    // Nothing can be pressed while it's only being measured.
    const auto kept = input_;
    const auto items = items_;
    input_ = {};
    c.measuring = true;
    const float height = content({0, 0, width - 2 * kSide, 0}) + 2 * kTop;
    c.measuring = false;
    input_ = kept;
    items_ = items;
    const Box b{(c.width() - width) / 2, std::max(12.f, (c.height() - height - below) / 2), width, height};
    look::card(c, b);
    content({b.x + kSide, b.y + kTop, b.w - 2 * kSide, 0});
    return b;
}

bool Ui::item(const std::string& name, const Box& b, bool enabled, bool& under) {
    under = false;
    if (!enabled || c.measuring) return false;
    items_.push_back({name, b});
    under = b.has(input_.mouse);
    if (input_.pressed && under) {
        held_ = name;
        focus_ = name;
    }
    if (input_.released && under && held_ == name) return true;
    return listens && input_.go == Go::Accept && focus_ == name;
}

void Ui::ring(const std::string& name, const Box& b, float radius) {
    if (usingKeys && listens && focus_ == name) c.edge({b.x - 3, b.y - 3, b.w + 6, b.h + 6}, radius + 3, 2.4f, {255, 255, 255, 235});
}

bool Ui::button(const Box& b, const std::string& label, Kind kind, float size, bool chosen, bool enabled) {
    bool under = false;
    const bool pressed = item(label, b, enabled, under);
    const bool held = under && held_ == label;
    const float radius = kind == Kind::Primary ? b.h / 2 : kind == Kind::Quiet ? std::min(22.f, b.h / 2) : 18;
    if (kind == Kind::Primary) {
        const float strength = enabled ? 1.f : .4f;
        c.fill(b, radius, look::start.faint(strength), look::end.faint(strength));
    } else if (kind == Kind::Key) {
        c.fill(b, radius, {255, 255, 255, 24});
    } else if (chosen) {
        c.fill(b, radius, {255, 255, 255, 48});
    }
    if (under) c.fill(b, radius, {255, 255, 255, static_cast<uint8_t>(held ? 44 : 22)});
    const bool bright = enabled && (kind != Kind::Segment || chosen);
    // A long word in a narrow place gets smaller rather than cut off.
    const bool bold = kind != Kind::Quiet;
    float w = c.measure(label, size, bold);
    if (w > b.w - 12) {
        size *= std::max(.5f, (b.w - 12) / w);
        w = c.measure(label, size, bold);
    }
    c.text(label, {b.x + (b.w - w) / 2, b.y + (b.h - Canvas::lineHeight(size)) / 2}, size, bright ? look::ink : look::soft, bold);
    ring(label, b, radius);
    return pressed;
}

bool Ui::play(const Box& b, const std::string& label) {
    bool under = false;
    const bool pressed = item(label, b, true, under);
    c.fill(b, b.h / 2, look::start, look::end);
    if (under) c.fill(b, b.h / 2, {255, 255, 255, static_cast<uint8_t>(held_ == label ? 44 : 22)});
    constexpr float kSize = 20, kIcon = 18;
    const float w = c.measure(label, kSize, true) + kIcon + 10, x = b.x + (b.w - w) / 2, y = b.middle().y;
    c.shape({{x + 3, y - 8}, {x + kIcon - 2, y}, {x + 3, y + 8}}, {});
    c.text(label, {x + kIcon + 10, y - Canvas::lineHeight(kSize) / 2}, kSize, look::ink, true);
    ring(label, b, b.h / 2);
    return pressed;
}

bool Ui::check(const Box& b, const std::string& label, bool on) {
    bool under = false;
    const bool pressed = item(label, b, true, under);
    if (under) c.fill(b, 14, {255, 255, 255, 16});
    constexpr float kWide = 36, kHigh = 20;
    const Box track{b.x + b.w - kWide - 8, b.middle().y - kHigh / 2, kWide, kHigh};
    if (on) c.fill(track, kHigh / 2, look::start, look::end);
    else c.fill(track, kHigh / 2, {255, 255, 255, 40});
    c.disc({on ? track.x + kWide - kHigh / 2 : track.x + kHigh / 2, track.middle().y}, kHigh / 2 - 3, {});
    float size = 14;
    const float room = track.x - b.x - 16, w = c.measure(label, size);
    if (w > room) size *= room / w;
    c.text(label, {b.x + 8, b.middle().y - Canvas::lineHeight(size) / 2}, size, look::soft);
    ring(label, b, 14);
    return pressed;
}

int Ui::choices(const Box& b, const std::vector<std::string>& labels, int chosen, float size) {
    c.fill(b, 20, {0, 0, 0, 70});
    int pressed = -1;
    const float w = (b.w - 6) / float(labels.size());
    for (size_t i = 0; i < labels.size(); ++i)
        if (button({b.x + 3 + w * float(i), b.y + 3, w, b.h - 6}, labels[i], Kind::Segment, size, int(i) == chosen)) pressed = int(i);
    return pressed;
}

void Ui::field(const Box& b, const std::string& value, const std::string& hint) {
    c.fill(b, 14, {0, 0, 0, 90});
    c.edge(b, 14, 1.4f, {122, 150, 255, 190});
    constexpr float kSize = 15;
    const float y = b.middle().y - Canvas::lineHeight(kSize) / 2, room = b.w - 28;
    if (value.empty()) {
        c.text(hint, {b.x + 14, y}, kSize, look::soft.faint(.7f));
        return;
    }
    // Of something long, the end: that's where it's written.
    std::string shown = value.size() > 200 ? value.substr(value.size() - 200) : value;
    if (c.measure(shown, kSize) > room) {
        while (shown.size() > 1 && c.measure("…" + shown, kSize) > room) {
            size_t n = 1;
            while (n < shown.size() && (static_cast<unsigned char>(shown[n]) & 0xc0) == 0x80) ++n;
            shown.erase(0, n);
        }
        shown.insert(0, "…");
    }
    const float w = c.text(shown, {b.x + 14, y}, kSize, look::ink);
    c.fill({b.x + 15 + w, b.middle().y - 9, 1.6f, 18}, 0, look::ink);
}

float Ui::paragraph(const std::string& s, Point at, float width, float size, Colour colour, bool centred) {
    float y = at.y;
    for (const auto& l : c.wrap(s, size, width)) {
        c.text(l, {centred ? at.x + (width - c.measure(l, size)) / 2 : at.x, y}, size, colour);
        y += size * 1.5f;
    }
    return y - at.y;
}

}  // namespace rp
