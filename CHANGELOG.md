# Changelog

This fork is based on [BIGTREETECH TouchScreenFirmware](https://github.com/bigtreetech/BIGTREETECH-TouchScreenFirmware)
tag `Vx.x.28` (commit `3c46b69`). It was developed and tested on a **BTT TFT35 V3 (GD32F205)**
(`BIGTREE_GD_TFT35_V3_0`) connected to Marlin 2.1.3 on a BTT SKR v1.4 Turbo, printing from the TFT SD card and from
the onboard SD card. Also built, but not tested on hardware: `BIGTREE_TFT35_V3_0`, `BIGTREE_TFT43_V3_0`,
`BIGTREE_TFT70_V3_0`, `BIGTREE_GD_TFT70_V3_0`, `BIGTREE_TFT24_V1_1` and `MKS_TFT32_V1_4`.

## Unreleased (2026-12-01)

### Thumbnails

- **PNG thumbnails enabled by default** (`THUMBNAIL_PARSER 2` in `Configuration.h`): the thumbnails written by
  PrusaSlicer, OrcaSlicer and Cura are shown in the file list.
- **The Babystep button of the Printing menu keeps its icon.** Upstream replaced it with the model thumbnail when
  printing from the TFT media (the button still opened Babystep), which only showed up once the thumbnails were
  enabled. A dedicated thumbnail area in the Printing menu is planned.
- **QOI thumbnails** (`; thumbnail_QOI begin WxH LEN`, [QOI specification 1.0](https://qoiformat.org)): new decoder,
  tried before PNG. QOI decodes about 4x faster than PNG on the TFT35 V3. In PrusaSlicer:
  *Printer Settings > General > Firmware > G-code thumbnails* = `95x95/QOI`.
- **Faster file list**:
  - the search for a thumbnail stops at the first G-code line (it used to read up to 100 KB per file);
  - the page is drawn first (names and generic icons) and the thumbnails afterwards;
  - each thumbnail row is sent to the LCD in a single window while decoding (it used to set one LCD window per
    pixel, so the thumbnail was painted slowly); only one row is buffered, so the RAM still fits the TFTs with
    96 KB (e.g. the STM32 TFT35 V3) and the 160x140 thumbnails of the TFT70; opaque pixels skip alpha blending;
  - base64 is read in 512-byte blocks (one SD sector) with a bulk decoder (it used to call `f_read()` per byte);
  - the decoders (base64, inflate, PNG unfilter, QOI) are compiled with `-O2`; the rest stays `-Os`.

  Measured on a TFT35 V3, page of 5 files: ~610 ms with PNG before, ~186 ms with QOI after.
- **New `config.ini` key** `files_thumbnail` (0/1): disables the thumbnails in the file list. `PARA_SIGN` and `CONFIG_FLASH_SIGN` changed, so the settings are reset once: copy
  `config.ini` to the SD card together with the firmware.
- pngle: gamma correction compiled out (`PNGLE_NO_GAMMA_CORRECTION`). It never ran (nothing calls
  `pngle_set_display_gamma()`) but pulled `pow()`/`floor()` in double precision into the build: 5 KB less flash,
  same image.
- The G-code file is now closed after reading its thumbnail.
- `DEBUG_THUMB_TIMING` (build flag, off by default): toasts with the time spent per thumbnail.

### Settings backup

- **Backup** button in the Settings menu: writes every setting in use (internal flash plus the strings stored in
  SPI flash) to `config_backup.ini` on the TFT SD card (or USB drive), in `config.ini` format. Rename it to
  `config.ini` to import it back. Disabled while printing.

### Load/Unload menu getting stuck ("Busy processing, please wait...")

Two causes, both fixed:

- **Host prompt hidden by a reminder.** `M701` only returns `ok` after Marlin gets an answer to its
  "Purge more / Continue" host prompt. A TFT reminder could replace that prompt, so the answer was never sent.
  Host prompts with buttons are now tracked until answered (`M876`/`M108`) or closed by Marlin (`prompt_end`), and a
  touch in the Load/Unload menu shows the pending prompt again. As a last resort, after 90 s without `ok` the menu
  offers to send "Continue" (`M876 S1` + `M108`).
- **Lost `ok`.** A gcode whose `ok` was lost stayed pending forever: the ACK timeout only fired after 15 s without
  receiving anything, which never happens with temperature auto report. A pending gcode with no `ok` and no
  `busy:` for 30 s (`ACK_LOST_TIMEOUT`) is now released, silently: there is nothing for the user to do. The
  Monitoring menu shows the count ("Pending gcodes: N (lost M)"). The "ACK timed out" notification is kept, as
  upstream, for a printer that sends nothing for 15 s. To avoid losing gcodes on a noisy line, enable
  `command_checksum` in `config.ini`: Marlin then asks for a resend of a corrupted or missing line.
- The Load/Unload menu no longer blocks Back, heat, cooldown, nozzle selection or the temperature while an
  unrelated gcode is pending (e.g. right after a print). It still shows the reminder while its own load/unload is
  running or a Marlin prompt is pending.

### Command checksum: resend of the last gcodes

With `command_checksum:1` every gcode goes with a line number and a checksum, and Marlin asks to resend a corrupted or
missing line (`Error:checksum mismatch, Last Line: L` + `Resend: L+1`).

- **Upstream kept only the last gcode sent.** With `advanced_ok` the TFT sends up to `tx_slots` gcodes ahead, so the
  requested line was often not the last one: the TFT notified "Cmd not found", resynchronized with `M110` and the
  gcodes on the way were lost (Marlin drops everything after a bad line). Now the last `MAX_TX_SLOTS` gcodes sent are
  kept and, on `Resend: N`, the gcodes from N up to the last one sent are sent again, in order, before any new gcode.
  The repeated `Resend: N` caused by the gcodes that were already on the way are ignored.
- **No popup for a recovered line.** Marlin's `Error:...Last Line:` message is no longer shown (it beeped and opened a
  popup in the middle of a print): the Monitoring menu counts the resends ("Pending gcodes: N lost:M resent:R"). A
  popup ("Transmission error", with the line number) is shown only when a line cannot be resent and a gcode is lost.
- `NO_LINE_NUMBER` lost its trailing `;` (it could not be used in an expression).

### Heating window

A full screen window opens over the Printing menu while Marlin waits for the heaters, printing from the TFT media or
from the onboard media:

- nozzle and bed: current/target temperature, progress bar, estimated time left (from the heating rate of the last
  30 s, smoothed) and a check mark when the target is reached;
- countdown row for the **G29 heat soak** of Marlin 2.1.3 (`PREHEAT_BEFORE_LEVELING` + `LEVELING_HEAT_SOAK_TIME`) and
  for long `G4` dwells (30 s or more, with the text of the last `M117`);
- **Hide** closes it until the next print. The window only observes: it never sends a gcode.

How the wait is detected:

- Marlin ends the temperature line with ` W:<seconds>` (or ` W:?`) during any heating wait, and sends
  `Heat soak for <N>s` when the soak starts. The countdown follows ` W:` even when it grows past `<N>`: ` W:` is the
  longest time left among the heaters (nozzle and bed), and the timer of a heater restarts when it leaves its range
  (`TEMP_HYSTERESIS`) and comes back. Clamping to `<N>` froze the countdown for minutes;
- printing from the TFT media, a queue with one entry per gcode sent and still without `ok` tells which gcode Marlin
  is executing (`M190`, `M109` or `G4`);
- the `//action:notification Heat Soak <N>s` that Marlin sends every second during the soak is filtered (otherwise
  it would create hundreds of toasts and fill the notification list).

Recommended Marlin options: `HOST_KEEPALIVE_FEATURE` (2 s), `BUSY_WHILE_HEATING`, `AUTO_REPORT_TEMPERATURES`,
`HOST_ACTION_COMMANDS` with `HOST_PROMPT_SUPPORT` and `HOST_STATUS_NOTIFICATIONS`. The heat soak filter expects
`LCD_LANGUAGE en`.

The window uses new drawing primitives (`API/UI/ui_widgets.c`: rounded rectangle, progress bar, icons with 2-bit
alpha, 8x16 sans serif text), two 8x16 sans serif fonts and five icons, read from `ui_assets.bin` in the SPI flash
(see [Fonts and icons of the new UI](#fonts-and-icons-of-the-new-ui)). Positions and colors come from
`API/UI/layout_heating.h`.

Texts go through the language system. New labels: `HEAT_WAIT_TITLE`, `HEAT_WAIT_HIDE`, `HEAT_WAIT_LEFT`
(`"%s left"`), `HEAT_WAIT_DWELL` and `HEAT_WAIT_SOAK` (`"Settling the bed (%d min)"`). They are in English in every
language except Portuguese (`pt`) and Brazilian Portuguese (`br`). `LANGUAGE_FLASH_SIGN` and the version of all
language packs changed: load a language pack again after updating. A label with an unexpected format falls back to
the built-in English text.

Known limitation: the 8x16 sans serif font covers ASCII, the Portuguese accented letters and the degree sign. Other
characters of a translated label are drawn as `?` (the title uses the regular font and is not limited).

### Fonts and icons of the new UI

- The 8x16 sans serif fonts and the icons of the new UI moved from the firmware binary to the SPI flash: they are
  now in **`ui_assets.bin`** (`Copy to SD Card root directory to update/ui_assets.bin`, 4,260 bytes), which goes to
  the **root of the SD card** (or USB drive) together with the firmware. 3.2 KB less flash (89.9% -> 88.6% on the
  TFT35 V3), and room for the new screens to come.
- At boot the TFT copies the file to the SPI flash only if it belongs to this firmware build and the SPI flash does
  not have it yet, so it can stay on the card. The file has a 16-byte header (magic `UIAS`, CRC-32 of the data,
  size, format version); the firmware knows the CRC-32 it expects (`UI_ASSETS_SIGN` in `ui_assets.h`) and checks
  the copy in the SPI flash at every boot. The header is written last, so an interrupted copy is never used.
- New SPI flash area `UI_ASSETS_ADDR` (64 KB) right after the infobox image; `FLASH_USED` and the (unused) small
  icon area moved after it. On the TFT35: `0x7BF000`-`0x7CF000` of 8 MB.
- Without a valid copy the TFT still works: a message at boot explains which file is missing (4 s, it does not
  stop the boot), texts use the plain ASCII 8x16 font of the SPI flash (accents dropped: "a" for "á") and the icons
  are left empty.

### Dark theme colors

- The values of the Status Screen icons (temperatures, fan, speed) use the color of their names
  (`LIVE_TEXT_COMMON_COLOR` enabled in `Configuration.h`): the hard coded black was meant for the light status icons
  of the official themes and disappeared on a dark icon. Comment it to use an official theme.
- The status message of the Status Screen (and the end of print message of the Printing menu) no longer uses a fixed
  white band with black text: the background follows `status_xyz_bg_color` (like the XYZ bar, painted with the background
  color: `GUI_FillPrect` used the title color) and the text follows
  `menu_font_color`. The info icon and the title stay white, over the infobox image.

### Languages

- Brazilian Portuguese (`br`) review: buttons in the infinitive, "Bico" instead of "Hotend", untranslated labels
  translated, a broken `\n` fixed. Icon labels kept within 10 characters (120 px with the 12 px font).

### UI tools

- New folder [`tools/ui`](tools/ui/README.md) with the PC tools used to design the new screens (Python 3 + Pillow):
  - `engine.py`: layout engine. Renders a screen described in JSON as a pixel accurate preview (TFT fonts, the same
    drawing algorithms as `API/UI/ui_widgets.c`, RGB565 colors) and writes `generated/layout_<screen>.h` with its
    positions and colors;
  - `gen_ui_assets.py`: writes `ui_assets.bin` (fonts and icons), `TFT/src/User/API/UI/ui_assets.c/.h` (its
    signature, size and offsets) and `layout_<screen>.h`; `--check` reports whether they are up to date;
  - `icons.py`: original vector icons; `make_font.py`: builds the 8x16 sans serif fonts from DejaVu Sans Mono;
  - `screens/heating.json`: the heating window; `fonts/`: the 8x16 fonts and the DejaVu fonts license.
- The tools reproduce the committed `ui_assets.bin`, `ui_assets.c/.h` and `layout_heating.h` byte by byte. The title of the heating
  window now has a fixed width in the layout, so `LY_HEATING_TITLE_RECT` no longer depends on the sample text
  (`x1` 346 -> 436; the firmware already clipped the title at that position).

### Upstream bug fixes

- **Icon update (`bmpDecode` in `API/boot.c`):** the BMP width and height were read with `sizeof(int)` (4 bytes)
  into `uint16_t` variables, writing 2 bytes past each one on the stack (undefined behavior). On the GD32 build it
  happened to work; with another compiler or a different stack layout it can corrupt the icons or hang the boot
  during "Updating Icons". They are now read into `int32_t` (the BMP field size) and a BMP with a width or height
  that is zero, negative (top-down BMP, not supported) or larger than the LCD is reported as "BMP file not valid".
- **Icon update:** before drawing the first icon, the area of the previous image (the full-screen logo) was cleared
  starting at the icon position, 68 rows past the bottom of the LCD. The cleared area is now clipped to the LCD.
- **Bands in the title bar after a toast:** when a toast notification went away, its area (most of the title bar
  height) was cleared with the menu background color and the title only repainted the height of its text, leaving
  bands of the menu color above and below the title. Not visible with the official themes (both colors are black).
  The area is now cleared with the title background color.
- **Busy indicator drawn past the right edge:** the dot (radius 3) was centered at `LCD_WIDTH - 3`, so its last
  column fell outside the LCD. It is now centered at `LCD_WIDTH - 4`, mirroring the notification dot on the left.
- **`Layer Left N` / `Data Left N` without the total** (M117 in the G-code and `//action:notification` from the
  printer): the missing value after `/` (`-0.5`, which became 0 in an `int32_t`) replaced the known total, so the
  layer count disappeared from the Printing menu and the progress jumped to 100%. The total is now updated only when
  it is given.

### Documentation

- README: new section [Differences from Upstream](README.md#differences-from-upstream), right after the table of
  contents, and a note at the top saying that this is a fork.

### Flash and RAM (BIGTREE_GD_TFT35_V3_0)

| | Flash | RAM |
|---|---|---|
| Vx.x.28 (default `Configuration.h`) | 197,108 B (78.9%) | 20,044 B (15.3%) |
| This fork | 221,712 B (88.7%) | 66,804 B (51.0%) |

Most of the extra RAM comes from enabling the PNG parser: the pngle decoder keeps a static 43.9 KB state with the
32 KB inflate dictionary.

## Credits

- Base firmware: BIGTREETECH TouchScreenFirmware contributors (GPL-3.0).
- The 8x16 sans serif fonts are bitmaps derived from **DejaVu Sans Mono** and **DejaVu Sans Mono Bold**
  ([DejaVu fonts license](https://dejavu-fonts.github.io/License.html), based on the Bitstream Vera license).
- QOI format: Dominic Szablewski, [qoiformat.org](https://qoiformat.org) (the decoder in `ui_draw.c` is a new
  implementation of the specification).
