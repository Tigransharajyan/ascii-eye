# ascii-eye

A living ASCII eye wallpaper for Hyprland. It follows the cursor smoothly, blinks,
glances around when the cursor stays still, and dozes off after a while. Moving the
cursor wakes it. Switch the monitor off or unplug it, and the eye comes back with it.

![preview](preview.png)

## Why it is light

- Native C: wayland-client, FreeType and fontconfig. No browser, no GPU context.
- Frames are drawn only while something moves, and only once the picture has moved by
  half a pixel or more: the slow tail of a motion costs a few frames, not dozens.
- Each frame repaints and sends to the compositor only the character cells that changed.
- While a window is fullscreen on the active workspace, the wallpaper pauses completely.
  Hyprland's event socket tells it when to resume, so there is no polling.
- With the cursor still (blinks, glances) it uses about 2–4 % of one core; asleep or
  behind a fullscreen window, 0 %. Memory is ~2 MB of its own, plus the 8 MB screen
  buffer that any wl_shm wallpaper needs.

## Build and install

```sh
make
make install            # into ~/.local/bin
```

Needs `wayland-client`, `freetype2`, `fontconfig`, `wayland-scanner` and
`wayland-protocols`.

## Autostart

In `~/.config/hypr/hyprland.conf` (remove other wallpaper tools such as swaybg):

```
exec-once = ~/.local/bin/ascii-eye
```

## Options

```
--theme NAME        amber (default), matrix, ice, crimson
--font FAMILY       monospace font (default "JetBrains Mono")
--font-size PX      glyph size in pixels (default 14)
--sleep SECONDS     doze off after this much cursor stillness, 0 = never (default 90)
--dump FILE.ppm     render one frame without Wayland (see --help)
```

Bad values (`--font-size abc`, `--theme pink`, `--sleep nan`) are refused with a message
naming the option. A font that is not monospaced is replaced by the system's monospace font.
