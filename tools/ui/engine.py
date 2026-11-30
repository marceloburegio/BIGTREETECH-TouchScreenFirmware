"""Layout engine for the TFT35 (480x320): design and review a screen before touching the firmware.

Reads a screen described in JSON (screens/*.json + screens/_theme.json) and writes:
  preview/<screen>.png            real size, colors reduced to RGB565 (as on the LCD)
  preview/<screen>@3x.png         scaled 3x without smoothing, to check pixel by pixel
  preview/<screen>_debug@3x.png   same, with the touch areas and element ids drawn
  preview/index.html              gallery of all the screens
  generated/layout_<screen>.h     positions (#define GUI_RECT) and RGB565 colors for the firmware

Fidelity:
  - text uses the real TFT fonts (the .fon files of the theme): 12x24 normal, 18x32 large; plus the 8x16 sans serif
    fonts of fonts/ (see make_font.py). Accents and symbols of the normal/large fonts come from word_unicode.fon,
    as in the firmware;
  - rectangles, circles, rings and bars are drawn WITHOUT anti-aliasing (the LCD does not smooth either), with the
    same algorithms as the firmware (API/UI/ui_widgets.c);
  - icons are pre-rendered images, so their anti-aliasing is "baked" on the background color.

Usage:
  python engine.py                    render all the screens
  python engine.py heating            only one screen
  python engine.py --palette amber heating
  python engine.py --watch            render again when a JSON file or icons.py changes
"""
import json
import os
import re
import sys
import time

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import icons  # noqa: E402

LCD_W, LCD_H = 480, 320
FONT_DIR = os.path.join(HERE, '..', '..', 'Copy to SD Card root directory to update',
                        'THEME_Unified Menu Material theme', 'TFT35', 'font')
SCREENS = os.path.join(HERE, 'screens')
PREVIEW = os.path.join(HERE, 'preview')
GENERATED = os.path.join(HERE, 'generated')


# ---------------------------------------------------------------- colors

def parse_color(c, palette):
    """'#RRGGBB', '@name' (palette) or None."""
    if c is None or c == 'none':
        return None
    if isinstance(c, str) and c.startswith('@'):
        return parse_color(palette[c[1:]], palette)
    c = c.lstrip('#')
    return (int(c[0:2], 16), int(c[2:4], 16), int(c[4:6], 16))


