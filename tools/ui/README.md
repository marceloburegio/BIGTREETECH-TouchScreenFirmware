# UI tools

Tools used to design the new screens of this fork and to generate the fonts and icons of those screens
(`ui_assets.bin`, copied by the TFT to its SPI flash) and the C headers the firmware compiles.
They run on a PC (Python 3 with [Pillow](https://pypi.org/project/pillow/); `make_font.py` also needs
[matplotlib](https://pypi.org/project/matplotlib/) for the DejaVu fonts).

```sh
pip install pillow matplotlib
```

| File | What it does |
|---|---|
| `engine.py` | Layout engine: renders a screen described in JSON (`screens/`) as a pixel accurate preview and writes a C header with its positions and colors |
| `gen_ui_assets.py` | Writes `Copy to SD Card root directory to update/ui_assets.bin` (fonts and icons) and the files the firmware compiles: `TFT/src/User/API/UI/ui_assets.c/.h` (signature, size and offsets of `ui_assets.bin`) and `layout_<screen>.h` |
| `icons.py` | Original vector icons (100x100 grid), rendered with anti-aliasing over a given background |
| `make_font.py` | Builds the 8x16 sans serif bitmap fonts of `fonts/` from DejaVu Sans Mono |
| `screens/_theme.json` | Color palettes (`mint`, `amber`, `blue`, `light`) and the extra fonts |
| `screens/heating.json` | The heating window (`Menu/HeatWaitMenu.c`) |
| `fonts/` | `sans_8x16.fon`, `sans_8x16_bold.fon` and the DejaVu fonts license |

## Workflow

1. Edit or create `screens/<screen>.json`.
2. Render it and look at the preview:

   ```sh
   cd tools/ui
   python engine.py heating            # or: python engine.py --watch
   ```

   Open `preview/index.html`: each screen is shown at 3x, plus a debug view with the touch areas (pink) and the
   element boxes (blue) with their ids and coordinates.
3. When the layout is approved, generate the firmware files and build the firmware:

   ```sh
   python gen_ui_assets.py             # --check only reports whether the files are up to date
   ```

   Copy the new `ui_assets.bin` to the root of the SD card together with the new firmware binary: the firmware only
   accepts the `ui_assets.bin` generated with it (`UI_ASSETS_SIGN`, the CRC-32 of its data).

`preview/` and `generated/` are not versioned.

## What the preview reproduces

- **Text** uses the real TFT fonts: the 12x24 and 18x32 fonts of the theme (`Copy to SD Card root directory to
  update/THEME_Unified Menu Material theme/TFT35/font`, with accents and symbols from `word_unicode.fon`, as in the
  firmware) and the 8x16 sans serif fonts of `fonts/`.
- **Shapes** (rounded rectangles, bars, rings) are drawn without anti-aliasing with the same algorithms as the
  firmware (`API/UI/ui_widgets.c`), so the screen on the TFT matches the preview pixel by pixel.
- **Colors** are reduced to RGB565, as on the LCD.
- **Icons** are drawn with anti-aliasing over their background color. In the firmware they are stored with 2-bit
  alpha (4 levels) and blended at run time, so they are very close to the preview but not identical.

## Screen format

Each element has a `type`, a position (`x`, `y`) and, depending on the type, a size (`w`, `h`). Elements with an `id`
are written to `generated/layout_<screen>.h` as `#define LY_<SCREEN>_<ID>_RECT {x0, y0, x1, y1}` (exclusive `x1`/`y1`,
as `GUI_RECT`); `"touch": true` marks a touch area. Colors are `#RRGGBB` or `@name` (a palette key). Texts accept
`{field}` placeholders, filled from `sample`.

| `type` | Fields |
|---|---|
| `rect` | `fill`, `radius`, `border`, `border_width` |
| `text` | `text`, `font` (`normal` 12x24, `large` 18x32, `small` 8x16 sans, `small_bold` 8x16 sans bold), `color`, `align` (`left`/`center`/`right`); with `w` a long text ends with "..." |
| `icon` | `name` (see `icons.py`), `size`, `color`, `bg` (the color behind the icon) |
| `bar` | `value` (0..100), `fill`, `track`, `radius` (default: half the height) |
| `ring` | `r`, `thickness`, `value`, `fill`, `track`, `label` (a centered `text`) |
| `button` | `label`, `font`, `icon`, `icon_size`, `icon_color`, `fill`, `radius`, `pressed` |
| `thumb` | `source` (sample field with a PNG path), `radius`, `padding`, `bg` (preview only: the TFT does not scale) |
| `line` | `x2`, `y2`, `color`, `width` |
| `group` | `children` (positions relative to the group) |

Icons available: `nozzle bed fan speed flow z clock hourglass layers pause play stop tune babystep back home menu
alert thermo filament check sd`.

## Fonts

The 8x16 fonts are bitmaps derived from DejaVu Sans Mono and DejaVu Sans Mono Bold (see `fonts/LICENSE_DEJAVU`), in
the format read by the firmware: column major, 2 bytes per column, high bit = top pixel, characters 0x20..0xFF
(16 bytes each). Glyphs that are unreadable at this size are drawn by hand in `make_font.py` (`OVERRIDES`, today only
`%`). To rebuild them:

```sh
python make_font.py 8 16 13
python make_font.py 8 16 13 fonts/sans_8x16_bold.fon bold
```

`ui_assets.bin` only carries the characters the firmware needs (`EXTRA` in `gen_ui_assets.py`: ASCII, the Portuguese
accented letters and the degree sign for the normal font; ASCII for the bold one). `EXTRA_BASE` is the letter used
for each of them, without the accent, when `ui_assets.bin` is missing and the TFT falls back to its plain ASCII
8x16 font.
