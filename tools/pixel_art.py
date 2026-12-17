#!/usr/bin/env python3
"""Draws SAROO Link's pixel art: the frames of its page, the pad's A B C, the icons and the mark.
Python alone, no image library (the drawing class is PS1 Link's).

    python3 tools/pixel_art.py            pastes the sprites into firmware/web/index.html and writes brand/*.png
    python3 tools/pixel_art.py --check    fails if what is on disk is not what this draws

The sprites are data: URLs in custom properties, between /*<sprites>*/ and /*</sprites>*/ in the page.
"""
import base64, math, os, re, struct, sys, zlib

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
PAGE = os.path.join(ROOT, "firmware", "web", "index.html")

# The palette: the black plastic of the console, the grey of its buttons, the three colours of the pad's
# A B C and the blue and violet of the ringed planet.
INK = "#050508"
K0, K1, K2, K3, K4, K5 = "#6e6e7c", "#555561", "#3d3d47", "#2c2c34", "#1e1e25", "#131318"
A_, B_, C_ = "#3ecf6e", "#f4c430", "#4d8dff"
BLUE, VIOLET, PALE = "#3558e0", "#7a4fe0", "#e9e9f2"
GOLD, GOLD2 = "#ffd23e", "#f0a020"


def rgb(colour):
    return tuple(int(colour[i:i + 2], 16) for i in (1, 3, 5))


class Art:
    def __init__(self, w, h):
        self.w, self.h, self.px = w, h, [[None] * w for _ in range(h)]

    def dot(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y][x] = c

    def rect(self, x, y, w, h, c):
        for j in range(y, y + h):
            for i in range(x, x + w):
                self.dot(i, j, c)

    def box(self, x, y, w, h, c, edge=INK):
        self.rect(x, y, w, h, edge)
        self.rect(x + 1, y + 1, w - 2, h - 2, c)

    def oval(self, cx, cy, rx, ry, c, edge=None):
        inside = lambda i, j: ((i - cx) / rx) ** 2 + ((j - cy) / ry) ** 2 <= 1.0
        for j in range(int(cy - ry) - 1, int(cy + ry) + 2):
            for i in range(int(cx - rx) - 1, int(cx + rx) + 2):
                if inside(i, j):
                    rim = edge and not (inside(i - 1, j) and inside(i + 1, j) and inside(i, j - 1) and inside(i, j + 1))
                    self.dot(i, j, edge if rim else c)

    def rows(self, x, y, lines, colours):
        for j, line in enumerate(lines):
            for i, ch in enumerate(line):
                if ch in colours:
                    self.dot(x + i, y + j, colours[ch])

    def png(self, scale=1):
        rows = [[c for c in row for _ in range(scale)] for row in self.px for _ in range(scale)]
        raw = b"".join(b"\0" + b"".join(bytes(rgb(c)) + b"\xff" if c else b"\0\0\0\0" for c in row) for row in rows)
        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
        return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w * scale, self.h * scale, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def frame(fill, hi, lo, edge=INK, deep=1):
    """A 9 by 9 frame for border-image (slice 4): outline with the corners cut, a lit edge, a shaded one."""
    a = Art(9, 9)
    a.rect(1, 0, 7, 9, edge); a.rect(0, 1, 9, 7, edge)
    a.rect(1, 1, 7, 7, fill)
    a.rect(1, 1, 7, 1, hi); a.rect(1, 1, 1, 7, hi)
    a.rect(2, 8 - deep, 6, deep, lo); a.rect(7, 2, 1, 6, lo)
    return a


def sky():
    """The backdrop: the planet's blue falling to black through violet, six colours with an ordered dither."""
    steps = ["#1c2f8a", "#231f78", "#2a1a62", "#1e1446", "#120e2a", "#08080e"]
    bayer = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]
    a = Art(4, 240)
    for j in range(240):
        at = j / 240 * (len(steps) - 1)
        for i in range(4):
            a.dot(i, j, steps[min(len(steps) - 1, int(at) + (at - int(at) > (bayer[j % 4][i] + .5) / 16))])
    return a


