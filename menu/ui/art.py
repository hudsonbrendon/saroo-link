#!/usr/bin/env python3
"""The menu's pixel art as C: one palette, the sprites of tools/pixel_art.py (the Link's page wears the same ones)
the Jersey 10 font in bitmap and SAROO in Jersey 15 (both OFL).

    uv run --with fonttools,brotli,segno python3 menu/ui/art.py     writes menu/ui/art.h

Index 0 of the palette is transparent: the cover on the layer below shows through it.
"""
import io, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path.insert(0, os.path.join(ROOT, "tools"))
import pixel_art as P  # noqa: E402

# Named colours first, in this order: the C code calls them by these names.
NAMED = [
    ("INK", P.INK), ("K0", P.K0), ("K1", P.K1), ("K2", P.K2), ("K3", P.K3), ("K4", P.K4), ("K5", P.K5),
    ("A", P.A_), ("B", P.B_), ("C", P.C_), ("BLUE", P.BLUE), ("VIOLET", P.VIOLET), ("PALE", P.PALE),
    ("GOLD", P.GOLD), ("GOLD2", P.GOLD2), ("SOFT", "#a9a9bb"), ("BAD", "#ff6b6b"), ("SCREEN", "#07070c"),
    ("BLACK", "#000000"), ("SCREEN_LO", "#2a2a3a"), ("FIELD", "#101016"), ("NAVY", "#1c2f8a"),
    ("SEL", "#26306e"), ("SEL_HI", "#3a4aa8"), ("SEL_LO", "#141a40"),
]
SKY = ["#1c2f8a", "#231f78", "#2a1a62", "#1e1446", "#120e2a", "#08080e"]


def small(rows, colours):
    a = P.Art(len(rows[0]), len(rows))
    a.rows(0, 0, rows, colours)
    return a


def trophy8():
    return small(["oooooooo", "oYYYYYDo", "oYWYYYDo", ".oYYYDo.", "..oYDo..", "...oo...", "..oYDo..", ".oooooo."],
                 {"o": P.INK, "Y": P.GOLD, "W": "#fff4c0", "D": P.GOLD2})


def disc8():
    return small(["..oooo..", ".oSSSSo.", "oSWSSSSo", "oSSooSSo", "oSSooSSo", "oSSSSSSo", ".oSSSSo.", "..oooo.."],
                 {"o": P.INK, "S": P.K0, "W": P.PALE})


def lock8():
    return small(["..SSSS..", ".S....S.", ".S....S.", "YYYYYYYY", "YYYYYYYY", "YYYooYYY", "YYYYYYYY", "YYYYYYYY"],
                 {"o": P.INK, "Y": "#a9a9bb", "S": P.K0})


def star8():
    return small(["....o....", "...oYo...", "ooooYoooo", "oYYYYYYDo", ".oYYYYDo.", ".oYYoYDo.", "oYDo.oYDo", "ooo...ooo"],
                 {"o": P.INK, "Y": P.GOLD, "D": P.GOLD2})


def bars(level):
    """Wi-Fi signal, 0 to 4 bars, 11 by 9."""
    a = P.Art(11, 9)
    for k in range(4):
        h = 2 + k * 2
        a.rect(k * 3, 9 - h, 2, h, P.A_ if k < level else P.K2)
    return a


def arrow():
    return small(["o.....", "oo....", "oYo...", "oYYo..", "oYYYo.", "oYYo..", "oYo...", "oo....", "o....."],
                 {"o": P.INK, "Y": P.GOLD})


