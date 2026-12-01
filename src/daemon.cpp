#include "daemon.hpp"

#include <chrono>
#include <cstdio>
#include <thread>
#include <utility>

#include "constants.hpp"
#include "device.hpp"
#include "gamepad.hpp"

static void wait_reconnect(ConfigWatcher& watcher, GamepadMouse& gm) {
    using clock = std::chrono::steady_clock;
    const auto deadline = clock::now() +
        std::chrono::duration_cast<clock::duration>(
            std::chrono::duration<double>(RECONNECT_DELAY));
    auto next_cfg = clock::now() + std::chrono::milliseconds(500);

    while (!g_stop && clock::now() < deadline) {
        const auto now = clock::now();
        if (g_reload) {
            g_reload = 0;
            gm.poll_config(watcher, true);
            next_cfg = now + std::chrono::milliseconds(500);
        } else if (now >= next_cfg) {
            gm.poll_config(watcher, false);
            next_cfg = now + std::chrono::milliseconds(500);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

int run_daemon(Config cfg, bool verbose, const std::string& device_override,
               const std::string& cfg_path) {
    GamepadMouse gm(std::move(cfg), verbose);
    ConfigWatcher watcher(cfg_path);

    while (!g_stop) {
        std::string path = device_override;
        if (path.empty()) path = find_pad(gm.device_hint(), verbose);

        if (path.empty()) {
            if (verbose) std::printf("геймпад не найден, жду...\n");
            wait_reconnect(watcher, gm);
            continue;
        }

        if (!gm.open_pad(path)) {
            wait_reconnect(watcher, gm);
            continue;
        }

        if (verbose) std::printf("слушаю %s (%s)\n", gm.pad_name(), path.c_str());
        gm.grab();
        gm.loop(&watcher);
        gm.end_scroll_public();
        gm.release_all_public();
        gm.reset_input_state_public();
        gm.ungrab();
        gm.close_pad();

        wait_reconnect(watcher, gm);
    }
    return 0;
}
