#include <csignal>
#include <cstdio>
#include <string>
#include <utility>

#include "config.hpp"
#include "constants.hpp"
#include "daemon.hpp"
#include "selftest.hpp"

static int usage(const char* argv0) {
    std::printf(
        "gpad-cpp — геймпад: курсор, прокрутка и клавиши\n\n"
        "  %s [-v] [--selftest] [--config PATH] [--device PATH]\n\n"
        "  -v, --verbose   печатать нажатия и найденное устройство\n"
        "  --selftest      проверить связку стики -> виртуальная мышь\n"
        "  --config PATH   другой файл конфига\n"
        "  --device PATH   конкретное устройство (/dev/input/eventN)\n\n"
        "Конфиг применяется на лету. SIGHUP перечитывает его принудительно:\n"
        "  kill -HUP $(pidof gpad-cpp)\n",
        argv0);
    return 0;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    std::signal(SIGHUP, on_signal);
    std::signal(SIGCHLD, SIG_IGN);

    bool verbose = false;
    bool do_selftest = false;
    std::string cfg_path = config_path();
    std::string device_override;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-v" || a == "--verbose") {
            verbose = true;
        } else if (a == "--selftest") {
            do_selftest = true;
        } else if (a == "--config" && i + 1 < argc) {
            cfg_path = argv[++i];
        } else if (a == "--device" && i + 1 < argc) {
            device_override = argv[++i];
        } else if (a == "-h" || a == "--help") {
            return usage(argv[0]);
        } else {
            std::fprintf(stderr, "неизвестный аргумент: %s\n", a.c_str());
            usage(argv[0]);
            return 1;
        }
    }

    Config cfg = load_config(cfg_path, verbose);
    if (do_selftest) return selftest(cfg);

    return run_daemon(std::move(cfg), verbose, device_override, cfg_path);
}