LETTERS = {
    "a": (A_, ["..###..", ".#...#.", "#.....#", "#.....#", "#######", "#.....#", "#.....#"]),
    "b": (B_, ["######.", "#.....#", "#.....#", "######.", "#.....#", "#.....#", "######."]),
    "c": (C_, [".#####.", "#.....#", "#......", "#......", "#......", "#.....#", ".#####."]),
}


def button(name):
    """One of the pad's three big buttons, 15 by 15: its colour, its letter pressed into it."""
    colour, glyph = LETTERS[name]
    a = Art(15, 15)
    a.oval(7, 7, 7.4, 7.4, colour, INK)
    a.rect(4, 2, 6, 1, PALE)                                   # the light on its dome
    a.rows(4, 4, glyph, {"#": INK})
    return a


def planet(a, cx, cy, r):
    """The ringed planet: violet into blue, its tilted ring in the pad's three colours, passing behind and in front."""
    a.oval(cx, cy, r, r, BLUE, INK)
    a.oval(cx - r * .25, cy - r * .3, r * .55, r * .5, VIOLET)
    a.rect(int(cx - r * .5), int(cy - r * .6), 2, 1, PALE)
    tilt, steps = math.radians(-22), 400
    for k in range(steps):
        t = 2 * math.pi * k / steps
        x, y = r * 1.75 * math.cos(t), r * .5 * math.sin(t)
        x, y = cx + x * math.cos(tilt) - y * math.sin(tilt), cy + x * math.sin(tilt) + y * math.cos(tilt)
        if math.sin(t) < 0 and (x - cx) ** 2 + (y - cy) ** 2 < (r + 1) ** 2:
            continue                                           # the far side, behind the planet
        a.rect(round(x), round(y), 1, 2, (A_, B_, C_)[int((math.cos(t) + 1) / 2 * 2.999)])


def logo():
    """The mark, 32 by 32: the planet on a slab of the console's plastic."""
    a = Art(32, 32)
    a.rect(2, 0, 28, 32, INK); a.rect(0, 2, 32, 28, INK); a.rect(1, 1, 30, 30, INK)
    a.rect(2, 2, 28, 28, K3); a.rect(3, 1, 26, 1, K2); a.rect(1, 3, 1, 26, K2); a.rect(3, 30, 26, 1, K5); a.rect(30, 3, 1, 26, K5)
    a.rect(3, 2, 26, 1, K1); a.rect(2, 3, 1, 26, K1)
    planet(a, 15.5, 15.5, 7)
    return a


def icon_trophy():
    a = Art(16, 16)
    cup = ["...oooooooooo...", ".ooYYYYYYYYYYoo.", "oYoYWYYYYYYDoYo.", "oYoYWYYYYYYDoYo.", "oYoYWYYYYYYDoYo.", ".ooYWYYYYYYDoo..",
           "...oYYYYYYDo....", "....oYYYYDo.....", ".....oYYDo......", "......oYo.......", "......oYo.......", ".....oYYDo......",
           "...ooooooooo....", "...oDDDDDDDo....", "...ooooooooo....", "................"]
    a.rows(0, 0, cup, {"o": INK, "Y": GOLD, "W": "#fff4c0", "D": GOLD2})
    return a


def icon_disc():
    a = Art(16, 16)
    a.oval(7.5, 7.5, 7.6, 7.6, "#c9c9d6", INK)
    a.oval(7.5, 7.5, 5.5, 5.5, "#a9b6e8")
    a.oval(5.5, 5, 2.5, 2, "#e8ecff")
    a.oval(7.5, 7.5, 2.2, 2.2, K4, INK)
    return a


def icon_cart():
    """The SAROO: a cartridge board with its micro-USB socket on top."""
    a = Art(16, 16)
    a.box(1, 3, 14, 11, "#1f6a9a")
    a.rect(2, 4, 12, 1, "#3d8cc0")
    a.box(6, 1, 5, 4, "#b8b8c4")                               # the socket
    a.box(4, 7, 5, 4, K4); a.dot(5, 8, K1)                     # the chip
    a.rect(11, 7, 2, 2, GOLD); a.dot(11, 11, A_)
    for i in range(2, 14, 2):
        a.rect(i, 14, 1, 2, GOLD)                              # the edge connector
    return a


