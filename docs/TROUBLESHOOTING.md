# Troubleshooting

## Linux, Steam Deck, Proton

- **The screen goes black when the menu or a notice shows.** Set `PROTON_ENABLE_WAYLAND=1` (Wayland desktops). If it
  still happens, turn on Settings > Overlay Fix, or set `overlay_fix=1` in `mods\Kerosene\settings.ini`.
- **The menu is invisible on GNOME / Wayland.** Run the game in a window or borderless instead of full screen.
- **Gamescope: the pad stops working after the menu opens.** In the Proton prefix, set
  `HKCU\Software\Wine\X11 Driver` > `UseTakeFocus` to `N` (found by To0wnn).

## Controllers

- **DualSense adaptive triggers stopped working.** Delete `SDL3.dll` from larp's `bin` folder if Kerosene's installer
  added it, then put an empty file named `no-sdl3.txt` there so updates don't add it again.

## Display

- **Lossless Scaling shows the menu twice.** In Lossless Scaling, set Capture API to WGC (found by SgtBlade).

## Framerate

- **The framerate drops while the menu is open:** turn Snow off in Settings. The menu then only redraws when you move
  through it.
- **Big drops with the speedometer on:** turn it off in Vehicle Options > Speedometer.

## Loading

- **darner 2026.12.08.01 and newer:** `darner-settings.txt` needs `DARNER_MODS=1`.
- **The framerate stutters after Wear Their Look:** delete `mods\Kerosene\wear_look.ini`.
