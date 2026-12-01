#include "common.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const std::unordered_map<std::string, int>& key_map() {
    static const std::unordered_map<std::string, int> m = [] {
        std::unordered_map<std::string, int> r;
#define K(x) r.emplace(#x, x)
        K(KEY_ESC);
        K(KEY_1); K(KEY_2); K(KEY_3); K(KEY_4); K(KEY_5);
        K(KEY_6); K(KEY_7); K(KEY_8); K(KEY_9); K(KEY_0);
        K(KEY_MINUS); K(KEY_EQUAL); K(KEY_BACKSPACE); K(KEY_TAB);
        K(KEY_Q); K(KEY_W); K(KEY_E); K(KEY_R); K(KEY_T); K(KEY_Y);
        K(KEY_U); K(KEY_I); K(KEY_O); K(KEY_P);
        K(KEY_LEFTBRACE); K(KEY_RIGHTBRACE); K(KEY_ENTER);
        K(KEY_LEFTCTRL); K(KEY_A); K(KEY_S); K(KEY_D); K(KEY_F); K(KEY_G);
        K(KEY_H); K(KEY_J); K(KEY_K); K(KEY_L);
        K(KEY_SEMICOLON); K(KEY_APOSTROPHE); K(KEY_GRAVE);
        K(KEY_LEFTSHIFT); K(KEY_BACKSLASH);
        K(KEY_Z); K(KEY_X); K(KEY_C); K(KEY_V); K(KEY_B); K(KEY_N); K(KEY_M);
        K(KEY_COMMA); K(KEY_DOT); K(KEY_SLASH); K(KEY_RIGHTSHIFT);
        K(KEY_KPASTERISK); K(KEY_LEFTALT); K(KEY_SPACE); K(KEY_CAPSLOCK);
        K(KEY_F1); K(KEY_F2); K(KEY_F3); K(KEY_F4); K(KEY_F5); K(KEY_F6);
        K(KEY_F7); K(KEY_F8); K(KEY_F9); K(KEY_F10); K(KEY_F11); K(KEY_F12);
        K(KEY_NUMLOCK); K(KEY_SCROLLLOCK);
        K(KEY_KP7); K(KEY_KP8); K(KEY_KP9); K(KEY_KPMINUS);
        K(KEY_KP4); K(KEY_KP5); K(KEY_KP6); K(KEY_KPPLUS);
        K(KEY_KP1); K(KEY_KP2); K(KEY_KP3);
        K(KEY_KP0); K(KEY_KPDOT); K(KEY_KPENTER); K(KEY_KPSLASH);
        K(KEY_102ND); K(KEY_F13); K(KEY_F14); K(KEY_F15); K(KEY_F16);
        K(KEY_F17); K(KEY_F18); K(KEY_F19); K(KEY_F20); K(KEY_F21);
        K(KEY_F22); K(KEY_F23); K(KEY_F24);
        K(KEY_SYSRQ); K(KEY_PAUSE); K(KEY_HOME); K(KEY_UP);
        K(KEY_PAGEUP); K(KEY_LEFT); K(KEY_RIGHT); K(KEY_END);
        K(KEY_DOWN); K(KEY_PAGEDOWN); K(KEY_INSERT); K(KEY_DELETE);
        K(KEY_MUTE); K(KEY_VOLUMEDOWN); K(KEY_VOLUMEUP);
        K(KEY_POWER); K(KEY_KPEQUAL);
        K(KEY_STOPCD); K(KEY_PREVIOUSSONG);
        K(KEY_PLAYPAUSE); K(KEY_NEXTSONG); K(KEY_MENU); K(KEY_COMPOSE);
        K(KEY_BRIGHTNESSDOWN); K(KEY_BRIGHTNESSUP);
        K(KEY_RIGHTCTRL); K(KEY_RIGHTALT); K(KEY_RIGHTMETA);
        K(KEY_LEFTMETA);
        K(BTN_LEFT); K(BTN_RIGHT); K(BTN_MIDDLE);
        K(BTN_SIDE); K(BTN_EXTRA); K(BTN_FORWARD); K(BTN_BACK);
#undef K
        return r;
    }();
    return m;
}

const std::unordered_map<std::string, int>& pad_map() {
    static const std::unordered_map<std::string, int> m = {
        {"BTN_A", BTN_SOUTH}, {"BTN_B", BTN_EAST},
        {"BTN_X", BTN_NORTH}, {"BTN_Y", BTN_WEST},
        {"LB", BTN_TL},       {"RB", BTN_TR},
        // L2/R2 on DualShock 3 are digital buttons; on DS4/DualSense they
        // arrive as ABS_Z/ABS_RZ and are handled in handle_abs().
        {"LT", BTN_TL2},      {"RT", BTN_TR2},
        {"SELECT", BTN_SELECT}, {"START", BTN_START},
        {"MODE", BTN_MODE},
        {"THUMBL", BTN_THUMBL}, {"THUMBR", BTN_THUMBR},
        // Some pads report the d-pad as buttons instead of ABS_HAT0X/Y.
        {"DPAD_UP", BTN_DPAD_UP}, {"DPAD_DOWN", BTN_DPAD_DOWN},
        {"DPAD_LEFT", BTN_DPAD_LEFT}, {"DPAD_RIGHT", BTN_DPAD_RIGHT},
    };
    return m;
}

const std::unordered_map<int, std::string>& pad_code_names() {
    static const std::unordered_map<int, std::string> m = [] {
        std::unordered_map<int, std::string> r;
        for (const auto& [name, code] : pad_map()) r.emplace(code, name);
        return r;
    }();
    return m;
}

Stick stick_vector(double x, double y, double deadzone, double curve) {
    const double mag = std::hypot(x, y);
    if (mag <= deadzone || mag == 0.0) return {};
    const double clamped = std::min(mag, 1.0);
    Stick s;
    s.strength = std::pow((clamped - deadzone) / (1.0 - deadzone), curve);
    s.dx = x / mag;  // unit direction even for square-gate sticks (mag > 1)
    s.dy = y / mag;
    return s;
}

double norm_axis(const input_absinfo* ai, int value) {
    if (!ai) return 0.0;
    if (value < 0 && ai->minimum < 0)
        return static_cast<double>(value) / static_cast<double>(-ai->minimum);
    if (ai->maximum > 0)
        return static_cast<double>(value) / static_cast<double>(ai->maximum);
    return 0.0;
}