def icon_console():
    a = Art(16, 16)
    a.box(0, 4, 16, 9, K2); a.rect(1, 5, 14, 1, K0)
    a.oval(7.5, 8.5, 4.5, 2.6, K3, INK)                        # the lid
    a.rect(2, 10, 2, 1, C_); a.rect(5, 10, 2, 1, K0); a.dot(13, 10, A_)
    a.rect(1, 13, 14, 1, K4)
    return a


def icon_save():
    a = Art(16, 16)
    a.box(2, 1, 12, 14, K1)
    a.rect(4, 2, 8, 4, PALE); a.rect(9, 3, 2, 2, K3)
    a.box(4, 8, 8, 6, C_, K4); a.rect(5, 10, 6, 1, PALE)
    return a


def icon_net():
    a = Art(16, 16)
    waves = ["..aaaaaaaaaa..", ".a..........a.", "a...bbbbbb...a", "...b......b...", "..b...cc...b..", "....c....c....", "......pp......", "......pp......"]
    a.rows(1, 3, waves, {"a": A_, "b": B_, "c": C_, "p": PALE})
    return a


def icon_tv():
    """The TV the SAROO's menu is on: a set with the ringed planet's blue on its screen."""
    a = Art(16, 16)
    a.box(0, 2, 16, 12, K2); a.rect(1, 3, 14, 1, K0)
    a.box(2, 4, 10, 8, BLUE, INK); a.rect(3, 5, 3, 1, PALE); a.rect(3, 6, 1, 2, VIOLET)
    a.dot(13, 6, A_); a.dot(13, 8, B_); a.dot(13, 10, C_)
    a.rect(3, 14, 3, 2, INK); a.rect(10, 14, 3, 2, INK)
    return a


def caret():
    a = Art(5, 3)
    a.rows(0, 0, ["#####", ".###.", "..#.."], {"#": PALE})
    return a


# The flags of the page's languages, 16 by 11 inside an outline, drawn at their own scale: every pixel decided.
RED, WHITE, YELLOW, GREEN, NAVY, SKY = "#d52b1e", "#f4f4f8", "#ffcc00", "#009b3a", "#012169", "#0d5eaf"


def flag(draw):
    a = Art(18, 13)
    a.rect(0, 0, 18, 13, INK)
    f = Art(16, 11)
    draw(f)
    for j in range(11):
        for i in range(16):
            a.dot(i + 1, j + 1, f.px[j][i])
    return a


def stripes(colours, across=False):
    """Even bands: across=True is vertical ones (left to right), else top to bottom."""
    def draw(f):
        n = len(colours)
        for k, c in enumerate(colours):
            if across:
                x0, x1 = round(16 * k / n), round(16 * (k + 1) / n)
                f.rect(x0, 0, x1 - x0, 11, c)
            else:
                y0, y1 = round(11 * k / n), round(11 * (k + 1) / n)
                f.rect(0, y0, 16, y1 - y0, c)
    return draw


def fill_where(f, test, c):
    for j in range(f.h):
        for i in range(f.w):
            if test(i, j):
                f.dot(i, j, c)


def brazil(f):
    f.rect(0, 0, 16, 11, GREEN)
    fill_where(f, lambda i, j: abs(i - 7.5) / 7 + abs(j - 5) / 4.6 <= 1, YELLOW)
    f.oval(7.5, 5, 2.6, 2.6, NAVY)
    f.rect(6, 5, 4, 1, WHITE)


def britain(f):
    f.rect(0, 0, 16, 11, NAVY)
    on = lambda i, j, w: abs(j - i * 10 / 15) < w or abs(j - (10 - i * 10 / 15)) < w
    fill_where(f, lambda i, j: on(i, j, 1.4), WHITE)
    fill_where(f, lambda i, j: on(i, j, .5), RED)
    f.rect(0, 4, 16, 3, WHITE); f.rect(6, 0, 4, 11, WHITE)
    f.rect(0, 5, 16, 1, RED); f.rect(7, 0, 2, 11, RED)


