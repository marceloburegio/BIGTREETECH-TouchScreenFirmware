"""Original vector icons (simple strokes), drawn on a 100x100 grid.

They are rendered at 4x and scaled down over the background color, as a theme BMP would be
(the LCD has no transparency: the background is "baked" into the icon). gen_ui_assets.py renders
them white on black to get the coverage (alpha) of each pixel.
"""
from PIL import Image, ImageDraw

SS = 4  # supersampling


def _pen(size):
    k = size * SS / 100.0
    return k


def render(name, size, color, bg):
    if name not in ICONS:
        raise KeyError('unknown icon: %s (available: %s)' % (name, ', '.join(sorted(ICONS))))
    big = Image.new('RGB', (size * SS, size * SS), bg)
    d = ImageDraw.Draw(big)
    k = _pen(size)

    def P(*pts):
        return [(x * k, y * k) for x, y in pts]

    def line(pts, w=9):
        d.line(P(*pts), fill=color, width=max(1, int(w * k)), joint='curve')
        for p in (pts[0], pts[-1]):  # round caps
            r = w * k / 2
            d.ellipse([p[0] * k - r, p[1] * k - r, p[0] * k + r, p[1] * k + r], fill=color)

    def poly(pts, fill=True):
        d.polygon(P(*pts), fill=color if fill else None, outline=color)

    def rrect(x0, y0, x1, y1, r, fill=True, w=9):
        if fill:
            d.rounded_rectangle([x0 * k, y0 * k, x1 * k, y1 * k], r * k, fill=color)
        else:
            d.rounded_rectangle([x0 * k, y0 * k, x1 * k, y1 * k], r * k, outline=color, width=int(w * k))

    def circle(cx, cy, r, fill=True, w=9):
        box = [(cx - r) * k, (cy - r) * k, (cx + r) * k, (cy + r) * k]
        if fill:
            d.ellipse(box, fill=color)
        else:
            d.ellipse(box, outline=color, width=int(w * k))

    def arc(cx, cy, r, a0, a1, w=9):
        d.arc([(cx - r) * k, (cy - r) * k, (cx + r) * k, (cy + r) * k], a0, a1, fill=color, width=int(w * k))

    def cut(pts):
        d.polygon(P(*pts), fill=bg)

    ICONS[name](line, poly, rrect, circle, arc, cut)
    return big.resize((size, size), Image.LANCZOS)


def _nozzle(line, poly, rrect, circle, arc, cut):
    rrect(22, 10, 78, 40, 6)
    poly([(30, 44), (70, 44), (58, 66), (42, 66)])
    poly([(44, 70), (56, 70), (52, 80), (48, 80)])
    line([(28, 90), (72, 90)], 7)


def _bed(line, poly, rrect, circle, arc, cut):
    for x in (28, 50, 72):
        line([(x, 14), (x - 6, 26), (x + 6, 40), (x, 52)], 7)
    rrect(10, 64, 90, 78, 5)
    line([(20, 86), (20, 92)], 7)
    line([(80, 86), (80, 92)], 7)


def _fan(line, poly, rrect, circle, arc, cut):
    for a in range(4):
        import math
        t = math.radians(a * 90)
        c, s = math.cos(t), math.sin(t)

        def R(x, y):
            return (50 + x * c - y * s, 50 + x * s + y * c)
        poly([R(0, 0), R(10, -30), R(30, -38), R(26, -16)])
    circle(50, 50, 9)


def _speed(line, poly, rrect, circle, arc, cut):
    arc(50, 58, 38, 160, 380)
    line([(50, 58), (70, 34)], 9)
    circle(50, 58, 8)


def _flow(line, poly, rrect, circle, arc, cut):
    poly([(50, 10), (74, 52), (26, 52)])
    circle(50, 62, 24)


def _z(line, poly, rrect, circle, arc, cut):
    line([(50, 14), (50, 86)], 8)
    poly([(36, 28), (50, 8), (64, 28)])
    poly([(36, 72), (50, 92), (64, 72)])
    line([(14, 50), (34, 50)], 7)
    line([(66, 50), (86, 50)], 7)