def wordmark():
    """SAROO in Jersey 15 (the page's title font), pale with a one-pixel ink shadow: a sprite, so the menu does not
    carry the whole font for one word."""
    h, top, glyphs, widths = font(os.path.join(ROOT, "docs", "fonts", "jersey15.woff2"), 50, 16, -1)
    text = "SAROO"
    w = sum(widths[ord(ch) - 0x20] for ch in text) + 1
    a = P.Art(w, h + 1)
    x = 0
    for ch in text:
        rows = glyphs[ord(ch) - 0x20]
        for y, bits in enumerate(rows):
            for i in range(32):
                if bits & (1 << (31 - i)):
                    a.dot(x + i + 1, y + 1, P.INK)
        for y, bits in enumerate(rows):
            for i in range(32):
                if bits & (1 << (31 - i)):
                    a.dot(x + i, y, P.PALE)
        x += widths[ord(ch) - 0x20]
    return a


SPRITES = {
    "wordmark": wordmark, "logo": P.logo, "a": lambda: P.button("a"), "b": lambda: P.button("b"), "c": lambda: P.button("c"),
    "trophy": P.icon_trophy, "disc": P.icon_disc, "cart": P.icon_cart, "system": P.icon_console, "save": P.icon_save,
    "net": P.icon_net, "trophy8": trophy8, "disc8": disc8, "lock8": lock8, "arrow": arrow, "star8": star8,
    "bars0": lambda: bars(0), "bars1": lambda: bars(1), "bars2": lambda: bars(2), "bars3": lambda: bars(3), "bars4": lambda: bars(4),
}


BASE = 16  # 0-15: the stock menu's 16 VGA colours, which its debug text still uses; 0 is transparent


def palette(sprites):
    colours = [None] + ["vga%d" % i for i in range(1, BASE)] + [c.lower() for _, c in NAMED] + [c.lower() for c in SKY]
    for art in sprites.values():
        for row in art.px:
            for c in row:
                if c and c.lower() not in colours:
                    colours.append(c.lower())
    assert len(colours) <= 256, len(colours)
    return colours


EXTRA = "ĄąĆćĘęŁłŃńŚśŹźŻżĂăȘșȚț"  # the letters of Polish and of Romanian that Latin-1 has not


def font(path, grid, top, bottom, extra=""):
    """A pixel font at its own size, read from its outlines: every glyph is drawn on a grid of `grid` font units,
    so each pixel is in or out at its middle (nonzero winding). Rows from `top` down to `bottom` (pixels above the
    baseline, negative below). Latin-1, then the letters of `extra`; one u32 per row, bit 31 = left; and each glyph's
    advance."""
    from fontTools.ttLib import TTFont
    from fontTools.pens.recordingPen import RecordingPen
    f = TTFont(path)
    f.flavor = None
    gs, cmap = f.getGlyphSet(), f.getBestCmap()
    glyphs, widths = [], []
    for code in list(range(0x20, 0x100)) + [ord(c) for c in extra]:
        name = cmap.get(code) if (code < 0x7f or code >= 0xa0) else None
        name = name or cmap[ord("?")]
        pen = RecordingPen()
        gs[name].draw(pen)
        polys, cur = [], []
        for op, args in pen.value:
            if op == "moveTo":
                cur = [args[0]]
            elif op == "lineTo":
                cur.append(args[0])
            elif op in ("closePath", "endPath"):
                polys.append(cur)
                cur = []
        def inside(x, y):
            w = 0
            for poly in polys:
                for (x0, y0), (x1, y1) in zip(poly, poly[1:] + poly[:1]):
                    if y0 <= y < y1 and x < x0 + (y - y0) * (x1 - x0) / (y1 - y0):
                        w += 1
                    elif y1 <= y < y0 and x < x0 + (y - y0) * (x1 - x0) / (y1 - y0):
                        w -= 1
            return w != 0
        adv = round(gs[name].width / grid)
        assert adv <= 32, (code, adv)
        rows = []
        for py in range(top, bottom, -1):
            bits = 0
            for px in range(32):
                if inside((px + .5) * grid, (py - .5) * grid):
                    bits |= 1 << (31 - px)
            rows.append(bits)
        glyphs.append(rows)
        widths.append(adv)
    return top - bottom, top, glyphs, widths