def to565(rgb):
    r, g, b = rgb
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def from565(v):
    r, g, b = (v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def quantize565(img):
    """Reduces the image to the colors the LCD can show (16 bits)."""
    px = img.load()
    for y in range(img.height):
        for x in range(img.width):
            px[x, y] = from565(to565(px[x, y][:3]))
    return img


# ---------------------------------------------------------------- fonts

class Fonts:
    """TFT bitmap fonts. Format: column major, ceil(h/8) bytes per column, high bit = top pixel."""
    SIZES = {  # name: (file, width, height)
        'normal': ('byte_ascii.fon', 12, 24),
        'large': ('large_byte_ascii.fon', 18, 32),
        'small': ('8x16_byte_ascii.fon', 8, 16),
    }

    def __init__(self, font_dir, custom=None):
        # own fonts (make_font.py): name -> {"file", "w", "h"}; they cover 0x20..0xFF, column major
        self.custom = {}
        for name, spec in (custom or {}).items():
            if isinstance(spec, str):  # shorthand: "small": "file"
                spec = {'file': spec, 'w': 8, 'h': 16}
            with open(os.path.join(HERE, spec['file']), 'rb') as f:
                self.custom[name] = (f.read(), spec['w'], spec['h'])
        self.ascii = {}
        for name, (fn, w, h) in self.SIZES.items():
            with open(os.path.join(font_dir, fn), 'rb') as f:
                self.ascii[name] = f.read()
        self.unicode_path = os.path.join(font_dir, 'word_unicode.fon')
        self.unicode = open(self.unicode_path, 'rb')
        self.cache = {}

    def glyph(self, ch, size):
        """Returns (width, height, list of columns as integers, bits per column)."""
        key = (ch, size)
        if key in self.cache:
            return self.cache[key]
        cp = ord(ch)
        if size in self.custom and 0x20 <= cp <= 0xFF:
            buf, w, h = self.custom[size]
            nb = (h + 7) // 8
            data = buf[(cp - 0x20) * w * nb:(cp - 0x1F) * w * nb]
            cols = [int.from_bytes(data[x * nb:(x + 1) * nb], 'big') for x in range(w)]
            g = (w, h, cols, nb * 8)
            self.cache[key] = g
            return g
        if 0x20 <= cp <= 0x7E and size == 'small':
            # the original 8x16 font (12864 emulator, serif) is ROW major: 1 byte per row, high bit = left.
            rows = self.ascii['small'][(cp - 0x20) * 16:(cp - 0x1F) * 16]
            cols = [sum(((rows[y] >> (7 - x)) & 1) << (15 - y) for y in range(16)) for x in range(8)]
            g = (8, 16, cols, 16)
            self.cache[key] = g
            return g
        if 0x20 <= cp <= 0x7E:
            fn, w, h = self.SIZES[size]
            nb = (h + 7) // 8
            data = self.ascii[size][(cp - 0x20) * w * nb:(cp - 0x19) * w * nb]
        else:
            # as in the firmware: outside ASCII always 12x24, read from word_unicode.fon
            # (each glyph takes 24x24 = 72 bytes; only the first 12 columns are used)
            w, h, nb = 12, 24, 3
            self.unicode.seek(cp * 72)
            data = self.unicode.read(w * nb)
        cols = []
        for x in range(w):
            v = 0
            for j in range(nb):
                v = (v << 8) | data[x * nb + j]
            cols.append(v)
        g = (w, h, cols, nb * 8)
        self.cache[key] = g
        return g

    def text_width(self, text, size):
        return sum(self.glyph(c, size)[0] for c in text)

    def text_height(self, size):
        if size in self.custom:
            return self.custom[size][2]
        return self.SIZES[size][2]

    def draw(self, img, x, y, text, size, color):
        px = img.load()
        for ch in text:
            w, h, cols, bits = self.glyph(ch, size)
            top = 1 << (bits - 1)
            # 12x24 glyphs inside large text (32 px) are centered vertically
            yo = y + (self.text_height(size) - h) // 2 if h < self.text_height(size) else y
            for cx, v in enumerate(cols):
                for cy in range(h):
                    if v & (top >> cy):
                        X, Y = x + cx, yo + cy
                        if 0 <= X < img.width and 0 <= Y < img.height:
                            px[X, Y] = color
            x += w
        return x


# ---------------------------------------------------------------- primitives (no anti-aliasing)

def fill_round_rect(d, x0, y0, x1, y1, r, color):
    """Same algorithm as the firmware (uiFillRoundRect): 3 rectangles + 4 quarter circles."""
    if color is None:
        return
    r = max(0, min(r, (x1 - x0) // 2, (y1 - y0) // 2))
    if r == 0:
        d.rectangle([x0, y0, x1, y1], fill=color)
        return
    if x1 - r >= x0 + r:
        d.rectangle([x0 + r, y0, x1 - r, y1], fill=color)
    if y1 - r >= y0 + r:
        d.rectangle([x0, y0 + r, x1, y1 - r], fill=color)
    for cx, cy in ((x0 + r, y0 + r), (x1 - r, y0 + r), (x0 + r, y1 - r), (x1 - r, y1 - r)):
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                if dx * dx + dy * dy <= r * r + r:  # same rule as GUI_FillCircle
                    X, Y = cx + dx, cy + dy
                    if x0 <= X <= x1 and y0 <= Y <= y1:
                        d.point((X, Y), fill=color)


def round_rect_border(img, x0, y0, x1, y1, r, color, width, inner_color):
    fill_round_rect(ImageDraw.Draw(img), x0, y0, x1, y1, r, color)
    fill_round_rect(ImageDraw.Draw(img), x0 + width, y0 + width, x1 - width, y1 - width,
                    max(0, r - width), inner_color)


def ring(img, cx, cy, r, thickness, frac, color_on, color_off):
    """Progress ring, starting at the top, clockwise. Per pixel test (easy to port to C)."""
    import math
    px = img.load()
    ri = r - thickness
    for y in range(cy - r, cy + r + 1):
        for x in range(cx - r, cx + r + 1):
            dx, dy = x - cx, y - cy
            d2 = dx * dx + dy * dy
            if ri * ri < d2 <= r * r + r:
                a = math.atan2(dx, -dy)  # 0 at the top, grows clockwise
                if a < 0:
                    a += 2 * math.pi
                c = color_on if a <= frac * 2 * math.pi else color_off
                if c is not None:
                    px[x, y] = c


# ---------------------------------------------------------------- rendering

class Renderer:
    def __init__(self, theme, palette_name=None):
        self.theme = theme
        pal = dict(theme['palettes'][theme.get('default_palette', 'mint')])
        if palette_name:
            pal.update(theme['palettes'][palette_name])
        self.palette = pal
        self.fonts = Fonts(FONT_DIR, theme.get('fonts', {}))

    def col(self, c):
        return parse_color(c, self.palette)

    def fmt(self, text, data):
        return re.sub(r'\{(\w+)\}', lambda m: str(data.get(m.group(1), m.group(0))), text)

    def ellipsize(self, text, size, maxw):
        if self.fonts.text_width(text, size) <= maxw:
            return text
        while text and self.fonts.text_width(text + '...', size) > maxw:
            text = text[:-1]
        return text + '...'

    def render(self, screen, data):
        img = Image.new('RGB', (LCD_W, LCD_H), self.col(screen.get('background', '@bg')))
        boxes = []
        for el in screen['elements']:
            self.element(img, el, data, boxes, 0, 0)
        return quantize565(img), boxes

    def element(self, img, el, data, boxes, ox, oy):
        t = el['type']
        x0, y0 = ox + el.get('x', 0), oy + el.get('y', 0)
        w, h = el.get('w', 0), el.get('h', 0)
        x1, y1 = x0 + w - 1, y0 + h - 1
        d = ImageDraw.Draw(img)
        if el.get('id') and w > 0 and h > 0 and t != 'ring':
            boxes.append((el['id'], x0, y0, x1, y1, bool(el.get('touch'))))

        if t == 'group':
            for ch in el['children']:
                self.element(img, ch, data, boxes, x0, y0)
        elif t == 'rect':
            if el.get('border'):
                round_rect_border(img, x0, y0, x1, y1, el.get('radius', 0), self.col(el['border']),
                                  el.get('border_width', 1), self.col(el.get('fill')))
            else:
                fill_round_rect(d, x0, y0, x1, y1, el.get('radius', 0), self.col(el.get('fill')))
        elif t == 'line':
            d.line([x0, y0, ox + el['x2'], oy + el['y2']], fill=self.col(el['color']), width=el.get('width', 1))
        elif t == 'text':
            tx0, ty0, tx1, ty1 = self.text(img, el, data, x0, y0, w, h)
            if el.get('id') and not (w > 0 and h > 0):  # text box (width = sample text)
                boxes.append((el['id'], x0 if w else tx0, ty0, (x1 if w else tx1), ty1, False))
        elif t == 'icon':
            size = el.get('size', min(w, h) or 24)
            bg = self.col(el.get('bg', '@bg'))
            ic = icons.render(el['name'], size, self.col(el.get('color', '@text')), bg)
            ix = x0 + (w - size) // 2 if w else x0
            iy = y0 + (h - size) // 2 if h else y0
            img.paste(ic, (ix, iy))
            if el.get('id'):  # icons with an id also go to the header (position for the firmware)
                boxes.append((el['id'], ix, iy, ix + size - 1, iy + size - 1, bool(el.get('touch'))))
        elif t == 'thumb':
            self.thumb(img, el, data, x0, y0, w, h)
        elif t == 'bar':
            frac = max(0.0, min(1.0, float(self.fmt(el['value'], data)) / 100.0))
            r = el.get('radius', h // 2)
            fill_round_rect(d, x0, y0, x1, y1, r, self.col(el.get('track', '@track')))
            if frac > 0:
                fw = max(2 * r, int(round(w * frac)))
                fill_round_rect(d, x0, y0, x0 + fw - 1, y1, r, self.col(el.get('fill', '@accent')))
        elif t == 'ring':
            frac = float(self.fmt(el['value'], data)) / 100.0
            r = el['r']
            cx, cy = x0 + r, y0 + r
            ring(img, cx, cy, r, el.get('thickness', 5), frac,
                 self.col(el.get('fill', '@accent')), self.col(el.get('track', '@track')))
            boxes.append((el.get('id', 'ring'), x0, y0, x0 + 2 * r, y0 + 2 * r, bool(el.get('touch'))))
            if 'label' in el:
                self.text(img, dict(el['label'], align='center'), data, x0, y0, 2 * r + 1, 2 * r + 1)
        elif t == 'button':
            self.button(img, el, data, x0, y0, w, h)
        else:
            raise ValueError('unknown element type: %s' % t)

    def text(self, img, el, data, x0, y0, w, h):
        size = el.get('font', 'normal')
        s = self.fmt(el['text'], data)
        if w:
            s = self.ellipsize(s, size, w)
        tw, th = self.fonts.text_width(s, size), self.fonts.text_height(size)
        align = el.get('align', 'left')
        x = x0
        if w and align == 'center':
            x = x0 + (w - tw) // 2
        elif w and align == 'right':
            x = x0 + w - tw
        y = y0 + (h - th) // 2 if h else y0
        self.fonts.draw(img, x, y, s, size, self.col(el.get('color', '@text')))
        return x, y, x + max(tw, 1) - 1, y + th - 1

    def thumb(self, img, el, data, x0, y0, w, h):
        d = ImageDraw.Draw(img)
        r = el.get('radius', 0)
        fill_round_rect(d, x0, y0, x0 + w - 1, y0 + h - 1, r, self.col(el.get('bg', '@card')))
        path = data.get(el.get('source', 'thumbnail'))
        if path and os.path.exists(os.path.join(HERE, path)):
            th = Image.open(os.path.join(HERE, path)).convert('RGBA')
            pad = el.get('padding', 0)
            side = min(w, h) - 2 * pad
            if th.width != side:
                th = th.resize((side, side), Image.NEAREST)  # the TFT does not scale: preview only
            bg = Image.new('RGBA', th.size, self.col(el.get('bg', '@card')) + (255,))
            bg.alpha_composite(th)
            img.paste(bg.convert('RGB'), (x0 + (w - side) // 2, y0 + (h - side) // 2))
            if r:  # cut the corners with the color behind
                mask = Image.new('L', (w, h), 0)
                fill_round_rect(ImageDraw.Draw(mask), 0, 0, w - 1, h - 1, r, 255)
                outer = Image.new('RGB', (w, h), self.col(el.get('outer', '@bg')))
                region = img.crop((x0, y0, x0 + w, y0 + h))
                img.paste(Image.composite(region, outer, mask), (x0, y0))

    def button(self, img, el, data, x0, y0, w, h):
        pressed = el.get('pressed', False)
        fill = self.col(el.get('pressed_fill', '@card_hi') if pressed else el.get('fill', '@card'))
        fill_round_rect(ImageDraw.Draw(img), x0, y0, x0 + w - 1, y0 + h - 1, el.get('radius', 10), fill)
        label = el.get('label')
        isz = el.get('icon_size', 32)
        if el.get('icon'):
            iy = y0 + (h - isz - (26 if label else 0)) // 2
            ic = icons.render(el['icon'], isz, self.col(el.get('icon_color', '@text')),
                              fill)
            img.paste(ic, (x0 + (w - isz) // 2, iy))
            ly = iy + isz + 2
        else:
            ly = y0 + (h - self.fonts.text_height(el.get('font', 'normal'))) // 2  # real font height
        if label:
            self.text(img, {'text': label, 'font': el.get('font', 'normal'), 'align': 'center',
                            'color': el.get('color', '@text')}, data, x0, ly, w, 0)


# ---------------------------------------------------------------- output

def debug_overlay(img, boxes, scale):
    big = img.resize((img.width * scale, img.height * scale), Image.NEAREST)
    d = ImageDraw.Draw(big)
    for name, x0, y0, x1, y1, touch in boxes:
        c = (255, 64, 160) if touch else (80, 200, 255)
        d.rectangle([x0 * scale, y0 * scale, (x1 + 1) * scale - 1, (y1 + 1) * scale - 1], outline=c, width=1)
        d.text((x0 * scale + 3, y0 * scale + 2), '%s %d,%d %dx%d' % (name, x0, y0, x1 - x0 + 1, y1 - y0 + 1), fill=c)
    return big


def write_header(name, screen, boxes, palette):
    os.makedirs(GENERATED, exist_ok=True)
    tag = re.sub(r'\W', '_', name).upper()
    lines = ['// Generated by tools/ui/engine.py from screens/%s.json. DO NOT EDIT.' % name,
             '// Rectangles as GUI_RECT {x0, y0, x1, y1}, with exclusive x1/y1.',
             '#ifndef _LAYOUT_%s_H_' % tag, '#define _LAYOUT_%s_H_' % tag, '', '// colors (RGB565)']
    for k, v in palette.items():
        lines.append('#define LY_COLOR_%-14s 0x%04X  // %s' % (k.upper(), to565(parse_color(v, palette)), v))
    lines.append('')
    seen = set()
    for bid, x0, y0, x1, y1, touch in boxes:
        if bid in seen:
            continue
        seen.add(bid)
        n = 'LY_%s_%s' % (tag, re.sub(r'\W', '_', bid).upper())
        lines.append('#define %-36s {%3d, %3d, %3d, %3d}%s' % (n + '_RECT', x0, y0, x1 + 1, y1 + 1,
                                                                  '  // touch' if touch else ''))
    lines += ['', '#endif', '']
    with open(os.path.join(GENERATED, 'layout_%s.h' % name), 'w', newline='\n') as f:
        f.write('\n'.join(lines))


def write_index(names):
    cards = '\n'.join(
        '<section><h2>{0}</h2><img src="{0}@3x.png" width="960"><img src="{0}_debug@3x.png" width="960"></section>'
        .format(n) for n in names)
    html = ('<!doctype html><meta charset="utf-8"><title>TFT35 layouts</title>'
            '<style>body{background:#0b0c0f;color:#ddd;font-family:sans-serif;margin:24px}'
            'img{image-rendering:pixelated;display:block;margin:8px 0;border-radius:6px}'
            'section{margin-bottom:40px}</style><h1>TFT35 screens (480x320, scaled 2x)</h1>' + cards)
    with open(os.path.join(PREVIEW, 'index.html'), 'w', encoding='utf-8') as f:
        f.write(html)


def load_json(path):
    with open(path, encoding='utf-8') as f:
        return json.load(f)


def render_screen(name, palette_name=None):
    theme = load_json(os.path.join(SCREENS, '_theme.json'))
    screen = load_json(os.path.join(SCREENS, name + '.json'))
    rnd = Renderer(theme, palette_name or screen.get('palette'))
    data = dict(theme.get('sample', {}))
    data.update(screen.get('sample', {}))
    img, boxes = rnd.render(screen, data)
    os.makedirs(PREVIEW, exist_ok=True)
    suffix = '' if not palette_name else '_' + palette_name
    img.save(os.path.join(PREVIEW, name + suffix + '.png'))
    img.resize((LCD_W * 3, LCD_H * 3), Image.NEAREST).save(os.path.join(PREVIEW, name + suffix + '@3x.png'))
    debug_overlay(img, boxes, 3).save(os.path.join(PREVIEW, name + suffix + '_debug@3x.png'))
    if not palette_name:
        write_header(name, screen, boxes, rnd.palette)
    return name + suffix


def all_screens():
    return sorted(f[:-5] for f in os.listdir(SCREENS) if f.endswith('.json') and not f.startswith('_'))


def main(argv):
    palette = None
    if '--palette' in argv:
        i = argv.index('--palette')
        palette = argv[i + 1]
        del argv[i:i + 2]
    watch = '--watch' in argv
    argv = [a for a in argv if a != '--watch']
    names = argv or all_screens()

    def run():
        done = []
        for n in names:
            done.append(render_screen(n, palette))
            print('ok', n, '->', os.path.join('preview', done[-1] + '.png'))
        write_index(sorted(f[:-7] for f in os.listdir(PREVIEW) if f.endswith('@3x.png') and '_debug' not in f))

    run()
    if watch:
        stamp = None
        while True:
            s = max(os.path.getmtime(os.path.join(SCREENS, f)) for f in os.listdir(SCREENS))
            s = max(s, os.path.getmtime(os.path.join(HERE, 'icons.py')))
            if stamp is not None and s != stamp:
                try:
                    run()
                except Exception as e:  # noqa: BLE001
                    print('error:', e)
            stamp = s
            time.sleep(1)


if __name__ == '__main__':
    main(sys.argv[1:])
