#include "pad.h"

#include <algorithm>

namespace rp {
namespace {

constexpr struct { SDL_GamepadButton from; uint32_t to; } kButtons[] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, Cross}, {SDL_GAMEPAD_BUTTON_EAST, Circle},
    {SDL_GAMEPAD_BUTTON_WEST, Square}, {SDL_GAMEPAD_BUTTON_NORTH, Triangle},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, Left}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, Right},
    {SDL_GAMEPAD_BUTTON_DPAD_UP, Up}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, Down},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, L1}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, R1},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, L3}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, R3},
    {SDL_GAMEPAD_BUTTON_START, Options}, {SDL_GAMEPAD_BUTTON_BACK, Create},
    {SDL_GAMEPAD_BUTTON_TOUCHPAD, Touchpad}, {SDL_GAMEPAD_BUTTON_GUIDE, Home},
};
constexpr struct { SDL_Scancode from; uint32_t to; } kKeys[] = {
    {SDL_SCANCODE_RETURN, Cross}, {SDL_SCANCODE_BACKSPACE, Circle},
    {SDL_SCANCODE_LEFTBRACKET, Square}, {SDL_SCANCODE_RIGHTBRACKET, Triangle},
    {SDL_SCANCODE_LEFT, Left}, {SDL_SCANCODE_RIGHT, Right}, {SDL_SCANCODE_UP, Up}, {SDL_SCANCODE_DOWN, Down},
    {SDL_SCANCODE_Q, L1}, {SDL_SCANCODE_E, R1}, {SDL_SCANCODE_Z, L3}, {SDL_SCANCODE_C, R3},
    {SDL_SCANCODE_O, Options}, {SDL_SCANCODE_P, Create}, {SDL_SCANCODE_T, Touchpad}, {SDL_SCANCODE_HOME, Home},
};

int16_t stick(int value, bool less, bool more) {
    return static_cast<int16_t>(std::clamp(value + (more ? 32767 : 0) - (less ? 32767 : 0), -32767, 32767));
}

}  // namespace

Pad::~Pad() {
    if (gamepad_) SDL_CloseGamepad(gamepad_);
}

bool Pad::handle(const SDL_Event& e) {
    switch (e.type) {
        case SDL_EVENT_GAMEPAD_ADDED:
            if (!gamepad_ && (gamepad_ = SDL_OpenGamepad(e.gdevice.which)))
                SDL_Log("controller: %s", SDL_GetGamepadName(gamepad_));
            return true;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (gamepad_ && SDL_GetGamepadID(gamepad_) == e.gdevice.which) {
                SDL_CloseGamepad(gamepad_);
                gamepad_ = nullptr;
            }
            return true;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_WINDOW_FOCUS_LOST: return true;
        default: return false;
    }
}

PadState Pad::state() const {
    PadState s;
    const bool* const keys = SDL_GetKeyboardState(nullptr);
    for (const auto& k : kKeys)
        if (keys[k.from]) s.buttons |= k.to;
    int axis[SDL_GAMEPAD_AXIS_COUNT] = {};
    if (gamepad_) {
        for (const auto& b : kButtons)
            if (SDL_GetGamepadButton(gamepad_, b.from)) s.buttons |= b.to;
        for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i)
            axis[i] = SDL_GetGamepadAxis(gamepad_, static_cast<SDL_GamepadAxis>(i));
        for (int i = 0; i < 2 && SDL_GetNumGamepadTouchpads(gamepad_) > 0; ++i) {
            bool down = false;
            float x = 0, y = 0;
            if (SDL_GetGamepadTouchpadFinger(gamepad_, 0, i, &down, &x, &y, nullptr) && down)
                s.fingers[i] = {true, static_cast<uint16_t>(std::clamp(x, 0.0f, 1.0f) * 1919),
                                static_cast<uint16_t>(std::clamp(y, 0.0f, 1.0f) * 1078)};
        }
    }
    s.l2 = static_cast<uint8_t>(std::max(axis[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] >> 7, keys[SDL_SCANCODE_1] ? 255 : 0));
    s.r2 = static_cast<uint8_t>(std::max(axis[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] >> 7, keys[SDL_SCANCODE_3] ? 255 : 0));
    s.leftX = stick(axis[SDL_GAMEPAD_AXIS_LEFTX], keys[SDL_SCANCODE_A], keys[SDL_SCANCODE_D]);
    s.leftY = stick(axis[SDL_GAMEPAD_AXIS_LEFTY], keys[SDL_SCANCODE_W], keys[SDL_SCANCODE_S]);
    s.rightX = stick(axis[SDL_GAMEPAD_AXIS_RIGHTX], keys[SDL_SCANCODE_J], keys[SDL_SCANCODE_L]);
    s.rightY = stick(axis[SDL_GAMEPAD_AXIS_RIGHTY], keys[SDL_SCANCODE_I], keys[SDL_SCANCODE_K]);
    return s;
}

void Pad::rumble(uint8_t low, uint8_t high) {
    // It says when to stop, too; the time is in case that gets lost.
    if (gamepad_) SDL_RumbleGamepad(gamepad_, static_cast<Uint16>(low * 257), static_cast<Uint16>(high * 257), 5000);
}

}  // namespace rp
