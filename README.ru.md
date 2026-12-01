# gpad-cpp

Небольшой демон на C++20: превращает геймпад в мышь и клавиатуру в Linux.
Правый стик — курсор, левый — прокрутка во все стороны, кнопки — на кнопки
мыши, клавиши или сочетания. Работает с любым evdev-геймпадом, включая
Xbox-пады и DualShock 3/4/DualSense.

[English version](README.md)

## Возможности

- Правый стик — курсор, левый — плавная прокрутка.
- Режим тачпада на Wayland (без ступенек, ложного ПКМ и инерции в Chromium);
  обычное колесо на X11.
- Любая кнопка — кнопка мыши, клавиша или сочетание.
- Пауза: зажать оба клика стиков.
- Конфиг применяется на лету, без перезапуска.
- Один бинарник, ~4 МБ RSS, 0 % CPU в простое.

## Зависимости

- Linux с evdev и uinput.
- Заголовки `libevdev` (`libevdev-dev` в Debian/Ubuntu, `libevdev` в Arch).
- Компилятор C++20, `make`, `pkg-config`.
- Доступ к `/dev/input/event*` и `/dev/uinput` (обычно группа `input`).

```sh
sudo usermod -aG input "$USER"   # затем перелогиниться
```

## Установка

Одна команда (скачивает, собирает, ставит в `~/.local/bin`, запускает сервис):

```sh
curl -fsSL https://raw.githubusercontent.com/Quieet88/gpad-cpp/main/install.sh | sh
```

Из исходников:

```sh
make
make install
```

Первый запуск создаёт `~/.config/gpad-cpp/config.toml`:

```sh
gpad-cpp -v
```

systemd вручную:

```sh
mkdir -p ~/.config/systemd/user
cp systemd/gpad-cpp.service ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user enable --now gpad-cpp
```

## Привязки по умолчанию

| Вход              | Действие           |
| ----------------- | ------------------ |
| Правый стик       | Курсор             |
| Левый стик        | Прокрутка          |
| RT / RB           | ЛКМ / ПКМ          |
| LB / LT           | Shift / Ctrl       |
| MODE              | Super              |
| START / SELECT    | Tab / Пробел       |
| Крестовина        | Стрелки            |
| A / B             | Enter / Escape     |
| X                 | Alt+Tab            |
| Y                 | Средняя кнопка     |
| L3 / R3           | Минус / Плюс       |
| L3 + R3 (удержать)| Пауза / продолжить |

В паузе демон ничего не шлёт. При `grab = false` (по умолчанию) игры видят
геймпад.

## Конфиг

Правьте `~/.config/gpad-cpp/config.toml`; изменения применяются примерно за
0.5 с. Принудительно:

```sh
systemctl --user reload gpad-cpp   # или: kill -HUP $(pidof gpad-cpp)
```

Битый конфиг игнорируется, работает прежний. Пример —
[`config.example.toml`](config.example.toml).

Действия: `BTN_LEFT`, `BTN_RIGHT`, `BTN_MIDDLE`, `BTN_SIDE`, `BTN_EXTRA`, любые
`KEY_*`, сочетания вида `KEY_LEFTALT+KEY_TAB` или `none`. Имена кнопок:
`BTN_A/B/X/Y`, `LB/RB/LT/RT`, `SELECT/START/MODE`, `THUMBL/THUMBR`, `DPAD_*`.

PlayStation использует те же позиционные имена: `BTN_A` — Cross, `BTN_B` —
Circle, `BTN_X` — Square, `BTN_Y` — Triangle; `LB/RB` — L1/R1; `LT/RT` — L2/R2.
У DS4/DualSense триггеры аналоговые, у DS3 цифровые; работают оба.

Прокрутка:

```toml
[scroll]
mode = "touchpad"  # по умолчанию: плавный жест
# mode = "wheel"   # REL_WHEEL / REL_HWHEEL
```

`mode` можно менять на лету — виртуальные устройства пересоздаются автоматически.

## Тесты

```sh
make test
./gpad-cpp --selftest
```

Самопроверке не нужен физический геймпад. `tests/ps_mock.py` проверяет
PlayStation-раскладку на mock-устройстве.

## Лицензия

MIT
