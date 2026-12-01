# gpad-cpp

A small C++20 daemon that maps a Linux gamepad to pointer, scroll, and keyboard.
The right stick moves the cursor, the left stick scrolls in four directions, and
buttons map to mouse buttons, keys, or key combinations. Works with any evdev
gamepad, including Xbox-style pads and DualShock 3/4/DualSense.

[Русская версия](README.ru.md)

## Features

- Right stick -> pointer, left stick -> smooth four-way scroll.
- Touchpad scroll mode on Wayland (no stepped wheel, no phantom right click,
  no Chromium fling); classic wheel mode on X11.
- Any button -> mouse button / key / combo.
- Pause combo: hold both stick clicks.
- Live config reload; no service restart.
- One small binary, ~4 MB RSS, 0% CPU when idle.

## Requirements

- Linux with evdev and uinput.
- `libevdev` headers (`libevdev-dev` on Debian/Ubuntu, `libevdev` on Arch).
- C++20 compiler, `make`, `pkg-config`.
- Access to `/dev/input/event*` and `/dev/uinput` (usually the `input` group).

```sh
sudo usermod -aG input "$USER"   # log out and back in
```

## Install

One command (downloads, builds, installs to `~/.local/bin`, starts the systemd
user service):

```sh
curl -fsSL https://raw.githubusercontent.com/Quieet88/gpad-cpp/main/install.sh | sh
```

From source:

```sh
make
make install
```

First run creates `~/.config/gpad-cpp/config.toml`:

```sh
gpad-cpp -v
```

Manual systemd setup:

```sh
mkdir -p ~/.config/systemd/user
cp systemd/gpad-cpp.service ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user enable --now gpad-cpp
```

## Default mapping

| Input                  | Action              |
| ---------------------- | ------------------- |
| Right stick            | Pointer             |
| Left stick             | Scroll              |
| RT / RB                | Left / right click  |
| LB / LT                | Shift / Ctrl        |
| MODE                   | Super               |
| START / SELECT         | Tab / Space         |
| D-pad                  | Arrow keys          |
| A / B                  | Enter / Escape      |
| X                      | Alt+Tab             |
| Y                      | Middle click        |
| L3 / R3                | Minus / Plus        |
| L3 + R3 (hold)         | Pause / resume      |

While paused the daemon emits nothing. With `grab = false` (default) games still
see the gamepad.

## Configuration

Edit `~/.config/gpad-cpp/config.toml`; changes apply live within ~0.5 s. To force
a reload:

```sh
systemctl --user reload gpad-cpp   # or: kill -HUP $(pidof gpad-cpp)
```

A broken config is ignored and the running one stays active. See
[`config.example.toml`](config.example.toml).

Actions: `BTN_LEFT`, `BTN_RIGHT`, `BTN_MIDDLE`, `BTN_SIDE`, `BTN_EXTRA`, any
`KEY_*`, combinations like `KEY_LEFTALT+KEY_TAB`, or `none`. Pad names:
`BTN_A/B/X/Y`, `LB/RB/LT/RT`, `SELECT/START/MODE`, `THUMBL/THUMBR`, `DPAD_*`.

PlayStation uses the same positional names: `BTN_A` = Cross, `BTN_B` = Circle,
`BTN_X` = Square, `BTN_Y` = Triangle; `LB/RB` = L1/R1; `LT/RT` = L2/R2.
DS4/DualSense triggers are analog, DS3 triggers are digital; both work.

Scrolling:

```toml
[scroll]
mode = "touchpad"  # default: smooth gesture
# mode = "wheel"   # REL_WHEEL / REL_HWHEEL
```

Switch `mode` live; the virtual devices are recreated automatically.

## Testing

```sh
make test
./gpad-cpp --selftest
```

The selftest needs no physical gamepad. `tests/ps_mock.py` covers the
PlayStation paths with a mock device.

## License

MIT
