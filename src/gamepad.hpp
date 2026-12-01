#pragma once

#include <libevdev/libevdev-uinput.h>
#include <libevdev/libevdev.h>

#include <chrono>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "config.hpp"
#include "constants.hpp"

class GamepadMouse {
public:
    GamepadMouse(Config cfg, bool verbose);
    ~GamepadMouse();

    GamepadMouse(const GamepadMouse&) = delete;
    GamepadMouse& operator=(const GamepadMouse&) = delete;

    using clock = std::chrono::steady_clock;

    const std::string& device_hint() const { return cfg_.device_name; }
    const std::string& uinput_devnode();
    bool uses_touchpad() const { return touchpad_mode(); }
    const std::string& touchpad_devnode();

    bool open_pad(const std::string& path);
    void close_pad();
    const char* pad_name() const { return pad_ ? libevdev_get_name(pad_) : ""; }

    void grab();
    void ungrab();

    // Главный цикл на открытом устройстве; false = устройство отвалилось или
    // конфиг сменил [device] name (нужно переподключиться).
    bool loop(ConfigWatcher* watcher);

    // Применить новый конфиг на лету: отпустить старые действия, обновить
    // параметры и, если нужно, пересоздать виртуальные устройства.
    void apply_config(Config next);

    // Перечитать конфиг, если файл изменился (или force). Возвращает true,
    // если новый конфиг был применён. Работает и без открытого геймпада.
    bool poll_config(ConfigWatcher& watcher, bool force = false);

    // ---- самопроверка: прогнать тики без реального геймпада ----
    void selftest_sticks(double rx, double ry, double sx, double sy);
    void tick_for_selftest(double dt) { tick(dt); }

    bool paused() const { return paused_; }
    void release_all_public() { release_all(); }
    void reset_input_state_public() { reset_input_state(); }
    void end_scroll_public() {
        if (touchpad_mode()) tp_end();
    }

private:
    static clock::duration us(double seconds);

    void make_uinput();
    bool touchpad_mode() const;
    void make_touchpad();
    void recreate_outputs();

    void tp_write(int type, int code, int value);
    void tp_syn();
    void tp_pos(int slot, int x, int y);
    void tp_begin(double x, double y);
    void tp_resume();
    void tp_continue();
    void tp_stop();
    void tp_release_step();
    bool tp_release_pending() const { return tp_hold_ || tp_release_; }
    clock::time_point tp_release_deadline() const {
        return tp_hold_ ? tp_hold_at_ : tp_release_at_;
    }
    void tp_end();
    void tp_move(double dx, double dy);
    void tp_drive(double rate_v, double rate_h, double dt);

    void press(int code, int value);
    void rel(int code, int value);
    std::vector<int> action_codes(const std::string& name);
    void release_sent(const std::string& name);
    void release_all();
    void reset_input_state();

    void set_button(const std::string& name, bool pressed);
    void say(const char* msg);
    void toggle_pause();
    void combo_tick(double dt);
    bool combo_counting() const;

    bool read_events();
    void handle(const input_event& ev);
    void set_stick_axis(int stick, int axis, int code, int value);
    void handle_abs(int code, int value);
    void trigger_edge(const std::string& name, int idx);
    void dpad_axis(const std::string& axis, int value);

    void tick(double dt);

    Config cfg_;
    bool verbose_;
    bool paused_ = false;
    bool grabbed_ = false;
    bool active_ = false;
    bool wrote_ = false;
    bool combo_active_ = false;
    bool combo_enabled_ = false;
    bool reopen_ = false;
    double combo_timer_ = 0.0;

    std::set<std::string> combo_;
    std::set<std::string> held_;
    std::set<std::string> sent_;
    std::unordered_map<int, unsigned> key_refs_;

    double left_[2]{0.0, 0.0};
    double right_[2]{0.0, 0.0};
    double trigger_[2]{0.0, 0.0};
    bool trigger_btn_[2]{false, false};

    double acc_x_ = 0.0, acc_y_ = 0.0;
    double acc_hi_v_ = 0.0, acc_hi_h_ = 0.0;
    double acc_v_ = 0.0, acc_h_ = 0.0;

    libevdev* pad_ = nullptr;
    int pad_fd_ = -1;
    libevdev* uidev_ = nullptr;
    libevdev_uinput* ui_ = nullptr;
    std::string devnode_;

    libevdev* tpad_dev_ = nullptr;
    libevdev_uinput* tpad_ui_ = nullptr;
    std::string tpad_node_;
    bool tp_active_ = false;
    bool tp_hold_ = false;
    bool tp_release_ = false;
    bool scroll_moving_ = false;
    clock::time_point tp_hold_at_{};
    clock::time_point tp_release_at_{};
    double tp_x_ = TP_START, tp_y_ = TP_START;
    int tp_id_ = 0;
};
