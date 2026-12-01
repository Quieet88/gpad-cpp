#pragma once

#include <csignal>

// ---------------------------------------------------------------- константы --

inline constexpr double TICK = 0.004;             // шаг интегрирования, 250 Гц
inline constexpr double IDLE_TICK = 0.05;         // стики в покое — 20 Гц
inline constexpr double CONFIG_POLL = 0.5;        // как часто проверять конфиг, с
inline constexpr double RECONNECT_DELAY = 1.5;    // пауза перед поиском геймпада
inline constexpr const char* VIRTUAL_NAME = "gpad-cpp";
inline constexpr const char* TOUCHPAD_NAME = "gpad-cpp-scroll";

// Виртуальный тачпад: скролл двумя «пальцами». libinput превращает движение
// пары контактов в непрерывный скролл, поэтому нет дискретных «щелчков» колеса.
inline constexpr int TP_MAX = 65535;              // логический диапазон осей
inline constexpr int TP_RES = 40;                 // единиц на мм
inline constexpr int TP_FINGER_GAP = 160;         // ~4 мм между контактами
inline constexpr int TP_MARGIN = 4000;            // отступ до края перед сбросом
inline constexpr double TP_UNITS_PER_NOTCH = 115.0; // единиц на «щелчок» (калибровка)
inline constexpr int TP_START = TP_MAX / 2;
inline constexpr double TP_FLING_GUARD = 0.30;    // пауза перед снятием второго пальца, с
inline constexpr double TP_TAP_GUARD = 0.25;      // пауза между подъёмом пальцев, с
inline constexpr double TP_SIGN_X = +1.0;         // направление движения пальцев
inline constexpr double TP_SIGN_Y = -1.0;

extern volatile sig_atomic_t g_stop;    // SIGINT/SIGTERM: выйти
extern volatile sig_atomic_t g_reload;  // SIGHUP: перечитать конфиг

void on_signal(int sig);