def _clock(line, poly, rrect, circle, arc, cut):
    circle(50, 50, 38, fill=False, w=9)
    line([(50, 26), (50, 52), (66, 62)], 8)


def _hourglass(line, poly, rrect, circle, arc, cut):
    line([(24, 12), (76, 12)], 8)
    line([(24, 88), (76, 88)], 8)
    poly([(30, 16), (70, 16), (54, 50), (70, 84), (30, 84), (46, 50)])
    cut([(38, 22), (62, 22), (50, 44)])
    cut([(50, 58), (40, 78), (60, 78)])
    poly([(42, 78), (58, 78), (50, 66)])


def _layers(line, poly, rrect, circle, arc, cut):
    poly([(50, 14), (88, 34), (50, 54), (12, 34)])
    line([(14, 52), (50, 70), (86, 52)], 8)
    line([(14, 70), (50, 88), (86, 70)], 8)


def _pause(line, poly, rrect, circle, arc, cut):
    rrect(24, 16, 42, 84, 5)
    rrect(58, 16, 76, 84, 5)


def _play(line, poly, rrect, circle, arc, cut):
    poly([(28, 14), (82, 50), (28, 86)])


def _stop(line, poly, rrect, circle, arc, cut):
    rrect(20, 20, 80, 80, 10)


def _tune(line, poly, rrect, circle, arc, cut):
    for y, x in ((26, 64), (50, 34), (74, 58)):
        line([(12, y), (88, y)], 7)
        circle(x, y, 11)


def _babystep(line, poly, rrect, circle, arc, cut):
    line([(20, 82), (80, 82)], 8)
    line([(50, 12), (50, 64)], 8)
    poly([(34, 50), (50, 72), (66, 50)])
    poly([(34, 30), (50, 8), (66, 30)])


def _back(line, poly, rrect, circle, arc, cut):
    line([(20, 50), (80, 50)], 10)
    line([(46, 22), (18, 50), (46, 78)], 10)


def _home(line, poly, rrect, circle, arc, cut):
    poly([(50, 12), (90, 46), (80, 46), (80, 86), (20, 86), (20, 46), (10, 46)])
    cut([(42, 60), (58, 60), (58, 86), (42, 86)])


def _menu(line, poly, rrect, circle, arc, cut):
    for x in (14, 56):
        for y in (14, 56):
            rrect(x, y, x + 30, y + 30, 7)


def _bell(line, poly, rrect, circle, arc, cut):
    circle(50, 50, 40, fill=False, w=9)
    line([(50, 26), (50, 56)], 10)
    circle(50, 72, 6)


def _thermo(line, poly, rrect, circle, arc, cut):
    rrect(40, 10, 60, 66, 10, fill=False, w=8)
    circle(50, 74, 16)
    line([(50, 40), (50, 74)], 8)


def _filament(line, poly, rrect, circle, arc, cut):
    circle(50, 50, 38, fill=False, w=9)
    circle(50, 50, 12)
    arc(50, 50, 24, 200, 320, 6)


def _check(line, poly, rrect, circle, arc, cut):
    line([(18, 52), (40, 74), (82, 28)], 11)


def _sd(line, poly, rrect, circle, arc, cut):
    poly([(26, 10), (66, 10), (78, 22), (78, 90), (22, 90), (22, 14)])
    for x in (36, 48, 60):
        cut([(x - 3, 18), (x + 3, 18), (x + 3, 34), (x - 3, 34)])


ICONS = {
    'nozzle': _nozzle, 'bed': _bed, 'fan': _fan, 'speed': _speed, 'flow': _flow, 'z': _z,
    'clock': _clock, 'hourglass': _hourglass, 'layers': _layers, 'pause': _pause, 'play': _play,
    'stop': _stop, 'tune': _tune, 'babystep': _babystep, 'back': _back, 'home': _home, 'menu': _menu,
    'alert': _bell, 'thermo': _thermo, 'filament': _filament, 'check': _check, 'sd': _sd,
}
