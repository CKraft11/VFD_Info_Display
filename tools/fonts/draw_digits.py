"""Draw the clock digit fonts from stroke paths and write them as text grids.

The digits are built from orthogonal centre-line paths with rounded corners,
stroked at a fixed width, and sampled at 8x8 per pixel (a pixel is lit when
more than half of it is covered). Change the paths or the metrics below, run
this, then run build_fonts.py.

    python tools/fonts/draw_digits.py
"""
import math
import os

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SS = 8  # samples per pixel per axis


def digit_paths(w, h, s, one_x=0.6):
    """Centre-line paths for each glyph, in pixel units. s = stroke width.
    one_x: where the "1" sits, as a fraction of the width."""
    o = s / 2
    L, R = o, w - o          # left/right stroke centres
    T, B = o, h - o          # top/bottom stroke centres
    M = h / 2                # middle bar centre
    X0, X1, Y1 = 0, w, h     # outer edges (for butt-ended strokes)
    return {
        "0": [[(L, M), (L, T), (R, T), (R, B), (L, B), (L, M)]],
        "1": [[(w * one_x, 0), (w * one_x, Y1)]],
        "2": [[(X0, T), (R, T), (R, M), (L, M), (L, B), (X1, B)]],
        "3": [[(X0, T), (R, T), (R, B), (X0, B)], [(w * 0.3, M), (R, M)]],
        "4": [[(L, 0), (L, M), (X1, M)], [(R, 0), (R, Y1)]],
        "5": [[(X1, T), (L, T), (L, M), (R, M), (R, B), (X0, B)]],
        "6": [[(X1, T), (L, T), (L, B), (R, B), (R, M), (L, M)]],
        "7": [[(X0, T), (R, T), (R, Y1)]],
        "8": [[(L, M), (L, T), (R, T), (R, B), (L, B), (L, M)], [(L, M), (R, M)]],
        "9": [[(X0, B), (R, B), (R, T), (L, T), (L, M), (X1, M)]],
        "-": [[(w * 0.15, M), (w * 0.85, M)]],
    }


def rasterize(paths, w, h, s, r):
    """Pixels covered by the stroked paths; corners rounded with centre-line radius r."""
    prims = []  # ("seg", ax, ay, bx, by) | ("arc", cx, cy, a0, a1)
    for pts in paths:
        cur = pts[0]
        for i in range(1, len(pts)):
            p = pts[i]
            if i < len(pts) - 1:  # round the corner at p
                n = pts[i + 1]
                din = ((p[0] - cur[0]), (p[1] - cur[1]))
                dout = ((n[0] - p[0]), (n[1] - p[1]))
                lin, lout = math.hypot(*din), math.hypot(*dout)
                din = (din[0] / lin, din[1] / lin)
                dout = (dout[0] / lout, dout[1] / lout)
                rr = min(r, lin / 2 if i > 1 else lin, lout / 2)
                a = (p[0] - din[0] * rr, p[1] - din[1] * rr)
                b = (p[0] + dout[0] * rr, p[1] + dout[1] * rr)
                c = (a[0] + dout[0] * rr, a[1] + dout[1] * rr)
                prims.append(("seg", *cur, *a))
                prims.append(("arc", *c, rr, a, b))
                cur = b
            else:
                prims.append(("seg", *cur, *p))
    half = s / 2
    lit = set()
    for py in range(h):
        for px in range(w):
            hits = 0
            for sy in range(SS):
                for sx in range(SS):
                    x, y = px + (sx + 0.5) / SS, py + (sy + 0.5) / SS
                    if any(covers(pr, x, y, half) for pr in prims):
                        hits += 1
            if hits * 2 > SS * SS:
                lit.add((px, py))
    return lit


def covers(pr, x, y, half):
    if pr[0] == "seg":
        _, ax, ay, bx, by = pr
        dx, dy = bx - ax, by - ay
        ln2 = dx * dx + dy * dy
        if ln2 == 0:
            return False
        t = ((x - ax) * dx + (y - ay) * dy) / ln2
        if t < 0 or t > 1:  # butt ends
            return False
        qx, qy = ax + t * dx, ay + t * dy
        return math.hypot(x - qx, y - qy) <= half
    _, cx, cy, rr, a, b = pr
    d = math.hypot(x - cx, y - cy)
    if abs(d - rr) > half:
        return False
    # inside the quarter between the arc's end points (as seen from the centre)?
    va, vb, v = (a[0] - cx, a[1] - cy), (b[0] - cx, b[1] - cy), (x - cx, y - cy)
    return (va[0] * v[0] + va[1] * v[1]) >= -1e-9 and (vb[0] * v[0] + vb[1] * v[1]) >= -1e-9


def colon(w, h, dot, gap_above_mid):
    """Two square dots, centred horizontally, symmetric about the middle."""
    x0 = (w - dot) // 2
    mid = h / 2
    tops = [round(mid - gap_above_mid - dot), round(mid + gap_above_mid)]
    return {(x0 + i, t + j) for t in tops for i in range(dot) for j in range(dot)}


def write(name, comment, w, h, s, r, gap, colon_dot, colon_gap, colon_w, space, one_x=0.6):
    paths = digit_paths(w, h, s, one_x)
    glyphs = {ch: rasterize(p, w, h, s, r) for ch, p in paths.items()}
    glyphs[":"] = colon(colon_w, h, colon_dot, colon_gap)
    lines = [f"# {name}: {comment}",
             "# Drawn by tools/fonts/draw_digits.py (stroke paths, rounded corners). One row",
             "# per pixel, row length = advance, '#' = lit. Hand edits are lost if you rerun it.",
             f"name {name}", f"ascent {h}", "descent 0", ""]
    for ch in "0123456789:-":
        cell = (colon_w + gap) if ch == ":" else (w + gap)
        lines.append(f"char {ord(ch)} {ch!r}")
        for y in range(h):
            lines.append("".join("#" if (x, y) in glyphs[ch] else "." for x in range(cell)))
        lines.append("")
    lines.append("char 32 ' '")
    lines += ["." * space for _ in range(h)] + [""]
    path = os.path.join(ROOT, "fonts", f"{name}.txt")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print(f"wrote {path}")
    return glyphs


def preview(name, glyphs, w, h, text):
    rows = [""] * h
    for ch in text:
        g = glyphs[ch]
        cw = max((x for x, _ in g), default=0) + 1 if ch == ":" else w
        for y in range(h):
            rows[y] += "".join("#" if (x, y) in g else " " for x in range(cw)) + "    "
    print(f"--- {name}")
    print("\n".join(r.rstrip() for r in rows))


if __name__ == "__main__":
    xl = write("vfd_xl", "clock digits, 18x34, 4 px strokes", 18, 34, 4, 5, gap=4,
               colon_dot=4, colon_gap=3, colon_w=4, space=8)
    m = write("vfd_m", "small digits in the same style, 9x16, 2 px strokes", 9, 16, 2, 2.5, gap=2,
              colon_dot=2, colon_gap=2, colon_w=2, space=4)
    # Flip-clock face: digits are drawn dark inside lit cards, so no spacing of their own.
    flip = write("vfd_flip", "flip-card digits (lit, inside an outlined card), 12x25, 3 px strokes", 12, 25, 3, 4,
                 gap=0, colon_dot=3, colon_gap=3, colon_w=3, space=12, one_x=6.5 / 12)
    preview("vfd_xl", xl, 18, 34, "0123456789:")
    preview("vfd_m", m, 9, 16, "0123456789:")
    preview("vfd_flip", flip, 12, 25, "0123456789")
