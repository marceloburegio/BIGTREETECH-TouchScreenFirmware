"""Builds a monospaced sans serif bitmap font for the TFT from a free TTF font.

Output in the format read by the firmware: column major, ceil(h/8) bytes per column, high bit = top pixel.
Covers 0x20..0xFF (ASCII + Latin-1: accents, degree sign, etc.), 16 bytes per glyph for 8x16.

Usage: python make_font.py [width] [height] [size_pt] [output.fon] [bold]
Default: 8x16 from DejaVu Sans Mono (DejaVu fonts license, see fonts/LICENSE_DEJAVU), taken from matplotlib
(pip install matplotlib) or from the path in the DEJAVU_TTF_DIR environment variable.
The fonts in fonts/ were built with:
  python make_font.py 8 16 13
  python make_font.py 8 16 13 fonts/sans_8x16_bold.fon bold
A preview sheet (<output>_sheet.png) is written next to the font.
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))


def _ttf_dir():
    if os.environ.get('DEJAVU_TTF_DIR'):
        return os.environ['DEJAVU_TTF_DIR']
    import matplotlib
    return os.path.join(os.path.dirname(matplotlib.__file__), 'mpl-data', 'fonts', 'ttf')


TTF_DIR = _ttf_dir()
TTF = os.path.join(TTF_DIR, 'DejaVuSansMono.ttf')
TTF_BOLD = os.path.join(TTF_DIR, 'DejaVuSansMono-Bold.ttf')
FIRST, LAST = 0x20, 0xFF

# Glyphs drawn by hand where the TTF is unreadable at a small size. (width, height) -> {char: (first_row, rows)}
OVERRIDES = {
    (8, 16): {
        '%': (3, [".##...#.",
                  "#..#..#.",
                  ".##..#..",
                  ".....#..",
                  "....#...",
                  "...#....",
                  "..#..##.",
                  ".#..#..#",
                  ".#...##."]),
    },
}

OVERRIDES_BOLD = {
    (8, 16): {
        '%': (3, ["##....##",
                  "##...##.",
                  ".....##.",
                  "....##..",
                  "...##...",
                  "..##....",
                  ".##.....",
                  ".##...##",
                  "##....##"]),
    },
}


def build(w, h, pt, ttf=TTF, overrides=None):
    overrides = OVERRIDES.get((w, h), {}) if overrides is None else overrides
    font = ImageFont.truetype(ttf, pt)
    ascent, descent = font.getmetrics()
    # baseline: center the ascent+descent block in the cell
    top = (h - (ascent + descent)) // 2
    glyphs = {}
    for cp in range(FIRST, LAST + 1):
        img = Image.new('1', (w, h), 0)
        d = ImageDraw.Draw(img)
        d.fontmode = '1'  # no anti-aliasing: the LCD draws 1 bit per text pixel
        ch = chr(cp)
        if 0x7F <= cp < 0xA0:  # control characters: blank
            glyphs[cp] = img
            continue
        if ch in overrides:
            y0, rows = overrides[ch]
            for dy, row in enumerate(rows):
                for x, c in enumerate(row):
                    if c == '#':
                        img.putpixel((x, y0 + dy), 1)
            glyphs[cp] = img
            continue
        adv = font.getlength(ch)
        d.text(((w - adv) / 2.0, top), ch, font=font, fill=1)
        glyphs[cp] = img
    return glyphs


def pack(glyphs, w, h):
    nb = (h + 7) // 8
    out = bytearray()
    for cp in range(FIRST, LAST + 1):
        px = glyphs[cp].load()
        for x in range(w):
            v = 0
            for y in range(nb * 8):
                v = (v << 1) | (1 if y < h and px[x, y] else 0)
            out += v.to_bytes(nb, 'big')
    return bytes(out)


def sheet(glyphs, w, h, path, scale=4):
    cols = 32
    rows = (LAST - FIRST + 1 + cols - 1) // cols
    img = Image.new('RGB', (cols * (w + 2) * scale, rows * (h + 2) * scale), (20, 22, 27))
    for i, cp in enumerate(range(FIRST, LAST + 1)):
        g = glyphs[cp].convert('RGB').resize((w * scale, h * scale), Image.NEAREST)
        g = Image.eval(g, lambda v: 232 if v else 36)
        img.paste(g, ((i % cols) * (w + 2) * scale, (i // cols) * (h + 2) * scale))
    img.save(path)


def main(argv):
    w = int(argv[0]) if len(argv) > 0 else 8
    h = int(argv[1]) if len(argv) > 1 else 16
    pt = int(argv[2]) if len(argv) > 2 else 13
    out = argv[3] if len(argv) > 3 else os.path.join(HERE, 'fonts', 'sans_%dx%d.fon' % (w, h))
    os.makedirs(os.path.dirname(out), exist_ok=True)
    bold = len(argv) > 4 and argv[4] == 'bold'
    glyphs = build(w, h, pt, TTF_BOLD if bold else TTF, OVERRIDES_BOLD.get((w, h), {}) if bold else None)
    data = pack(glyphs, w, h)
    with open(out, 'wb') as f:
        f.write(data)
    sheet(glyphs, w, h, out[:-4] + '_sheet.png')
    print('%s: %d bytes (%d glyphs %dx%d), preview in %s' % (out, len(data), LAST - FIRST + 1, w, h,
                                                              out[:-4] + '_sheet.png'))


if __name__ == '__main__':
    main(sys.argv[1:])
