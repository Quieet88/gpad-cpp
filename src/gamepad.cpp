#include "gamepad.hpp"

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <utility>

extern char** environ;

GamepadMouse::GamepadMouse(Config cfg, bool verbose)
    : cfg_(std::move(cfg)), verbose_(verbose) {
    for (const auto& n : cfg_.toggle.combo) combo_.insert(n);
    combo_enabled_ = cfg_.toggle.enabled && !combo_.empty();
    make_uinput();
    if (touchpad_mode()) make_touchpad();
}

GamepadMouse::~GamepadMouse() {
    if (touchpad_mode()) tp_end();
    if (tpad_ui_) libevdev_uinput_destroy(tpad_ui_);
    if (tpad_dev_) libevdev_free(tpad_dev_);
    if (ui_) libevdev_uinput_destroy(ui_);
    if (uidev_) libevdev_free(uidev_);
    if (pad_) libevdev_free(pad_);
    if (pad_fd_ >= 0) ::close(pad_fd_);
}

const std::string& GamepadMouse::uinput_devnode() {
    devnode_ = libevdev_uinput_get_devnode(ui_) ? libevdev_uinput_get_devnode(ui_) : "";
    return devnode_;
}

const std::string& GamepadMouse::touchpad_devnode() {
    tpad_node_ = (tpad_ui_ && libevdev_uinput_get_devnode(tpad_ui_))
                     ? libevdev_uinput_get_devnode(tpad_ui_)
                     : "";
    return tpad_node_;
}

bool GamepadMouse::open_pad(const std::string& path) {
    pad_fd_ = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
    if (pad_fd_ < 0) return false;
    if (libevdev_new_from_fd(pad_fd_, &pad_) < 0) {
        ::close(pad_fd_);
        pad_fd_ = -1;
        pad_ = nullptr;
        return false;
    }
    return true;
}

void GamepadMouse::close_pad() {
    if (pad_) {
        libevdev_free(pad_);
        pad_ = nullptr;
    }
    if (pad_fd_ >= 0) {
        ::close(pad_fd_);
        pad_fd_ = -1;
    }
}

void GamepadMouse::grab() {
    if (!cfg_.grab || !pad_ || grabbed_) return;
    int rc = libevdev_grab(pad_, LIBEVDEV_GRAB);
    if (rc < 0)
        std::fprintf(stderr, "не смог захватить устройство: %s\n", std::strerror(-rc));
    else
        grabbed_ = true;
}

void GamepadMouse::ungrab() {
    if (pad_ && grabbed_) {
        libevdev_grab(pad_, LIBEVDEV_UNGRAB);
        grabbed_ = false;
    }
}

// ---- главный цикл на открытом устройстве; false = переподключиться ----
bool GamepadMouse::loop(ConfigWatcher* watcher) {
    auto now = clock::now();
    auto last_tick = now;
    auto next_tick = now + us(TICK);
    auto next_cfg = now + us(CONFIG_POLL);

    const bool trace = std::getenv("GM_TRACE") != nullptr;
    uint64_t n_poll = 0, n_tick = 0;
    auto t_report = now;

    while (!g_stop) {
        now = clock::now();

        // Таймаут нужен, пока движется стик (250 Гц), идёт отсчёт удержания
        // комбо, держим «палец» после скролла или пора проверить конфиг.
        const bool busy = active_ || combo_counting() || tp_release_pending();
        clock::duration wait = clock::duration::max();
        if (busy) {
            wait = active_ ? (next_tick - now) : us(IDLE_TICK);
            if (tp_release_pending()) {
                auto rel = tp_release_deadline() - now;
                if (rel < wait) wait = rel;
            }
        }
        if (watcher) {
            auto cw = next_cfg - now;
            if (cw < wait) wait = cw;
        }

        timespec ts{};
        const timespec* tsp = nullptr;
        if (wait != clock::duration::max()) {
            if (wait < clock::duration::zero()) wait = clock::duration::zero();
            auto secs = std::chrono::duration_cast<std::chrono::seconds>(wait);
            ts.tv_sec = static_cast<time_t>(secs.count());
            ts.tv_nsec = static_cast<long>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(wait - secs).count());
            tsp = &ts;
        }

        pollfd pfd{pad_fd_, POLLIN, 0};
        int pr = ::ppoll(&pfd, 1, tsp, nullptr);
        ++n_poll;
        if (pr < 0 && errno != EINTR) return false;
        if (pr > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            return false;  // устройство отвалилось
        }
        bool got_event = false;
        if (pr > 0 && (pfd.revents & POLLIN)) {
            if (!read_events()) return false;
            got_event = true;
        }

        now = clock::now();
        if (got_event) next_tick = std::min(next_tick, now);
        // Проснулись из простоя по событию: не интегрируем весь период
        // ожидания, иначе первый тик даст рывок курсора. Это верно и когда
        // ppoll ждал не бесконечно, а с таймаутом опроса конфига.
        if (!busy && got_event) last_tick = now;
        if (now >= next_tick) {
            double dt = std::chrono::duration<double>(now - last_tick).count();
            dt = std::min(dt, 0.05);
            last_tick = now;
            tick(dt);
            ++n_tick;
            next_tick = now + us(active_ ? TICK : IDLE_TICK);
        }

        // Живое применение конфига: по SIGHUP или при изменении файла.
        if (watcher) {
            bool forced = false;
            if (g_reload) {
                g_reload = 0;
                forced = true;
            }
            if (now >= next_cfg || forced) {
                next_cfg = now + us(CONFIG_POLL);
                poll_config(*watcher, forced);
            }
        } else if (g_reload) {
            g_reload = 0;
        }

        if (reopen_) {
            reopen_ = false;
            return false;
        }

        if (trace && std::chrono::duration<double>(now - t_report).count() >= 1.0) {
            std::printf("trace: polls/s=%llu ticks/s=%llu active=%d\n",
                        static_cast<unsigned long long>(n_poll),
                        static_cast<unsigned long long>(n_tick), active_ ? 1 : 0);
            std::fflush(stdout);
            n_poll = n_tick = 0;
            t_report = now;
        }
    }
    return false;
}

