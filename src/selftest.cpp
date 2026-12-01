#include "selftest.hpp"

#include <fcntl.h>
#include <libevdev/libevdev.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>

#include "common.hpp"
#include "constants.hpp"
#include "gamepad.hpp"

int selftest(const Config& cfg) {
    GamepadMouse gm(cfg, false);
    const bool tpad = gm.uses_touchpad();

    auto open_dev = [](const std::string& node, libevdev** out) -> int {
        int fd = -1;
        int err = 0;
        for (int i = 0; i < 50; ++i) {  // udev может выставлять права с задержкой
            fd = ::open(node.c_str(), O_RDONLY | O_NONBLOCK);
            if (fd >= 0) break;
            err = errno;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        if (fd < 0 || libevdev_new_from_fd(fd, out) < 0) {
            std::fprintf(stderr, "не смог открыть %s: %s\n", node.c_str(),
                         std::strerror(err ? err : errno));
            if (fd >= 0) ::close(fd);
            return -1;
        }
        return fd;
    };

    std::string mouse_node = gm.uinput_devnode();
    std::printf("виртуальная мышь: %s (%s)\n", mouse_node.c_str(), VIRTUAL_NAME);
    libevdev* mouse = nullptr;
    int mouse_fd = open_dev(mouse_node, &mouse);
    if (mouse_fd < 0) return 1;
    if (libevdev_grab(mouse, LIBEVDEV_GRAB) < 0)
        std::fprintf(stderr, "предупреждение: не удалось захватить виртуальную мышь\n");

    libevdev* touch = nullptr;
    int touch_fd = -1;
    if (tpad) {
        std::string touch_node = gm.touchpad_devnode();
        std::printf("виртуальный тачпад: %s (%s)\n", touch_node.c_str(), TOUCHPAD_NAME);
        touch_fd = open_dev(touch_node, &touch);
        if (touch_fd < 0) {
            libevdev_grab(mouse, LIBEVDEV_UNGRAB);
            libevdev_free(mouse);
            ::close(mouse_fd);
            return 1;
        }
        if (libevdev_grab(touch, LIBEVDEV_GRAB) < 0)
            std::fprintf(stderr, "предупреждение: не удалось захватить виртуальный тачпад\n");
    }

    std::printf("%s\n", tpad ? "двигаю курсор и прокручиваю тачпадом..."
                             : "двигаю курсор вправо 0.3 с и прокручиваю вверх на 3 щелчка...");
    gm.selftest_sticks(0.8, 0.0, 0.0, -1.0);

    // Direction must stay unit-length for square-gate sticks (|x,y| > 1);
    // otherwise diagonal motion exceeds max_speed by up to sqrt(2).
    bool math_ok = true;
    for (double x : {-1.0, -0.5, 0.0, 0.5, 1.0}) {
        for (double y : {-1.0, -0.5, 0.0, 0.5, 1.0}) {
            if (std::hypot(x, y) <= 0.06) continue;
            const Stick s = stick_vector(x, y, 0.06, 2.2);
            if (!std::isfinite(s.strength) ||
                std::abs(std::hypot(s.dx, s.dy) - 1.0) > 1e-9 ||
                s.strength < 0.0 || s.strength > 1.0 + 1e-9)
                math_ok = false;
        }
    }

    std::map<int, int> seen;
    bool mt_moved = false;
    int last_mt_y = -1;
    auto start = GamepadMouse::clock::now();
    auto last = start;
    while (std::chrono::duration<double>(GamepadMouse::clock::now() - start).count() < 0.55) {
        auto now = GamepadMouse::clock::now();
        gm.tick_for_selftest(std::chrono::duration<double>(now - last).count());
        last = now;

        input_event ev{};
        while (libevdev_next_event(mouse, LIBEVDEV_READ_FLAG_NORMAL, &ev) ==
               LIBEVDEV_READ_STATUS_SUCCESS)
            seen[ev.code] += ev.value;

        if (touch) {
            while (libevdev_next_event(touch, LIBEVDEV_READ_FLAG_NORMAL, &ev) ==
                   LIBEVDEV_READ_STATUS_SUCCESS) {
                if (ev.type == EV_ABS && ev.code == ABS_MT_POSITION_Y) {
                    if (last_mt_y >= 0 && ev.value != last_mt_y) mt_moved = true;
                    last_mt_y = ev.value;
                }
            }
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }

    // A reconnect must not continue with stale sticks: after reset a tick has
    // to stay silent even though the sticks were deflected just before.
    gm.reset_input_state_public();
    const int rel_x_before = seen[REL_X];
    const int rel_y_before = seen[REL_Y];
    for (int i = 0; i < 25; ++i) {
        gm.tick_for_selftest(0.004);
        input_event ev{};
        while (libevdev_next_event(mouse, LIBEVDEV_READ_FLAG_NORMAL, &ev) ==
               LIBEVDEV_READ_STATUS_SUCCESS)
            seen[ev.code] += ev.value;
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
    const bool reset_ok = seen[REL_X] == rel_x_before && seen[REL_Y] == rel_y_before;

    if (touch) {
        libevdev_grab(touch, LIBEVDEV_UNGRAB);
        libevdev_free(touch);
        ::close(touch_fd);
    }
    libevdev_grab(mouse, LIBEVDEV_UNGRAB);
    libevdev_free(mouse);
    ::close(mouse_fd);

    auto name_of = [](int code) -> std::string {
        switch (code) {
            case REL_X: return "REL_X";
            case REL_Y: return "REL_Y";
            case REL_WHEEL: return "REL_WHEEL";
            case REL_HWHEEL: return "REL_HWHEEL";
            case REL_WHEEL_HI_RES: return "REL_WHEEL_HI_RES";
            case REL_HWHEEL_HI_RES: return "REL_HWHEEL_HI_RES";
            default: return std::to_string(code);
        }
    };

    std::printf("получено от виртуальной мыши:\n");
    for (const auto& [code, total] : seen)
        std::printf("  %s: %d\n", name_of(code).c_str(), total);
    if (tpad) std::printf("движение пальцев: %s\n", mt_moved ? "есть" : "нет");
    std::printf("математика стика: %s\n", math_ok ? "OK" : "ПРОБЛЕМА");
    std::printf("сброс состояния: %s\n", reset_ok ? "OK" : "ПРОБЛЕМА");

    bool ok = math_ok && reset_ok && std::abs(seen[REL_X]) > 0 &&
              (tpad ? mt_moved : std::abs(seen[REL_WHEEL]) > 0);
    std::printf("ИТОГ: %s\n", ok ? "OK" : "ПРОБЛЕМА");
    return ok ? 0 : 1;
}
