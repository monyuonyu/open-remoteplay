#pragma once
#include <SDL3/SDL.h>

#include "rp/session.h"

namespace rp {

// The controller, with the keyboard next to it: arrows, Enter for cross,
// Backspace for circle, and the like. See pad.cpp.
class Pad {
public:
    ~Pad();
    bool handle(const SDL_Event& event);  // true when the state may have changed
    PadState state() const;
    void rumble(uint8_t low, uint8_t high);

private:
    SDL_Gamepad* gamepad_ = nullptr;
};

}  // namespace rp