void GamepadMouse::apply_config(Config next) {
    const bool old_tp = touchpad_mode();
    const bool new_tp = config_uses_touchpad(next);
    // Смена режима прокрутки или hi_res меняет набор возможностей uinput.
    const bool outputs_changed =
        old_tp != new_tp || (!new_tp && next.scroll.hi_res != cfg_.scroll.hi_res);
    const bool device_changed = next.device_name != cfg_.device_name;
    const bool actions_changed =
        next.buttons != cfg_.buttons || next.trigger_threshold != cfg_.trigger_threshold;
    const bool combo_changed = next.toggle.combo != cfg_.toggle.combo ||
                               next.toggle.enabled != cfg_.toggle.enabled ||
                               next.toggle.hold != cfg_.toggle.hold;

    if (old_tp) tp_end();
    // Отпускаем кнопки только если реально изменились действия: правка
    // скорости или режима прокрутки не должна сбрасывать зажатые клавиши.
    if (actions_changed) release_all();

    cfg_ = std::move(next);
    combo_.clear();
    for (const auto& n : cfg_.toggle.combo) combo_.insert(n);
    combo_enabled_ = cfg_.toggle.enabled && !combo_.empty();
    if (combo_changed) {
        combo_timer_ = 0.0;
        combo_active_ = false;
    }

    if (outputs_changed) recreate_outputs();

    if (!paused_) {
        if (cfg_.grab)
            grab();
        else
            ungrab();
    } else if (!combo_enabled_) {
        // Пауза была включена, но новый конфиг убрал комбо — иначе выйти из
        // неё было бы нечем.
        paused_ = false;
        if (cfg_.grab) grab();
        if (verbose_) {
            std::printf("пауза снята: комбо в конфиге отключено\n");
            std::fflush(stdout);
        }
    }
    if (device_changed && pad_) reopen_ = true;

    if (verbose_) {
        std::printf("конфиг применён: кнопок %zu, режим %s\n", cfg_.buttons.size(),
                    new_tp ? "touchpad" : "wheel");
        std::fflush(stdout);
    }
}

bool GamepadMouse::poll_config(ConfigWatcher& watcher, bool force) {
    const bool changed = watcher.changed();  // всегда обновляем снимок файла
    if (!force && !changed) return false;

    Config next;
    if (!try_load_config(watcher.path(), verbose_, next)) return false;
    apply_config(std::move(next));
    return true;
}

void GamepadMouse::selftest_sticks(double rx, double ry, double sx, double sy) {
    right_[0] = rx;
    right_[1] = ry;
    left_[0] = sx;
    left_[1] = sy;
}