def qr_bits(text):
    import segno
    q = segno.make(text, error="m", boost_error=False)
    m = [[1 if v else 0 for v in row] for row in q.matrix]
    return len(m), m


def main():
    sprites = {name: draw() for name, draw in SPRITES.items()}
    pal = palette(sprites)
    index = {c: i for i, c in enumerate(pal)}
    out = ["// Generated by menu/ui/art.py from tools/pixel_art.py and docs/fonts/jersey15.woff2. Do not edit.",
           "#pragma once", ""]
    out.append("enum {")
    out += ["\tP_%s = %d," % (name, index[c.lower()]) for name, c in NAMED]
    out.append("\tP_SKY = %d, P_SKY_N = %d," % (index[SKY[0].lower()], len(SKY)))
    out.append("};")
    out.append("static const unsigned int ui_palette[%d] = {  // 0x00BBGGRR, as the menu's CRAM wants" % len(pal))
    vals = []
    vga = [0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
           0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff]  # as conio.c's vga_pal, RGB
    for c in pal:
        if c and c.startswith("vga"):
            v = vga[int(c[3:])]
            r, g, b = v >> 16, v >> 8 & 255, v & 255
        else:
            r, g, b = P.rgb(c) if c else (0, 0, 0)
        vals.append("0x%06x" % (b << 16 | g << 8 | r))
    out += ["\t" + ", ".join(vals[i:i + 8]) + "," for i in range(0, len(vals), 8)]
    out.append("};")
    out.append("#define UI_PALETTE_N %d" % len(pal))
    out.append("")
    names = list(sprites)
    out.append("enum {" + ", ".join("S_%s" % n.upper() for n in names) + ", S_N};")
    for n, art in sprites.items():
        data = [index[c.lower()] if c else 0 for row in art.px for c in row]
        out.append("static const unsigned char spr_%s[] = {%s};" % (n, ",".join(map(str, data))))
    out.append("static const struct { unsigned char w, h; const unsigned char *px; } ui_sprites[S_N] = {")
    out += ["\t{%d, %d, spr_%s}," % (sprites[n].w, sprites[n].h, n) for n in names]
    out.append("};")
    out.append("")
    path = os.path.join(HERE, "fonts", "Jersey10-Regular.ttf")
    height, ascent, glyphs, widths = font(path, 75, 14, -4, EXTRA)
    n = 224 + len(EXTRA)
    assert max(widths) <= 16 and all(not (r & 0xffff) for g in glyphs for r in g)
    out.append("#define FONT_H %d" % height)
    out.append("#define FONT_EXTRA %d  // letters past Latin-1, after its 224: Polish's and Romanian's" % len(EXTRA))
    out.append("static const unsigned short font_extra[FONT_EXTRA] = {%s};" % ",".join("0x%x" % ord(c) for c in EXTRA))
    out.append("static const unsigned char font_w[%d] = {%s};" % (n, ",".join(map(str, widths))))
    out.append("static const unsigned short font_rows[%d][FONT_H] = {  // Jersey 10, Latin-1 and font_extra, bit 15 = left" % n)
    out += ["\t{%s}," % ",".join("0x%x" % (r >> 16) for r in g) for g in glyphs]
    out.append("};")
    open(os.path.join(HERE, "art.h"), "w").write("\n".join(out) + "\n")
    n, m = qr_bits("http://saroolink.local/")
    q = ["// A sample QR for the preview: http://saroolink.local/", "#define QR_SAMPLE_N %d" % n,
         "static const unsigned char qr_sample[%d] = {%s};" % (n * n, ",".join(str(v) for row in m for v in row))]
    open(os.path.join(HERE, "qr_sample.h"), "w").write("\n".join(q) + "\n")
    print("art.h: %d colours, %d sprites, %d bytes of pixels" % (len(pal), len(names), sum(a.w * a.h for a in sprites.values())))


if __name__ == "__main__":
    main()
