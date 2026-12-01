#include "config.hpp"

#include "common.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

static const char* DEFAULT_CONFIG = R"(# gpad-cpp configuration. Edits are applied live.
#   systemctl --user restart gpad-cpp   (only if you want a clean start)

[device]
# Substring of the device name; empty = auto-detect any gamepad.
name = ""
# true = grab the device exclusively (games will no longer see the gamepad).
grab = false

[pointer]         # right stick = pointer
deadzone = 0.06   # 0..1
curve    = 2.2    # 1 = linear, higher = finer control near the center
max_speed = 1600  # maximum speed, pixels per second
invert_x = false
invert_y = false

[scroll]          # left stick = scroll
deadzone = 0.10
curve    = 2.0
max_speed = 12.0  # wheel notches per second at full deflection
invert_x = false
invert_y = true   # stick up = scroll up
hi_res   = true   # smooth wheel scrolling (wheel mode)
mode     = "touchpad"  # touchpad = smooth gesture scroll; wheel = REL_WHEEL

[triggers]
threshold = 0.25  # how far RT/LT must travel to count as pressed

[toggle]
# Pause/resume: hold the combo for `hold` seconds.
# While paused the daemon emits nothing, so the gamepad is free for games.
enabled = true
combo   = "THUMBL+THUMBR"
hold    = 1.0
notify  = true    # desktop notification on toggle

# Button = action. Action: BTN_LEFT / BTN_RIGHT / BTN_MIDDLE /
# BTN_SIDE / BTN_EXTRA / any KEY_* / none.
# Combine keys with "+": "KEY_LEFTALT+KEY_TAB".
# Pad buttons: BTN_A BTN_B BTN_X BTN_Y, LB RB LT RT,
# SELECT START MODE THUMBL THUMBR, DPAD_UP DPAD_DOWN DPAD_LEFT DPAD_RIGHT
# PlayStation: BTN_A = Cross, BTN_B = Circle, BTN_X = Square, BTN_Y = Triangle.
# DS3 L2/R2 are digital buttons (BTN_TL2/BTN_TR2) and work as LT/RT too.
[buttons]
RT = "BTN_LEFT"
RB = "BTN_RIGHT"
LB = "KEY_LEFTSHIFT"
LT = "KEY_LEFTCTRL"

MODE      = "KEY_LEFTMETA"  # 8BitDo "home" button -> Super
START     = "KEY_TAB"
SELECT    = "KEY_SPACE"
DPAD_UP    = "KEY_UP"
DPAD_DOWN  = "KEY_DOWN"
DPAD_LEFT  = "KEY_LEFT"
DPAD_RIGHT = "KEY_RIGHT"

BTN_A = "KEY_ENTER"
BTN_B = "KEY_ESC"
BTN_X = "KEY_LEFTALT+KEY_TAB"
BTN_Y = "BTN_MIDDLE"

THUMBL = "KEY_MINUS"
THUMBR = "KEY_KPPLUS"
)";

// Обрезает комментарий '#' вне кавычек.
static std::string strip_comment(const std::string& line) {
    bool in_str = false;
    char q = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (in_str) {
            if (c == '\\') { ++i; continue; }
            if (c == q) in_str = false;
        } else if (c == '"' || c == '\'') {
            in_str = true;
            q = c;
        } else if (c == '#') {
            return line.substr(0, i);
        }
    }
    return line;
}