// ---- нажатия ----
void GamepadMouse::set_button(const std::string& name, bool pressed) {
    bool was = held_.count(name) > 0;
    if (pressed == was) return;

    if (pressed) {
        held_.insert(name);
        if (paused_) return;  // на паузе пад полностью свободен
        if (combo_active_ && combo_.count(name)) return;
        auto codes = action_codes(name);
        if (!codes.empty()) {
            for (int c : codes) press(c, 1);
            sent_.insert(name);
        }
    } else {
        held_.erase(name);
        if (sent_.count(name)) {
            sent_.erase(name);
            auto codes = action_codes(name);
            for (auto it = codes.rbegin(); it != codes.rend(); ++it) press(*it, 0);
        }
    }
    if (verbose_) {
        auto it = cfg_.buttons.find(name);
        const char* act = it == cfg_.buttons.end() ? "none" : it->second.c_str();
        std::printf("%s %s -> %s\n", pressed ? "↓" : "↑", name.c_str(), act);
        std::fflush(stdout);
    }
}

GamepadMouse::clock::duration GamepadMouse::us(double seconds) {
    return std::chrono::duration_cast<clock::duration>(
        std::chrono::duration<double>(seconds));
}

// ---- uinput ----
void GamepadMouse::make_uinput() {
    uidev_ = libevdev_new();
    libevdev_set_name(uidev_, VIRTUAL_NAME);
    libevdev_set_id_vendor(uidev_, 0x1d6b);
    libevdev_set_id_product(uidev_, 0x0110);
    libevdev_set_id_version(uidev_, 1);
    libevdev_set_id_bustype(uidev_, BUS_USB);
    libevdev_enable_property(uidev_, INPUT_PROP_POINTER);

    libevdev_enable_event_type(uidev_, EV_REL);
    libevdev_enable_event_code(uidev_, EV_REL, REL_X, nullptr);
    libevdev_enable_event_code(uidev_, EV_REL, REL_Y, nullptr);
    if (!touchpad_mode()) {  // в режиме тачпада колесо не нужно
        libevdev_enable_event_code(uidev_, EV_REL, REL_WHEEL, nullptr);
        libevdev_enable_event_code(uidev_, EV_REL, REL_HWHEEL, nullptr);
        if (cfg_.scroll.hi_res) {
            libevdev_enable_event_code(uidev_, EV_REL, REL_WHEEL_HI_RES, nullptr);
            libevdev_enable_event_code(uidev_, EV_REL, REL_HWHEEL_HI_RES, nullptr);
        }
    }

    libevdev_enable_event_type(uidev_, EV_KEY);
    for (const auto& [name, code] : key_map())
        libevdev_enable_event_code(uidev_, EV_KEY, code, nullptr);

    int rc = libevdev_uinput_create_from_device(uidev_, LIBEVDEV_UINPUT_OPEN_MANAGED, &ui_);
    if (rc < 0) {
        std::fprintf(stderr, "не смог создать виртуальное устройство: %s\n",
                     std::strerror(-rc));
        std::exit(1);
    }
}

bool GamepadMouse::touchpad_mode() const {
    return config_uses_touchpad(cfg_);
}

void GamepadMouse::recreate_outputs() {
    if (tpad_ui_) {
        libevdev_uinput_destroy(tpad_ui_);
        tpad_ui_ = nullptr;
    }
    if (tpad_dev_) {
        libevdev_free(tpad_dev_);
        tpad_dev_ = nullptr;
    }
    if (ui_) {
        libevdev_uinput_destroy(ui_);
        ui_ = nullptr;
    }
    if (uidev_) {
        libevdev_free(uidev_);
        uidev_ = nullptr;
    }
    devnode_.clear();
    tpad_node_.clear();
    tp_active_ = tp_hold_ = tp_release_ = false;
    scroll_moving_ = false;
    make_uinput();
    if (touchpad_mode()) make_touchpad();
}

