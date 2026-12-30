#include "steps.h"

#include "rp/language.h"

namespace rp {

void Steps::begin(const std::string& title, const std::vector<std::string>& names) {
    title_ = title;
    steps_.clear();
    for (const auto& n : names) steps_.push_back({n, State::Waiting});
    now_ = 0;
    shown_ = true;
    failed_ = false;
    go(0);
}

void Steps::go(size_t step, const std::string& name) {
    if (step >= steps_.size() || step < now_) return;
    for (size_t i = now_; i < step; ++i) steps_[i].state = State::Done;
    steps_[step].state = State::Now;
    if (!name.empty()) steps_[step].name = name;
    now_ = step;
}

void Steps::fail(const std::string& why) {
    quiet = false;
    failed_ = shown_ = true;
    if (now_ < steps_.size()) steps_[now_].state = State::Failed;
    why_ = why;
}

void Steps::finish() { shown_ = failed_ = quiet = false; }

Steps::Pressed Steps::draw(Ui& ui, Uint64 now) {
    look::backdrop(ui.c);
    const std::string again = say("Try again", "もう一度"), back = say("Back", "戻る");
    ui.page(failed_ ? "failed" : "steps", failed_ ? again : back);
    auto pressed = Pressed::Nothing;
    ui.card(480, [&](Box in) {
        auto& c = ui.c;
        float y = in.y;
        float size = 22;
        if (const float w = c.measure(title_, size, true); w > in.w) size *= in.w / w;
        ui.label(title_, {in.x, y}, size, look::ink, true);
        y += 44;
        for (const auto& s : steps_) {
            const Point m{in.x + 12, y + 18};
            constexpr float r = 10;
            const auto stroke = [&](std::vector<Point> at) {
                for (auto& p : at) p = {m.x + p.x * r, m.y + p.y * r};
                c.line(at, 2.4f, look::night);
            };
            switch (s.state) {
                case State::Waiting: c.arc(m, r, 0, 360, 2.4f, {255, 255, 255, 70}); break;
                case State::Now:
                    c.arc(m, r, 0, 360, 2.4f, {255, 255, 255, 50});
                    c.arc(m, r, float(now % 900) * .4f, 100, 2.4f, {122, 150, 255});
                    break;
                case State::Done:
                    c.disc(m, r + 1, look::good);
                    stroke({{-.42f, .02f}, {-.1f, .34f}, {.44f, -.32f}});
                    break;
                case State::Failed:
                    c.disc(m, r + 1, look::bad);
                    stroke({{-.34f, -.34f}, {.34f, .34f}});
                    stroke({{.34f, -.34f}, {-.34f, .34f}});
                    break;
            }
            ui.label(s.name, {in.x + 38, y + 18 - Canvas::lineHeight(16) / 2}, 16, s.state == State::Waiting ? look::soft : look::ink);
            y += 36;
        }
        if (failed_) y += 10 + ui.paragraph(why_, {in.x, y + 10}, in.w, 15, look::ink);
        y += 14;
        const float half = (in.w - 12) / 2;
        if (failed_ && ui.button({in.x, y, half, 48}, again, Ui::Kind::Primary, 16)) pressed = Pressed::Again;
        if (ui.button({failed_ ? in.x + half + 12 : in.x + half / 2 + 6, y, half, 48}, back, Ui::Kind::Quiet, 16)) pressed = Pressed::Back;
        return y + 48 - in.y;
    });
    return pressed;
}

}  // namespace rp
