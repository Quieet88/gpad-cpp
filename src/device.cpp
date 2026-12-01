#include "device.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <libevdev/libevdev.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>

#include "common.hpp"
#include "constants.hpp"

std::vector<std::string> list_event_devices() {
    std::vector<std::string> out;
    DIR* d = ::opendir("/dev/input");
    if (!d) return out;
    while (dirent* e = ::readdir(d)) {
        std::string n = e->d_name;
        if (n.rfind("event", 0) == 0 && n.size() > 5) out.push_back("/dev/input/" + n);
    }
    ::closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

std::string find_pad(const std::string& hint, bool verbose) {
    std::string best;
    int best_score = 999;
    std::string hint_lc = lower(hint);

    for (const auto& path : list_event_devices()) {
        int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        libevdev* dev = nullptr;
        if (libevdev_new_from_fd(fd, &dev) < 0) {
            ::close(fd);
            continue;
        }
        std::string name = libevdev_get_name(dev);
        bool ok = name != VIRTUAL_NAME && libevdev_has_event_type(dev, EV_ABS) &&
                  libevdev_has_event_code(dev, EV_ABS, ABS_RX) &&
                  libevdev_has_event_code(dev, EV_ABS, ABS_RY) &&
                  libevdev_has_event_code(dev, EV_KEY, BTN_TR);
        if (ok && !hint_lc.empty() && lower(name).find(hint_lc) == std::string::npos) ok = false;

        if (ok) {
            int score = lower(name).find("controller") != std::string::npos ? 0 : 1;
            if (score < best_score) {
                best_score = score;
                best = path;
                if (verbose) std::printf("геймпад: %s (%s)\n", name.c_str(), path.c_str());
            }
        }
        libevdev_free(dev);
        ::close(fd);
    }
    return best;
}