// ---- виртуальный тачпад: плавный скролл двумя «пальцами» ----
void GamepadMouse::make_touchpad() {
    tpad_dev_ = libevdev_new();
    libevdev_set_name(tpad_dev_, TOUCHPAD_NAME);
    libevdev_set_id_vendor(tpad_dev_, 0x1d6b);
    libevdev_set_id_product(tpad_dev_, 0x0111);
    libevdev_set_id_version(tpad_dev_, 1);
    libevdev_set_id_bustype(tpad_dev_, BUS_USB);
    libevdev_enable_property(tpad_dev_, INPUT_PROP_POINTER);

    libevdev_enable_event_type(tpad_dev_, EV_ABS);
    auto abs_code = [&](int code, int minimum, int maximum, int res) {
        input_absinfo ai{};
        ai.minimum = minimum;
        ai.maximum = maximum;
        ai.resolution = res;
        libevdev_enable_event_code(tpad_dev_, EV_ABS, code, &ai);
    };
    abs_code(ABS_X, 0, TP_MAX, TP_RES);
    abs_code(ABS_Y, 0, TP_MAX, TP_RES);
    abs_code(ABS_PRESSURE, 0, 255, 0);
    abs_code(ABS_MT_SLOT, 0, 1, 0);
    abs_code(ABS_MT_TOUCH_MAJOR, 0, 255, 0);
    abs_code(ABS_MT_PRESSURE, 0, 255, 0);
    abs_code(ABS_MT_POSITION_X, 0, TP_MAX, TP_RES);
    abs_code(ABS_MT_POSITION_Y, 0, TP_MAX, TP_RES);
    abs_code(ABS_MT_TRACKING_ID, 0, 65535, 0);

    libevdev_enable_event_type(tpad_dev_, EV_KEY);
    libevdev_enable_event_code(tpad_dev_, EV_KEY, BTN_LEFT, nullptr);
    libevdev_enable_event_code(tpad_dev_, EV_KEY, BTN_RIGHT, nullptr);
    libevdev_enable_event_code(tpad_dev_, EV_KEY, BTN_MIDDLE, nullptr);
    libevdev_enable_event_code(tpad_dev_, EV_KEY, BTN_TOUCH, nullptr);
    libevdev_enable_event_code(tpad_dev_, EV_KEY, BTN_TOOL_FINGER, nullptr);
    libevdev_enable_event_code(tpad_dev_, EV_KEY, BTN_TOOL_DOUBLETAP, nullptr);

    int rc = libevdev_uinput_create_from_device(tpad_dev_, LIBEVDEV_UINPUT_OPEN_MANAGED, &tpad_ui_);
    if (rc < 0) {
        std::fprintf(stderr, "не смог создать виртуальный тачпад: %s\n",
                     std::strerror(-rc));
        std::exit(1);
    }
}

void GamepadMouse::tp_write(int type, int code, int value) {
    if (tpad_ui_) libevdev_uinput_write_event(tpad_ui_, type, code, value);
}

void GamepadMouse::tp_syn() {
    tp_write(EV_SYN, SYN_REPORT, 0);
}

void GamepadMouse::tp_pos(int slot, int x, int y) {
    tp_write(EV_ABS, ABS_MT_SLOT, slot);
    tp_write(EV_ABS, ABS_MT_POSITION_X, x);
    tp_write(EV_ABS, ABS_MT_POSITION_Y, y);
}

void GamepadMouse::tp_begin(double x, double y) {
    tp_x_ = x;
    tp_y_ = y;
    tp_hold_ = false;
    tp_release_ = false;
    int cx = static_cast<int>(std::lround(x));
    int cy = static_cast<int>(std::lround(y));
    tp_write(EV_ABS, ABS_MT_SLOT, 0);
    tp_write(EV_ABS, ABS_MT_TRACKING_ID, ++tp_id_ % 60000);
    tp_write(EV_ABS, ABS_MT_PRESSURE, 120);
    tp_write(EV_ABS, ABS_MT_SLOT, 1);
    tp_write(EV_ABS, ABS_MT_TRACKING_ID, ++tp_id_ % 60000);
    tp_write(EV_ABS, ABS_MT_PRESSURE, 120);
    tp_pos(0, cx, cy);
    tp_pos(1, cx, cy + TP_FINGER_GAP);
    tp_write(EV_ABS, ABS_X, cx);
    tp_write(EV_ABS, ABS_Y, cy);
    tp_write(EV_ABS, ABS_PRESSURE, 120);
    tp_write(EV_ABS, ABS_MT_SLOT, 0);
    tp_write(EV_KEY, BTN_TOUCH, 1);
    // Два пальца: только DOUBLETAP. FINGER=1 одновременно с DOUBLETAP —
    // недопустимое состояние, libinput ругается «Invalid fake finger state».
    tp_write(EV_KEY, BTN_TOOL_FINGER, 0);
    tp_write(EV_KEY, BTN_TOOL_DOUBLETAP, 1);
    tp_syn();
    tp_active_ = true;
}

