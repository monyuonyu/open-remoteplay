#pragma once
#include <string>
#include <vector>

#include "ui.h"

namespace rp {

// What has to happen before there's a picture: what's done, what's going on
// and what's still to come. The same as StepsView.kt on Android.
class Steps {
public:
    bool quiet = false;  // out of sight until something goes wrong, as when only the quality changes

    void begin(const std::string& title, const std::vector<std::string>& names);
    void go(size_t step, const std::string& name = {});  // everything before it is done
    void fail(const std::string& why);  // stays, so that one can see how far it got
    void finish();

    bool visible() const { return failed_ || (shown_ && !quiet); }
    bool failed() const { return failed_; }
    enum class Pressed { Nothing, Again, Back };
    Pressed draw(Ui& ui, Uint64 now);

private:
    enum class State { Waiting, Now, Done, Failed };
    struct Step { std::string name; State state; };
    std::string title_, why_;
    std::vector<Step> steps_;
    size_t now_ = 0;
    bool shown_ = false, failed_ = false;
};

}  // namespace rp