def spain(f):
    f.rect(0, 0, 16, 11, RED); f.rect(0, 3, 16, 5, YELLOW)


def sweden(f):
    f.rect(0, 0, 16, 11, SKY); f.rect(0, 4, 16, 3, YELLOW); f.rect(4, 0, 3, 11, YELLOW)


def greece(f):
    for j in range(11):
        f.rect(0, j, 16, 1, SKY if j % 2 == 0 else WHITE)
    f.rect(0, 0, 6, 5, SKY); f.rect(0, 2, 6, 1, WHITE); f.rect(2, 0, 1, 5, WHITE)


def japan(f):
    f.rect(0, 0, 16, 11, WHITE); f.oval(7.5, 5, 3.2, 3.2, "#bc002d")


def china(f):
    f.rect(0, 0, 16, 11, "#de2910")
    f.rows(1, 1, ["..#..", "#####", ".###.", "#...#"], {"#": YELLOW})
    for x, y in ((7, 1), (8, 3), (8, 5), (7, 7)):
        f.dot(x, y, YELLOW)


def taiwan(f):
    f.rect(0, 0, 16, 11, "#fe0000"); f.rect(0, 0, 8, 6, "#000095")
    f.rows(1, 0, ["..#..", "#####", ".###.", "#####", "..#.."], {"#": WHITE})
    f.dot(3, 2, "#000095")


FLAGS = {"pt": brazil, "en": britain, "es": spain, "fr": stripes(["#0055a4", WHITE, "#ef4135"], True),
         "de": stripes(["#000000", "#dd0000", YELLOW]), "it": stripes(["#009246", WHITE, "#ce2b37"], True),
         "pl": stripes([WHITE, "#dc143c"]), "ro": stripes(["#002b7f", "#fcd116", "#ce1126"], True), "sv": sweden,
         "el": greece, "ru": stripes([WHITE, "#0039a6", "#d52b1e"]), "ja": japan, "zh": china, "zh-Hant": taiwan}


SPRITES = {"sky": sky, "logo": logo, "a": lambda: button("a"), "b": lambda: button("b"), "c": lambda: button("c"),
           "trophy": icon_trophy, "disc": icon_disc, "cart": icon_cart, "system": icon_console, "save": icon_save, "net": icon_net,
           "tv": icon_tv, "caret": caret, **{"flag-" + code: (lambda d=d: flag(d)) for code, d in FLAGS.items()},
           # frames, for border-image: the console's plastic, a key and the same pressed, a screen, a field
           "plastic": lambda: frame(K3, K1, K5), "key": lambda: frame(K1, K0, K4, deep=2), "key-down": lambda: frame(K3, K5, K1),
           "screen": lambda: frame("#07070c", "#000000", "#2a2a3a"), "field": lambda: frame("#101016", "#000000", K1)}


def sprites_css():
    return "/*<sprites>*/:root{" + "".join("--px-%s:url(data:image/png;base64,%s);" % (name, base64.b64encode(draw().png()).decode())
                                             for name, draw in SPRITES.items()) + "}/*</sprites>*/"


if __name__ == "__main__":
    page = open(PAGE, encoding="utf-8").read()
    new = re.sub(r"/\*<sprites>\*/.*?/\*</sprites>\*/", lambda _: sprites_css(), page, count=1, flags=re.S)
    assert "/*<sprites>*/" in new, "firmware/web/index.html needs a /*<sprites>*//*</sprites>*/ block"
    files = {os.path.join(ROOT, "brand", "logo-mark.png"): logo().png(8), os.path.join(ROOT, "brand", "icon.png"): logo().png(2)}
    if "--check" in sys.argv:
        stale = [p for p, d in files.items() if not os.path.exists(p) or open(p, "rb").read() != d] + ([PAGE] if new != page else [])
        sys.exit("not what tools/pixel_art.py draws: " + ", ".join(stale) if stale else 0)
    open(PAGE, "w", encoding="utf-8").write(new)
    for path, data in files.items():
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, "wb").write(data)
    print(len(SPRITES), "sprites,", len(sprites_css()), "bytes of CSS")