// Прокрутка продолжилась, пока первый палец ещё на тачпаде.
void GamepadMouse::tp_resume() {
    int cx = static_cast<int>(std::lround(tp_x_));
    int cy = static_cast<int>(std::lround(tp_y_));
    tp_write(EV_ABS, ABS_MT_SLOT, 1);
    tp_write(EV_ABS, ABS_MT_TRACKING_ID, ++tp_id_ % 60000);
    tp_write(EV_ABS, ABS_MT_PRESSURE, 120);
    tp_pos(1, cx, cy + TP_FINGER_GAP);
    tp_write(EV_ABS, ABS_MT_SLOT, 0);
    tp_write(EV_KEY, BTN_TOOL_FINGER, 0);
    tp_write(EV_KEY, BTN_TOOL_DOUBLETAP, 1);
    tp_syn();
    tp_hold_ = false;
    tp_release_ = false;
    tp_active_ = true;
}

// Прокрутка продолжилась, пока оба пальца ещё на тачпаде (ждём перед
// снятием второго) — просто снимаем паузу, ничего не пересоздавая.
void GamepadMouse::tp_continue() {
    tp_hold_ = false;
    tp_release_ = false;
    tp_active_ = true;
}

// Конец прокрутки. Сразу пальцы не поднимаем: сначала держим оба
// неподвижно TP_FLING_GUARD секунд, чтобы axis_stop пришёл позже
// kFlingStartTimeoutMs (200 мс) в Chromium — иначе он запускает
// «инерцию» (fling). Затем снимаем второй палец, а первый держим ещё
// TP_TAP_GUARD секунд: иначе короткий жест libinput примет за
// двухпальцевый тап, а в Wayfire включён tap_to_click (ложный ПКМ).
void GamepadMouse::tp_stop() {
    if (!tp_active_) return;
    tp_active_ = false;
    tp_hold_ = true;
    tp_hold_at_ = clock::now() + us(TP_FLING_GUARD);
}

void GamepadMouse::tp_release_step() {
    auto now = clock::now();
    if (tp_active_) {
        tp_hold_ = false;
        tp_release_ = false;
        return;
    }
    if (tp_hold_) {
        if (now < tp_hold_at_) return;
        tp_write(EV_ABS, ABS_MT_SLOT, 1);
        tp_write(EV_ABS, ABS_MT_TRACKING_ID, -1);
        tp_write(EV_ABS, ABS_MT_SLOT, 0);
        tp_write(EV_KEY, BTN_TOOL_DOUBLETAP, 0);
        tp_write(EV_KEY, BTN_TOOL_FINGER, 1);
        tp_syn();
        tp_hold_ = false;
        tp_release_ = true;
        tp_release_at_ = now + us(TP_TAP_GUARD);
        return;
    }
    if (!tp_release_ || now < tp_release_at_) return;
    tp_write(EV_ABS, ABS_MT_SLOT, 0);
    tp_write(EV_ABS, ABS_MT_TRACKING_ID, -1);
    tp_write(EV_KEY, BTN_TOUCH, 0);
    tp_write(EV_KEY, BTN_TOOL_FINGER, 0);
    tp_syn();
    tp_release_ = false;
}

void GamepadMouse::tp_end() {
    if (!tp_active_ && !tp_hold_ && !tp_release_) return;
    tp_write(EV_ABS, ABS_MT_SLOT, 0);
    tp_write(EV_ABS, ABS_MT_TRACKING_ID, -1);
    tp_write(EV_ABS, ABS_MT_SLOT, 1);
    tp_write(EV_ABS, ABS_MT_TRACKING_ID, -1);
    tp_write(EV_ABS, ABS_MT_SLOT, 0);
    tp_write(EV_KEY, BTN_TOUCH, 0);
    tp_write(EV_KEY, BTN_TOOL_FINGER, 0);
    tp_write(EV_KEY, BTN_TOOL_DOUBLETAP, 0);
    tp_syn();
    tp_active_ = false;
    tp_hold_ = false;
    tp_release_ = false;
}

void GamepadMouse::tp_move(double dx, double dy) {
    tp_x_ += dx;
    tp_y_ += dy;
    int cx = static_cast<int>(std::lround(tp_x_));
    int cy = static_cast<int>(std::lround(tp_y_));
    tp_pos(0, cx, cy);
    tp_pos(1, cx, cy + TP_FINGER_GAP);
    tp_write(EV_ABS, ABS_X, cx);
    tp_write(EV_ABS, ABS_Y, cy);
    tp_write(EV_ABS, ABS_MT_SLOT, 0);
    tp_syn();
}