static std::string unquote(const std::string& s) {
    if (s.size() < 2) return s;
    char q = s.front();
    if ((q != '"' && q != '\'') || s.back() != q) return s;
    std::string out;
    for (size_t i = 1; i + 1 < s.size(); ++i) {
        char c = s[i];
        if (c == '\\' && i + 2 < s.size()) {
            char n = s[++i];
            switch (n) {
                case 'n': out.push_back('\n'); break;
                case 't': out.push_back('\t'); break;
                case 'r': out.push_back('\r'); break;
                default: out.push_back(n); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

static Value parse_value(const std::string& raw) {
    std::string s = trim(raw);
    Value v;
    if (!s.empty() && (s.front() == '"' || s.front() == '\'')) {
        v.kind = Value::Str;
        v.str = unquote(s);
        return v;
    }
    if (s == "true" || s == "false") {
        v.kind = Value::Bool;
        v.flag = (s == "true");
        return v;
    }

    // Число только если strtod съел всю строку. Иначе это «голое» слово
    // (например, BTN_LEFT или touchpad) — не превращаем его молча в 0.
    char* end = nullptr;
    const double num = std::strtod(s.c_str(), &end);
    if (end && end != s.c_str() && *end == '\0') {
        v.kind = Value::Num;
        v.num = num;
        return v;
    }
    v.kind = Value::Str;
    v.str = s;
    return v;
}

// Минимальный TOML: секции [x], пары key = value, комментарии, кавычки.
static bool parse_toml(const std::string& text, Toml& out, std::string& err) {
    std::string section = "";
    size_t line_no = 0;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = (nl == std::string::npos) ? text.size() + 1 : nl + 1;
        ++line_no;

        line = trim(strip_comment(line));
        if (line.empty()) continue;

        if (line.front() == '[') {
            size_t close = line.find(']');
            if (close == std::string::npos) {
                err = "строка " + std::to_string(line_no) + ": нет ']'";
                return false;
            }
            section = trim(line.substr(1, close - 1));
            out[section];  // создать пустую секцию
            continue;
        }

        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            err = "строка " + std::to_string(line_no) + ": нет '='";
            return false;
        }
        std::string key = trim(line.substr(0, eq));
        std::string val = trim(line.substr(eq + 1));
        if (key.empty()) {
            err = "строка " + std::to_string(line_no) + ": пустой ключ";
            return false;
        }
        out[section][key] = parse_value(val);
    }
    return true;
}

static const Value* find_val(const Toml& t, const std::string& sec, const std::string& key) {
    auto s = t.find(sec);
    if (s == t.end()) return nullptr;
    auto k = s->second.find(key);
    return k == s->second.end() ? nullptr : &k->second;
}

static void apply_num(const Toml& t, const std::string& sec, const std::string& key, double& dst) {
    if (const Value* v = find_val(t, sec, key)) {
        if (v->kind == Value::Num) dst = v->num;
    }
}

static void apply_bool(const Toml& t, const std::string& sec, const std::string& key, bool& dst) {
    if (const Value* v = find_val(t, sec, key)) {
        if (v->kind == Value::Bool) dst = v->flag;
    }
}

static void apply_str(const Toml& t, const std::string& sec, const std::string& key, std::string& dst) {
    if (const Value* v = find_val(t, sec, key)) {
        if (v->kind == Value::Str) dst = v->str;
    }
}

static double clamp_value(double v, double lo, double hi) {
    if (!std::isfinite(v)) return lo;
    return std::clamp(v, lo, hi);
}

// Keep user values in a sane range: avoids division by zero and stuck keys.
static void sanitize(Config& c) {
    c.pointer.deadzone = clamp_value(c.pointer.deadzone, 0.0, 0.95);
    c.scroll.deadzone = clamp_value(c.scroll.deadzone, 0.0, 0.95);
    c.pointer.curve = clamp_value(c.pointer.curve, 0.1, 10.0);
    c.scroll.curve = clamp_value(c.scroll.curve, 0.1, 10.0);
    c.pointer.max_speed = clamp_value(c.pointer.max_speed, 0.0, 100000.0);
    c.scroll.max_speed = clamp_value(c.scroll.max_speed, 0.0, 1000.0);
    c.trigger_threshold = clamp_value(c.trigger_threshold, 0.01, 0.99);
    c.toggle.hold = std::max(0.0, c.toggle.hold);
}

static Config merge_config(const Toml& t, bool verbose) {
    Config c = Config::defaults();

    apply_str(t, "device", "name", c.device_name);
    apply_bool(t, "device", "grab", c.grab);

    apply_num(t, "pointer", "deadzone", c.pointer.deadzone);
    apply_num(t, "pointer", "curve", c.pointer.curve);
    apply_num(t, "pointer", "max_speed", c.pointer.max_speed);
    apply_bool(t, "pointer", "invert_x", c.pointer.invert_x);
    apply_bool(t, "pointer", "invert_y", c.pointer.invert_y);

    apply_num(t, "scroll", "deadzone", c.scroll.deadzone);
    apply_num(t, "scroll", "curve", c.scroll.curve);
    apply_num(t, "scroll", "max_speed", c.scroll.max_speed);
    apply_bool(t, "scroll", "invert_x", c.scroll.invert_x);
    apply_bool(t, "scroll", "invert_y", c.scroll.invert_y);
    apply_bool(t, "scroll", "hi_res", c.scroll.hi_res);
    apply_str(t, "scroll", "mode", c.scroll.mode);
    for (auto& ch : c.scroll.mode)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

    apply_num(t, "triggers", "threshold", c.trigger_threshold);

    apply_bool(t, "toggle", "enabled", c.toggle.enabled);
    apply_num(t, "toggle", "hold", c.toggle.hold);
    apply_bool(t, "toggle", "notify", c.toggle.notify);
    if (const Value* v = find_val(t, "toggle", "combo")) {
        if (v->kind == Value::Str) {
            std::vector<std::string> names;
            std::string part;
            for (char ch : v->str + "+") {
                if (ch != '+') {
                    part.push_back(ch);
                    continue;
                }
                std::string n = trim(part);
                part.clear();
                if (n.empty()) continue;
                for (auto& c2 : n)
                    c2 = static_cast<char>(std::toupper(static_cast<unsigned char>(c2)));
                names.push_back(n);
            }
            c.toggle.combo = names;
        }
    }

    // кнопки: дефолтные RT/RB + любые новые имена
    if (auto s = t.find("buttons"); s != t.end()) {
        for (const auto& [k, v] : s->second) {
            std::string name = k;
            for (auto& ch : name) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            c.buttons[name] = v.kind == Value::Str ? v.str : std::to_string(v.num);
        }
    }

    sanitize(c);
    if (verbose) {
        std::printf("конфиг: указатель %.0f px/с (deadzone %.2f, curve %.2f), "
                    "скролл %.1f щелчков/с, кнопок %zu\n",
                    c.pointer.max_speed, c.pointer.deadzone, c.pointer.curve,
                    c.scroll.max_speed, c.buttons.size());
    }
    return c;
}

Config Config::defaults() {
    Config c;
    c.buttons = {
        {"RT", "BTN_LEFT"},       {"RB", "BTN_RIGHT"},
        {"LB", "KEY_LEFTSHIFT"},  {"LT", "KEY_LEFTCTRL"},
        {"MODE", "KEY_LEFTMETA"}, {"START", "KEY_TAB"},
        {"SELECT", "KEY_SPACE"},  {"DPAD_UP", "KEY_UP"},
        {"DPAD_DOWN", "KEY_DOWN"}, {"DPAD_LEFT", "KEY_LEFT"},
        {"DPAD_RIGHT", "KEY_RIGHT"}, {"BTN_A", "KEY_ENTER"},
        {"BTN_B", "KEY_ESC"},     {"BTN_X", "KEY_LEFTALT+KEY_TAB"},
        {"BTN_Y", "BTN_MIDDLE"},  {"THUMBL", "KEY_MINUS"},
        {"THUMBR", "KEY_KPPLUS"},
    };
    c.toggle.combo = {"THUMBL", "THUMBR"};
    return c;
}

bool config_uses_touchpad(const Config& c) {
    return c.scroll.mode == "touchpad" || c.scroll.mode == "tpad";
}

std::string config_path() {
    const char* h = std::getenv("HOME");
    return std::string(h ? h : "") + "/.config/gpad-cpp/config.toml";
}

bool try_load_config(const std::string& path, bool verbose, Config& out) {
    namespace fs = std::filesystem;

    if (!fs::exists(path)) {
        std::error_code ec;
        fs::create_directories(fs::path(path).parent_path(), ec);
        std::ofstream f(path);
        if (f) {
            f << DEFAULT_CONFIG;
            if (verbose) std::printf("создан конфиг: %s\n", path.c_str());
        }
    }

    std::ifstream f(path);
    if (!f) {
        std::fprintf(stderr, "конфиг не прочитан (%s)\n", std::strerror(errno));
        return false;
    }
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());

    Toml t;
    std::string err;
    if (!parse_toml(text, t, err)) {
        std::fprintf(stderr, "конфиг не прочитан (%s)\n", err.c_str());
        return false;
    }
    out = merge_config(t, verbose);
    return true;
}

Config load_config(const std::string& path, bool verbose) {
    Config c;
    if (!try_load_config(path, verbose, c)) {
        std::fprintf(stderr, "беру значения по умолчанию\n");
        return Config::defaults();
    }
    return c;
}

ConfigWatcher::ConfigWatcher(std::string path) : path_(std::move(path)) {
    struct stat st {};
    if (::stat(path_.c_str(), &st) == 0) {
        last_ = st;
        primed_ = true;
    }
}

bool ConfigWatcher::changed() {
    struct stat st {};
    if (::stat(path_.c_str(), &st) != 0) return false;

    const bool diff = !primed_ || st.st_dev != last_.st_dev ||
                      st.st_ino != last_.st_ino || st.st_size != last_.st_size ||
                      st.st_mtim.tv_sec != last_.st_mtim.tv_sec ||
                      st.st_mtim.tv_nsec != last_.st_mtim.tv_nsec;
    last_ = st;
    primed_ = true;
    return diff;
}
