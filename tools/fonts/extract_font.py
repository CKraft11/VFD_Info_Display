"""Rasterize a pixel-style TTF into an editable text grid (fonts/<name>.txt).

Run once per font to seed the grid; after that the .txt file is the source of
truth and can be edited by hand (one '#' per lit pixel). Needs freetype-py.

    python extract_font.py VT323-Regular.ttf 50 vfd_xl "0123456789: " --digit-gap 3
"""
import argparse
import freetype

ASCII = "".join(chr(c) for c in range(32, 127))


def rasterize(path, ppem, chars):
    face = freetype.Face(path)
    face.set_pixel_sizes(0, ppem)
    glyphs = {}
    for ch in chars:
        if face.get_char_index(ch) == 0 and ch != " ":
            continue
        face.load_char(ch, freetype.FT_LOAD_RENDER | freetype.FT_LOAD_TARGET_MONO | freetype.FT_LOAD_MONOCHROME)
        g, bm = face.glyph, face.glyph.bitmap
        ink = set()
        for y in range(bm.rows):
            for x in range(bm.width):
                if bm.buffer[y * bm.pitch + x // 8] & (0x80 >> (x % 8)):
                    ink.add((g.bitmap_left + x, g.bitmap_top - 1 - y))  # x from pen, y up from baseline
        glyphs[ch] = {"ink": ink, "adv": g.advance.x >> 6}
    return glyphs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ttf")
    ap.add_argument("ppem", type=int)
    ap.add_argument("name")
    ap.add_argument("chars", nargs="?", default=ASCII + "°")
    ap.add_argument("--gap", type=int, default=1, help="blank columns after each glyph")
    ap.add_argument("--digit-gap", type=int, default=None, help="gap for digits (all digits share one width)")
    ap.add_argument("--space", type=int, default=None, help="width of the space character")
    ap.add_argument("--native", action="store_true", help="keep the font's own advances (already pixel-aligned)")
    ap.add_argument("--source", default="")
    ap.add_argument("-o", "--out")
    a = ap.parse_args()

    glyphs = rasterize(a.ttf, a.ppem, a.chars)
    allink = [p for g in glyphs.values() for p in g["ink"]]
    ascent = max(y for _, y in allink) + 1
    descent = max(0, -min(y for _, y in allink))

    digits = [c for c in "0123456789" if c in glyphs]
    dmin = min((x for c in digits for x, _ in glyphs[c]["ink"]), default=0)
    dmax = max((x for c in digits for x, _ in glyphs[c]["ink"]), default=0)
    dgap = a.digit_gap if a.digit_gap is not None else a.gap

    lines = [f"# {a.name}: {a.source}",
             "# Each glyph is drawn on its full cell: one row per pixel from the top of the",
             "# ascent to the bottom of the descent, row length = advance. '#' = lit pixel.",
             "# Edit freely, then run tools/fonts/build_fonts.py.",
             f"name {a.name}", f"ascent {ascent}", f"descent {descent}", ""]
    for ch in a.chars:
        if ch not in glyphs:
            continue
        g = glyphs[ch]
        if a.native:
            x0, width = 0, g["adv"]
        elif ch in digits:
            x0, width = dmin, dmax - dmin + 1 + dgap
        elif g["ink"]:
            x0 = min(x for x, _ in g["ink"])
            width = max(x for x, _ in g["ink"]) - x0 + 1 + a.gap
        else:  # space
            x0, width = 0, a.space if a.space is not None else max(1, g["adv"] // 2)
        if ch == " " and a.space is not None:
            width = a.space
        label = repr(ch) if ch.isprintable() else "?"
        lines.append(f"char {ord(ch)} {label}")
        for y in range(ascent - 1, -descent - 1, -1):
            lines.append("".join("#" if (x0 + x, y) in g["ink"] else "." for x in range(width)))
        lines.append("")
    out = a.out or f"{a.name}.txt"
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print(f"{out}: {len(glyphs)} glyphs, ascent {ascent}, descent {descent}")


if __name__ == "__main__":
    main()