void GamepadMouse::tp_drive(double rate_v, double rate_h, double dt) {
    if (!tp_active_) {
        if (tp_hold_) tp_continue();
        else if (tp_release_) tp_resume();
        else tp_begin(TP_START, TP_START);
    }
    // Пальцы двигаются в сторону движения стика; знак калибруется.
    double dx = TP_SIGN_X * rate_h * TP_UNITS_PER_NOTCH * dt;
    double dy = TP_SIGN_Y * rate_v * TP_UNITS_PER_NOTCH * dt;
    tp_move(dx, dy);
    if (tp_x_ < TP_MARGIN || tp_x_ > TP_MAX - TP_MARGIN ||
        tp_y_ < TP_MARGIN || tp_y_ > TP_MAX - TP_MARGIN) {
        tp_end();
        tp_begin(TP_START, TP_START);
    }
}

void GamepadMouse::press(int code, int value) {
    // Several buttons or overlapping combos may target the same key: emit
    // only real transitions, so releasing one source keeps the key held.
    auto it = key_refs_.find(code);
    if (value) {
        if (it != key_refs_.end()) {
            ++it->second;
            return;
        }
        key_refs_[code] = 1;
    } else {
        if (it == key_refs_.end()) return;
        if (--it->second > 0) return;
        key_refs_.erase(it);
    }
    libevdev_uinput_write_event(ui_, EV_KEY, code, value);
    libevdev_uinput_write_event(ui_, EV_SYN, SYN_REPORT, 0);
}

void GamepadMouse::rel(int code, int value) {
    libevdev_uinput_write_event(ui_, EV_REL, code, value);
    wrote_ = true;
}

std::vector<int> GamepadMouse::action_codes(const std::string& name) {
    std::vector<int> out;
    auto it = cfg_.buttons.find(name);
    if (it == cfg_.buttons.end()) return out;
    std::string action = trim(it->second);
    if (action.empty() || lower(action) == "none") return out;

    std::string part;
    for (char ch : action + "+") {
        if (ch != '+') {
            part.push_back(ch);
            continue;
        }
        std::string p = trim(part);
        part.clear();
        if (p.empty()) continue;
        auto k = key_map().find(p);
        if (k == key_map().end()) {
            std::fprintf(stderr, "неизвестное действие '%s' для кнопки %s\n",
                         p.c_str(), name.c_str());
            continue;
        }
        out.push_back(k->second);
    }
    return out;
}

void GamepadMouse::release_sent(const std::string& name) {
    if (!sent_.count(name)) return;
    sent_.erase(name);
    auto codes = action_codes(name);
    for (auto it = codes.rbegin(); it != codes.rend(); ++it) press(*it, 0);
}

void GamepadMouse::release_all() {
    std::vector<std::string> copy(sent_.begin(), sent_.end());
    for (const auto& n : copy) release_sent(n);
    held_.clear();
}

// Drop analog state after a disconnect: evdev does not replay the current
// stick position, so stale values would keep moving the pointer/scroll.
void GamepadMouse::reset_input_state() {
    left_[0] = left_[1] = 0.0;
    right_[0] = right_[1] = 0.0;
    trigger_[0] = trigger_[1] = 0.0;
    trigger_btn_[0] = trigger_btn_[1] = false;
    active_ = false;
    scroll_moving_ = false;
    acc_x_ = acc_y_ = 0.0;
    acc_hi_v_ = acc_hi_h_ = 0.0;
    acc_v_ = acc_h_ = 0.0;
    combo_timer_ = 0.0;
    combo_active_ = false;
}

