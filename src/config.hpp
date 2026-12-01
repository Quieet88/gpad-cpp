#pragma once

#include <sys/stat.h>

#include <map>
#include <string>
#include <vector>

struct Value {
    enum Kind { Num, Bool, Str } kind = Str;
    double num = 0.0;
    bool flag = false;
    std::string str;
};

using Section = std::map<std::string, Value>;
using Toml = std::map<std::string, Section>;

struct Config {
    std::string device_name;
    bool grab = false;

    struct {
        double deadzone = 0.06;
        double curve = 2.2;
        double max_speed = 1600.0;
        bool invert_x = false;
        bool invert_y = false;
    } pointer;

    struct {
        double deadzone = 0.10;
        double curve = 2.0;
        double max_speed = 12.0;
        bool invert_x = false;
        bool invert_y = true;
        bool hi_res = true;
        std::string mode = "touchpad";  // wheel | touchpad
    } scroll;

    double trigger_threshold = 0.25;

    struct {
        bool enabled = true;
        std::vector<std::string> combo;
        double hold = 1.0;
        bool notify = true;
    } toggle;

    std::map<std::string, std::string> buttons;

    static Config defaults();
};

bool config_uses_touchpad(const Config& c);

std::string config_path();

// Loads and validates the config. On a parse error falls back to defaults.
Config load_config(const std::string& path, bool verbose);

// Same, but reports parse errors instead of silently falling back. Used by the
// live reload so a typo does not reset the running configuration.
bool try_load_config(const std::string& path, bool verbose, Config& out);

// Watches the config file for mtime/size/inode changes.
class ConfigWatcher {
public:
    explicit ConfigWatcher(std::string path);

    const std::string& path() const { return path_; }

    // True once per observed change. Always refreshes the stored snapshot.
    bool changed();

private:
    std::string path_;
    struct stat last_{};
    bool primed_ = false;
};
