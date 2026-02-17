# wayyounger

> This project is slop coded.

A minimal Wayland background that displays your age as a continuously
ticking decimal counter (e.g. `24.339992871`), centered on screen.

Runs as a layer-shell background surface on wlroots-based compositors
(Sway, etc).

![screenshot](screenshot.png)

Inspired by [age-timer](https://github.com/jacky-liang/age-timer),
which was adapted from the Chrome extension
[Motivation](https://chromewebstore.google.com/detail/motivation/ofdgfpchbidcgncgfpdlpclnpaemakoj).

## Requirements

### Building

- meson + ninja
- wayland-client
- wayland-protocols (for `wayland-scanner`)

### Runtime

- A wlroots-based Wayland compositor with layer-shell support

## Installation

```sh
meson setup build
ninja -C build
sudo ninja -C build install
```

## Usage

```
wayyounger [options] <birthdate>
```

### Arguments

- `<birthdate>` - ISO 8601 format: `YYYY-MM-DDTHH:MM:SS` or `YYYY-MM-DD`

### Options

- `-s <scale>` - font scale factor (default: 8, resulting in 64px glyphs)
- `-bg <hex>` - background color in hex (default: `ffffff`)
- `-fg <hex>` - text color in hex (default: `494949`)
- `-t` - transparent background (overlay mode)

### Examples

```sh
wayyounger "2000-06-15T12:00:00"
wayyounger -s 12 -bg 1a1a2e -fg e0e0e0 "1995-03-20"
```

### Use with a wallpaper

Use `-t` to make the background transparent and overlay the age counter
on top of a wallpaper program like [swaybg](https://github.com/swaywm/swaybg):

```sh
swaybg -i /path/to/wallpaper.jpg &
wayyounger -t -fg e0e0e0 "2000-06-15T12:00:00"
```

## License

MIT