void GamepadMouse::say(const char* msg) {
    std::printf("%s\n", msg);
    std::fflush(stdout);
    if (!cfg_.toggle.notify) return;

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    const char* args[] = {"notify-send", "-a", VIRTUAL_NAME, "-t", "1500",
                          "Геймпад", msg};
    std::vector<char*> argv;
    for (const char* a : args) argv.push_back(const_cast<char*>(a));
    argv.push_back(nullptr);
    pid_t pid = 0;
    posix_spawnp(&pid, "notify-send", &fa, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
}

void GamepadMouse::toggle_pause() {
    paused_ = !paused_;
    acc_x_ = acc_y_ = 0.0;
    acc_hi_v_ = acc_hi_h_ = 0.0;
    acc_v_ = acc_h_ = 0.0;
    if (paused_) {
        if (touchpad_mode()) tp_end();
        release_all();
        ungrab();
        say("⏸ пауза — геймпад свободен для игр");
    } else {
        grab();
        say("▶ снова управляю мышью");
    }
}

void GamepadMouse::combo_tick(double dt) {
    if (!combo_enabled_) return;
    bool all = true;
    for (const auto& n : combo_)
        if (!held_.count(n)) {
            all = false;
            break;
        }

    if (all) {
        combo_timer_ += dt;
        if (!combo_active_ && combo_timer_ >= cfg_.toggle.hold) {
            combo_active_ = true;
            std::vector<std::string> to_release;
            for (const auto& n : sent_)
                if (combo_.count(n)) to_release.push_back(n);
            for (const auto& n : to_release) release_sent(n);
            toggle_pause();
        }
    } else {
        combo_timer_ = 0.0;
        combo_active_ = false;
    }
}

// Идёт ли сейчас отсчёт удержания комбо (нужно просыпаться по таймеру).
bool GamepadMouse::combo_counting() const {
    if (!combo_enabled_ || combo_active_ || combo_.empty()) return false;
    for (const auto& n : combo_)
        if (!held_.count(n)) return false;
    return true;
}

// ---- чтение ----
bool GamepadMouse::read_events() {
    input_event ev{};
    unsigned flags = LIBEVDEV_READ_FLAG_NORMAL;
    for (;;) {
        int rc = libevdev_next_event(pad_, flags, &ev);
        if (rc == LIBEVDEV_READ_STATUS_SUCCESS) {
            handle(ev);
            flags = LIBEVDEV_READ_FLAG_NORMAL;
        } else if (rc == LIBEVDEV_READ_STATUS_SYNC) {
            // состояние изменилось, пока нас не было: события несут актуальные значения
            handle(ev);
            flags = LIBEVDEV_READ_FLAG_SYNC;
        } else {
            if (rc == -ENODEV) return false;  // пад отключился
            break;                            // -EAGAIN
        }
    }
    return true;
}

void GamepadMouse::handle(const input_event& ev) {
    if (ev.type == EV_ABS) {
        handle_abs(ev.code, ev.value);
    } else if (ev.type == EV_KEY) {
        const bool down = ev.value != 0;

        // L2/R2: DS3 sends BTN_TL2/BTN_TR2, DS4/DualSense send ABS_Z/ABS_RZ.
        // Combine both paths so a pad exposing both does not double-trigger.
        if (ev.code == BTN_TL2) {
            trigger_btn_[0] = down;
            trigger_edge("LT", 0);
            return;
        }
        if (ev.code == BTN_TR2) {
            trigger_btn_[1] = down;
            trigger_edge("RT", 1);
            return;
        }

        // Prefer the matching ABS_HAT0X/Y axis when the pad has it;
        // BTN_DPAD_* is only a fallback for the other axis.
        if (ev.code == BTN_DPAD_UP || ev.code == BTN_DPAD_DOWN) {
            if (libevdev_has_event_code(pad_, EV_ABS, ABS_HAT0Y)) return;
        } else if (ev.code == BTN_DPAD_LEFT || ev.code == BTN_DPAD_RIGHT) {
            if (libevdev_has_event_code(pad_, EV_ABS, ABS_HAT0X)) return;
        }

        const auto& names = pad_code_names();
        auto it = names.find(ev.code);
        if (it != names.end()) set_button(it->second, down);
    }
}

// Дрожание стика внутри мёртвой зоны будит ppoll, но не поднимает частоту:
// таймер 250 Гц включается по active_ в tick().
// stick: 0 = левый (скролл), 1 = правый (курсор); axis: 0 = X, 1 = Y.
void GamepadMouse::set_stick_axis(int stick, int axis, int code, int value) {
    double* s = stick == 0 ? left_ : right_;
    s[axis] = norm_axis(libevdev_get_abs_info(pad_, code), value);
}

void GamepadMouse::handle_abs(int code, int value) {
    switch (code) {
        case ABS_X:
            set_stick_axis(0, 0, ABS_X, value);
            break;
        case ABS_Y:
            set_stick_axis(0, 1, ABS_Y, value);
            break;
        case ABS_RX:
            set_stick_axis(1, 0, ABS_RX, value);
            break;
        case ABS_RY:
            set_stick_axis(1, 1, ABS_RY, value);
            break;
        case ABS_Z:
            trigger_[0] = norm_axis(libevdev_get_abs_info(pad_, ABS_Z), value);
            trigger_edge("LT", 0);
            break;
        case ABS_RZ:
            trigger_[1] = norm_axis(libevdev_get_abs_info(pad_, ABS_RZ), value);
            trigger_edge("RT", 1);
            break;
        case ABS_HAT0X:
            dpad_axis("HAT0X", value);
            break;
        case ABS_HAT0Y:
            dpad_axis("HAT0Y", value);
            break;
        default:
            break;
    }
}

void GamepadMouse::trigger_edge(const std::string& name, int idx) {
    const double val = std::max(trigger_[idx], trigger_btn_[idx] ? 1.0 : 0.0);
    if (held_.count(name)) {
        if (val < cfg_.trigger_threshold * 0.6) set_button(name, false);
    } else if (val > cfg_.trigger_threshold) {
        set_button(name, true);
    }
}

void GamepadMouse::dpad_axis(const std::string& axis, int value) {
    struct Dir {
        const char* axis;
        int sign;
        const char* name;
    };
    static const Dir dirs[] = {
        {"HAT0X", -1, "DPAD_LEFT"}, {"HAT0X", 1, "DPAD_RIGHT"},
        {"HAT0Y", -1, "DPAD_UP"},   {"HAT0Y", 1, "DPAD_DOWN"},
    };
    for (const auto& d : dirs) {
        if (axis != d.axis) continue;
        set_button(d.name, value == d.sign);
    }
}

// ---- интеграция ----
void GamepadMouse::tick(double dt) {
    wrote_ = false;
    if (touchpad_mode() && !scroll_moving_) tp_release_step();
    combo_tick(dt);

    if (paused_) {
        active_ = false;
        scroll_moving_ = false;
        if (touchpad_mode()) tp_end();
        return;
    }

    // курсор
    Stick s = stick_vector(right_[0], right_[1], cfg_.pointer.deadzone, cfg_.pointer.curve);
    active_ = s.strength > 0.0;
    if (s.strength > 0.0) {
        double speed = cfg_.pointer.max_speed * s.strength;
        double vx = s.dx * speed * (cfg_.pointer.invert_x ? -1.0 : 1.0);
        double vy = s.dy * speed * (cfg_.pointer.invert_y ? -1.0 : 1.0);
        acc_x_ += vx * dt;
        acc_y_ += vy * dt;
        int mx = static_cast<int>(acc_x_);
        int my = static_cast<int>(acc_y_);
        if (mx || my) {
            acc_x_ -= mx;
            acc_y_ -= my;
            if (mx) rel(REL_X, mx);
            if (my) rel(REL_Y, my);
        }
    } else {
        acc_x_ = acc_y_ = 0.0;
    }

    // прокрутка
    s = stick_vector(left_[0], left_[1], cfg_.scroll.deadzone, cfg_.scroll.curve);
    scroll_moving_ = s.strength > 0.0;
    if (s.strength > 0.0) {
        active_ = true;
        double speed = cfg_.scroll.max_speed * s.strength;
        double rate_v = cfg_.scroll.invert_y ? -s.dy * speed : s.dy * speed;
        double rate_h = s.dx * speed;
        if (cfg_.scroll.invert_x) rate_h = -rate_h;

        if (touchpad_mode()) {
            tp_drive(rate_v, rate_h, dt);
        } else {
            if (cfg_.scroll.hi_res) {
                acc_hi_v_ += rate_v * 120.0 * dt;
                acc_hi_h_ += rate_h * 120.0 * dt;
                int hv = static_cast<int>(acc_hi_v_);
                int hh = static_cast<int>(acc_hi_h_);
                if (hv) {
                    acc_hi_v_ -= hv;
                    rel(REL_WHEEL_HI_RES, hv);
                }
                if (hh) {
                    acc_hi_h_ -= hh;
                    rel(REL_HWHEEL_HI_RES, hh);
                }
            }

            acc_v_ += rate_v * dt;
            acc_h_ += rate_h * dt;
            int nv = static_cast<int>(acc_v_);
            int nh = static_cast<int>(acc_h_);
            if (nv) {
                acc_v_ -= nv;
                rel(REL_WHEEL, nv);
            }
            if (nh) {
                acc_h_ -= nh;
                rel(REL_HWHEEL, nh);
            }
        }
    } else if (touchpad_mode()) {
        tp_stop();
        acc_hi_v_ = acc_hi_h_ = 0.0;
        acc_v_ = acc_h_ = 0.0;
    } else {
        acc_hi_v_ = acc_hi_h_ = 0.0;
        acc_v_ = acc_h_ = 0.0;
    }

    if (wrote_) libevdev_uinput_write_event(ui_, EV_SYN, SYN_REPORT, 0);
}
