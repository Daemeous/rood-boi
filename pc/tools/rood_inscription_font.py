#!/usr/bin/env python3
"""Build Rood Inscription, rood-boi's own inscription face, from Marcellus (OFL 1.1).

    <python with fontTools> pc/tools/rood_inscription_font.py [--out DIR]

Deterministic: the same Marcellus gives a byte-identical font. Our changes, all by rule (nothing traced):
  - every letter's outline condensed (CONDENSE), then flattened and offset outward (heavier stems), corners mitred;
  - wedge serifs: a small triangle at every square stem corner on the baseline and the cap line;
  - flares that grow out of the strokes: at every sharp vertex at the top or bottom of a letter (the joins of M, N,
    V, W ...) the letter's own two sides run on past the vertex to a point, bent a little; the top terminal of C
    swells and lifts into a hook above the cap line, tapering to a point; G's and S's swell into a blunt serif lifted
    barely above it;
  - + and - drawn with the figures' strokes;
  - A drawn anew from its outline (a thin side and a thick one meeting in a pointed apex above the cap line), R from
    strokes (thick and thin, vertical stress; a short straight leg), and the figures 0-9 likewise, lining and tabular
    (the rings of 0, 6, 8, 9 two ellipses each: the counter widest at its middle);
  - tight spacing: side bearings scaled down.
The result is renamed (Marcellus is a Reserved Font Name), keeps the original copyright with a line for ours, and
ships with the OFL text. Needs fontTools (any recent version)."""
import argparse
import math
import pathlib
import shutil

from fontTools.pens.basePen import BasePen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC = ROOT / "pc/third_party/fonts/Marcellus/Marcellus-Regular.ttf"
OUT = ROOT / "pc/third_party/fonts/RoodInscription"
FAMILY = "Rood Inscription"

# the rules' sizes, in font units (2048 to the em, capitals 1434 tall)
CAP = 1434
WEIGHT = 34          # outward offset of every outline
MITER = 2.5          # mitre limit, times the offset
SERIF_LEN = 95       # wedge serif: along the line
SERIF_RISE = 150     # wedge serif: up the stem
CONDENSE = 0.90      # every letter drawn this wide (the stems keep their weight); figures keep their tabular cells
SPUR_LEN = 100       # a vertex's pointed overshoot: how far its tip reaches past the vertex
SPUR_DEPTH = 70      # ... and how far inside the vertex its base is (the base is the letter's width there)
SPUR_CURL = 0.12     # ... its tip bent sideways, times its length
SPUR_TAPER = 1.6     # a flare's width falls as (1 - t) ** taper: above 1 the sides curve in to a fine point
HOOK_RISE = 120      # C: how far the top terminal's hook lifts above the cap line
HOOK_LEAN = 50       # ... and how far its tip leans out past the terminal
HOOK_SWELL = 1.15    # ... the hook's base, times the terminal's own height
SWELL_RISE = 20      # G, S: the top terminal swells into a serif lifted only this far above the cap line
SWELL_LEAN = 35      # ... its point this far out past the terminal
SWELL_BACK = 0.9     # ... how far back along the arm the swelling starts, times the terminal's height
VERTEX_ANGLE = 75    # degrees: a vertex sharper than this at a letter's top or bottom grows an overshoot
SPACING = 0.55       # side bearings kept
STEM = 205           # A, R: a vertical stroke's width
HAIR = 62            # ... a horizontal one's
FIG_STEM = 195       # figures: a vertical stroke's width
FIG_HAIR = 100       # ... a horizontal one's
FIG_W = 860          # figures' outline width (tabular)
FIG_ADV = 1000       # figures' advance (tabular)
SIGN = 680           # + and -: their arms' reach (with the figures' strokes; the pictures they fill are small)
MINUS = 520          # - alone: its width
R_LEG = 720          # R's leg: how far right of the stem's centre its foot lands, before CONDENSE
FLAT = 14            # flattening step along curves
SIMPLIFY = 1.5       # point reduction tolerance

LETTERS = [chr(c) for c in range(ord("A"), ord("Z") + 1)]
KEEP = LETTERS + [chr(c) for c in range(ord("0"), ord("9") + 1)] + list("%:,.+- ")
TERMINAL_HOOK, TERMINAL_SWELL = "C", "GS"  # the top terminal: a hook, or a swollen serif
TERMINAL_FACE = 80   # a top terminal's face: the arm's points this near its far right


class Flatten(BasePen):
    """A glyph's contours as point lists (curves sampled every FLAT units)."""

    def __init__(self, glyphset):
        super().__init__(glyphset)
        self.contours, self.cur = [], None

    def _moveTo(self, p):
        self.cur = [p]

    def _lineTo(self, p):
        self.cur.append(p)

    def _qCurveToOne(self, c, p):
        a = self.cur[-1]
        n = max(2, int(math.ceil((math.dist(a, c) + math.dist(c, p)) / FLAT)))
        for i in range(1, n + 1):
            t = i / n
            self.cur.append(((1 - t) ** 2 * a[0] + 2 * (1 - t) * t * c[0] + t * t * p[0],
                             (1 - t) ** 2 * a[1] + 2 * (1 - t) * t * c[1] + t * t * p[1]))

    def _curveToOne(self, c1, c2, p):
        a = self.cur[-1]
        n = max(2, int(math.ceil((math.dist(a, c1) + math.dist(c1, c2) + math.dist(c2, p)) / FLAT)))
        for i in range(1, n + 1):
            t, u = i / n, 1 - i / n
            self.cur.append((u ** 3 * a[0] + 3 * u * u * t * c1[0] + 3 * u * t * t * c2[0] + t ** 3 * p[0],
                             u ** 3 * a[1] + 3 * u * u * t * c1[1] + 3 * u * t * t * c2[1] + t ** 3 * p[1]))

    def _closePath(self):
        c = self.cur
        if len(c) > 1 and math.dist(c[0], c[-1]) < 1e-6:
            c = c[:-1]
        if len(c) >= 3:
            self.contours.append(c)
        self.cur = None

    _endPath = _closePath


def area(c):
    return 0.5 * sum(c[i][0] * c[(i + 1) % len(c)][1] - c[(i + 1) % len(c)][0] * c[i][1] for i in range(len(c)))


def clockwise(c):
    """TrueType's ink side: clockwise (negative area, y up)."""
    return c if area(c) < 0 else c[::-1]


def dedupe(c, eps=0.5):
    out = []
    for p in c:
        if not out or math.dist(out[-1], p) > eps:
            out.append(p)
    if len(out) > 1 and math.dist(out[0], out[-1]) <= eps:
        out.pop()
    return out


def simplify(c, tol=SIMPLIFY):
    """Douglas-Peucker on a closed contour (split at its two farthest points)."""
    if len(c) < 8:
        return c
    i0 = 0
    i1 = max(range(len(c)), key=lambda i: math.dist(c[0], c[i]))

    def dp(pts):
        if len(pts) < 3:
            return pts
        a, b = pts[0], pts[-1]
        L = math.dist(a, b) or 1e-9
        k, dmax = 0, -1.0
        for i in range(1, len(pts) - 1):
            d = abs((b[0] - a[0]) * (a[1] - pts[i][1]) - (a[0] - pts[i][0]) * (b[1] - a[1])) / L
            if d > dmax:
                k, dmax = i, d
        if dmax <= tol:
            return [a, b]
        return dp(pts[: k + 1])[:-1] + dp(pts[k:])

    first = dp(c[i0: i1 + 1])
    second = dp(c[i1:] + [c[0]])
    return first[:-1] + second[:-1]


def offset(c, w):
    """Move a clockwise (ink on the right) contour's edges out by w (the left normal), corners mitred."""
    n = len(c)
    out = []
    for i in range(n):
        p0, p1, p2 = c[i - 1], c[i], c[(i + 1) % n]
        d0 = (p1[0] - p0[0], p1[1] - p0[1])
        d1 = (p2[0] - p1[0], p2[1] - p1[1])
        l0, l1 = math.hypot(*d0) or 1e-9, math.hypot(*d1) or 1e-9
        n0 = (-d0[1] / l0, d0[0] / l0)
        n1 = (-d1[1] / l1, d1[0] / l1)
        m = (n0[0] + n1[0], n0[1] + n1[1])
        ml = math.hypot(*m)
        if ml < 1e-6:
            out.append((p1[0] + n1[0] * w, p1[1] + n1[1] * w))
            continue
        m = (m[0] / ml, m[1] / ml)
        cos_half = m[0] * n1[0] + m[1] * n1[1]
        k = w / max(cos_half, 1e-6)
        if k > MITER * w:  # (a very sharp corner: bevelled)
            out.append((p1[0] + n0[0] * w, p1[1] + n0[1] * w))
            out.append((p1[0] + n1[0] * w, p1[1] + n1[1] * w))
        else:
            out.append((p1[0] + m[0] * k, p1[1] + m[1] * k))
    return out


def flare(spine, w0, taper=SPUR_TAPER):
    """A flare along spine (a point list from its base to its tip): w0 wide at the base, falling to a point."""
    n = len(spine) - 1
    left, right = [], []
    for i in range(n):
        a, b = spine[max(i - 1, 0)], spine[i + 1]
        dx, dy = b[0] - a[0], b[1] - a[1]
        L = math.hypot(dx, dy) or 1e-9
        hw = 0.5 * w0 * (1 - i / n) ** taper
        left.append((spine[i][0] - dy / L * hw, spine[i][1] + dx / L * hw))
        right.append((spine[i][0] + dy / L * hw, spine[i][1] - dx / L * hw))
    return clockwise(dedupe(left + [spine[-1]] + right[::-1]))


def crossings(contours, y):
    xs = []
    for c in contours:
        for i in range(len(c)):
            a, b = c[i - 1], c[i]
            if (a[1] - y) * (b[1] - y) < 0:
                xs.append(a[0] + (y - a[1]) * (b[0] - a[0]) / (b[1] - a[1]))
    return sorted(xs)


def bracket(contours, x, y):
    """The ink run on the line y that holds (or is nearest to) x."""
    xs = crossings(contours, y)
    runs = [(xs[i], xs[i + 1]) for i in range(0, len(xs) - 1, 2)]
    return min(runs, key=lambda r: 0 if r[0] <= x <= r[1] else min(abs(r[0] - x), abs(r[1] - x)), default=None)


def meet(a0, a1, b0, b1):
    d1, d2 = (a1[0] - a0[0], a1[1] - a0[1]), (b1[0] - b0[0], b1[1] - b0[1])
    den = d1[0] * d2[1] - d1[1] * d2[0]
    if abs(den) < 1e-9:
        return None
    t = ((b0[0] - a0[0]) * d2[1] - (b0[1] - a0[1]) * d2[0]) / den
    return (a0[0] + d1[0] * t, a0[1] + d1[1] * t)


def overshoot(contours, p, direction):
    """A vertex's pointed overshoot: the letter's two sides, taken SPUR_DEPTH and twice that inside the vertex at p,
    run on past it (direction +1 up, -1 down) until they meet in a point at most SPUR_LEN beyond, bent a little."""
    y1, y2 = p[1] - direction * SPUR_DEPTH, p[1] - direction * 2 * SPUR_DEPTH
    r1, r2 = bracket(contours, p[0], y1), bracket(contours, p[0], y2)
    if not r1 or not r2 or r1[1] - r1[0] > 6 * SPUR_DEPTH:
        return None
    tip = meet((r2[0], y2), (r1[0], y1), (r2[1], y2), (r1[1], y1))
    reach = (tip[1] - p[1]) * direction if tip else 0
    if not tip or reach < 0 or reach > SPUR_LEN:
        tip = ((r1[0] + r1[1]) / 2, p[1] + direction * SPUR_LEN)
    tip = (tip[0] + SPUR_CURL * SPUR_LEN, tip[1])
    left, right = (r1[0], y1), (r1[1], y1)
    sag = 0.08 * (r1[1] - r1[0])  # the sides bow in a little: a flare, not a cone
    lmid = ((left[0] + tip[0]) / 2 + sag, (left[1] + tip[1]) / 2)
    rmid = ((right[0] + tip[0]) / 2 - sag, (right[1] + tip[1]) / 2)
    pts = bez(left, lmid, tip, n=8) + bez(tip, rmid, right, n=8)[1:]
    return clockwise(dedupe(pts))


def hook(t_top, t_low):
    """C: the top terminal (its outer edge from t_top down to t_low) swells and lifts into a hook."""
    h = math.dist(t_top, t_low) * HOOK_SWELL
    base = ((t_top[0] + t_low[0]) / 2 - 0.35 * h, (t_top[1] + t_low[1]) / 2)
    ctrl = (max(t_top[0], t_low[0]) + 0.2 * HOOK_LEAN, t_top[1])
    tip = (max(t_top[0], t_low[0]) + HOOK_LEAN, CAP + HOOK_RISE)
    return flare(bez(base, ctrl, tip, n=20), h)


def swell(t_top, t_low):
    """G, S: the top terminal swells into a serif: its top edge rises from the arm, SWELL_BACK terminals back, in a
    curve to a blunt point SWELL_RISE above the cap line and SWELL_LEAN out, then runs down the terminal's face."""
    h = math.dist(t_top, t_low)
    x = max(t_top[0], t_low[0])
    start = (t_top[0] - SWELL_BACK * h, t_top[1] - 0.15 * h)
    tip = (x + SWELL_LEAN, CAP + SWELL_RISE)
    top = bez(start, (t_top[0] - 0.2 * h, t_top[1] + 0.05 * h), tip, n=12)
    face = bez(tip, (x + 0.6 * SWELL_LEAN, (t_top[1] + t_low[1]) / 2), (t_low[0], t_low[1]), n=10)[1:]
    inner = [(t_low[0] - 0.35 * h, t_low[1] + 0.45 * h)]  # (inside the arm, above its lower edge)
    return clockwise(dedupe(top + face + inner))


def wedge(corner, out_x, up):
    """A wedge serif at a stem's square corner: along the line by out_x (signed), up (or down) the stem."""
    x, y = corner
    return clockwise([(x, y), (x + out_x, y), (x, y + up)])


def stroke(path, closed=False, stem=STEM, hair=HAIR):
    """Contours of a pen stroke along path: thick when going up or down, thin when going across."""
    pts = dedupe(path)
    n = len(pts)
    left, right = [], []
    for i in range(n):
        a = pts[i - 1] if (i > 0 or closed) else pts[i]
        b = pts[(i + 1) % n] if (i < n - 1 or closed) else pts[i]
        dx, dy = b[0] - a[0], b[1] - a[1]
        L = math.hypot(dx, dy) or 1e-9
        dx, dy = dx / L, dy / L
        hw = 0.5 * (hair + (stem - hair) * abs(dy))
        left.append((pts[i][0] - dy * hw, pts[i][1] + dx * hw))
        right.append((pts[i][0] + dy * hw, pts[i][1] - dx * hw))
    if closed:  # a ring: its outside and its inside, wound opposite
        a, b = (left, right) if abs(area(left)) > abs(area(right)) else (right, left)
        return [clockwise(a), clockwise(b)[::-1]]
    return [clockwise(left + right[::-1])]


def arc(cx, cy, rx, ry, a0, a1, step=6):
    n = max(2, int(abs(a1 - a0) / step))
    return [(cx + rx * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
             cy + ry * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


def bez(p0, p1, p2, p3=None, n=24):
    out = []
    for i in range(n + 1):
        t, u = i / n, 1 - i / n
        if p3 is None:
            out.append((u * u * p0[0] + 2 * u * t * p1[0] + t * t * p2[0], u * u * p0[1] + 2 * u * t * p1[1] + t * t * p2[1]))
        else:
            out.append((u ** 3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t ** 3 * p3[0],
                        u ** 3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t ** 3 * p3[1]))
    return out


def line(a, b, n=2):
    return [(a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n) for i in range(n + 1)]


def draw_A():
    """A, from its outline: a thin left side and a thick right one meeting in a pointed apex SPUR_LEN above the cap
    line, a crossbar, wedge feet."""
    w = 1300 * CONDENSE
    lw, rw = STEM * 0.45, STEM * 1.05
    tip = (w * 0.5 + SPUR_CURL * SPUR_LEN, CAP + 0.8 * SPUR_LEN)
    lo, li = (90 - lw / 2, 0), (90 + lw / 2, 0)
    ri, ro = (w - 90 - rw / 2, 0), (w - 90 + rw / 2, 0)
    # the inner edges: parallel to the outer ones, a stroke's width in
    crotch = meet(li, (tip[0] + lw, tip[1]), ri, (tip[0] - rw, tip[1]))
    cs = [clockwise([lo, tip, ro, ri, crotch, li])]
    cs += stroke(line((w * 0.26, CAP * 0.33), (w * 0.76, CAP * 0.33)))      # crossbar
    for x in (90, w - 90):  # wedge feet
        cs.append(clockwise([(x - 170, 0), (x + 170, 0), (x, SERIF_RISE)]))
    return cs, w + 40


def draw_R():
    stem_x = 140 + STEM / 2
    bw = 380 * CONDENSE
    cs = []
    cs += stroke(line((stem_x, 0), (stem_x, CAP)))
    bowl = ([(stem_x, CAP - HAIR / 2), (stem_x + bw, CAP - HAIR / 2)]
            + arc(stem_x + bw, CAP * 0.74, 330 * CONDENSE, CAP * 0.26 - HAIR / 2, 90, -90)[1:] + [(stem_x, CAP * 0.48 + HAIR / 2)])
    cs += stroke(bowl)
    leg = stem_x + R_LEG * CONDENSE
    cs += stroke(line((stem_x + 0.8 * bw, CAP * 0.48), (leg, 0)), stem=STEM * 1.0, hair=STEM * 0.85)  # straight leg
    cs.append(clockwise([(stem_x - 190, 0), (stem_x + 190, 0), (stem_x, SERIF_RISE)]))
    cs.append(clockwise([(stem_x - 190, CAP), (stem_x, CAP - SERIF_RISE), (stem_x + 60, CAP)]))
    cs.append(clockwise([(leg - 120, 0), (leg + 130, 0), (leg - 30, 120)]))  # the leg's foot
    return cs, int(leg + 170)


def ring(cx, cy, rx, ry, stem=FIG_STEM, hair=FIG_HAIR):
    """An oval ring about the centre line (rx, ry): outside and inside are both ellipses, so the counter is widest at
    its middle."""
    outer = arc(cx, cy, rx + stem / 2, ry + hair / 2, 0, 360, step=3)[:-1]
    inner = arc(cx, cy, rx - stem / 2, ry - hair / 2, 0, 360, step=3)[:-1]
    return [clockwise(outer), clockwise(inner)[::-1]]


def draw_figure(d):
    W, H = FIG_W, CAP
    adv = FIG_ADV
    m = (adv - W) / 2
    T = FIG_STEM / 2
    Hh = FIG_HAIR / 2

    def X(x):
        return m + x

    paths, cs = [], []
    if d == "0":
        cs += ring(X(W / 2), H / 2, W / 2 - T, H / 2 - Hh + 12)
    elif d == "1":
        paths += [line((X(W / 2), 0), (X(W / 2), H)), line((X(W / 2), H), (X(W / 2 - 230), H - 210)),
                  line((X(W / 2 - 240), Hh), (X(W / 2 + 240), Hh))]
    elif d == "2":
        paths += [arc(X(W / 2), H * 0.70, W / 2 - T, H * 0.30 - Hh, 165, -35) + [(X(T), Hh), (X(W), Hh)]]
    elif d == "3":
        paths += [arc(X(W / 2), H * 0.76, W * 0.42, H * 0.24 - Hh, 150, -90),
                  arc(X(W / 2 - 20), H * 0.27, W / 2 - T, H * 0.27 - Hh, 90, -150)]
    elif d == "4":
        top = H - Hh  # (its apex's mitre no higher than the other figures' tops)
        paths += [[(X(W * 0.70), top), (X(T * 0.4), H * 0.30), (X(W), H * 0.30)], line((X(W * 0.70), top), (X(W * 0.70), 0))]
    elif d == "5":
        paths += [line((X(W * 0.25), H - Hh), (X(W * 0.92), H - Hh)),
                  line((X(W * 0.25), H - Hh), (X(W * 0.20), H * 0.56)),
                  [(X(W * 0.20), H * 0.56)] + arc(X(W / 2 - 20), H * 0.30, W / 2 - T, H * 0.30 - Hh, 125, -150)]
    elif d == "6":
        cs += ring(X(W / 2), H * 0.31, W / 2 - T, H * 0.31 - Hh)
        paths.append(bez((X(T), H * 0.33), (X(T), H * 0.85), (X(W * 0.45), H - Hh), (X(W * 0.88), H * 0.93)))
    elif d == "7":
        paths += [[(X(W * 0.05), H - Hh), (X(W), H - Hh), (X(W * 0.38), 0)]]
    elif d == "8":
        cs += ring(X(W / 2), H * 0.76, W * 0.40, H * 0.24 - Hh)
        cs += ring(X(W / 2), H * 0.27, W / 2 - T, H * 0.27 - Hh)
    elif d == "9":
        cs += ring(X(W / 2), H * 0.69, W / 2 - T, H * 0.31 - Hh)
        paths.append(bez((X(W - T), H * 0.67), (X(W - T), H * 0.15), (X(W * 0.55), Hh), (X(W * 0.12), H * 0.07)))
    for p in paths:
        cs += stroke(p, stem=FIG_STEM, hair=FIG_HAIR)
    return cs, adv


def draw_sign(c):
    """+ and -, with the figures' strokes: centred on the figures' middle."""
    cy = CAP * 0.45
    reach = SIGN if c == "+" else MINUS
    bar = FIG_HAIR * 1.4
    cs = stroke(line((80, cy), (80 + reach, cy)), stem=bar, hair=bar)
    if c == "+":
        cs += stroke(line((80 + reach / 2, cy - reach / 2), (80 + reach / 2, cy + reach / 2)), stem=FIG_STEM * 0.85,
                     hair=FIG_STEM * 0.85)
    return cs, int(reach + 160)


def letter_contours(font, name):
    """Marcellus's letter, offset, with wedge serifs and spurs by rule."""
    pen = Flatten(font.getGlyphSet())
    font.getGlyphSet()[name].draw(pen)
    src = [[(x * CONDENSE, y) for x, y in c] for c in pen.contours]  # condensed before the offset: stems keep weight
    src = [clockwise(dedupe(c)) if area(c) < 0 else dedupe(c) for c in src]  # (holes stay as they wind)
    out = []
    for c in src:
        out.append(offset(c, WEIGHT))
    allpts = [p for c in src for p in c]
    if not allpts:
        return out
    xmin, xmax = min(p[0] for p in allpts), max(p[0] for p in allpts)
    ymin, ymax = min(p[1] for p in allpts), max(p[1] for p in allpts)
    extra = []
    # wedge serifs: square stem corners on the baseline and the cap line
    for c in src:
        n = len(c)
        for i in range(n):
            p = c[i]
            for line_y, up in ((0, SERIF_RISE), (CAP, -SERIF_RISE)):
                if abs(p[1] - line_y) > 4:
                    continue
                for j in (i - 1, (i + 1) % n):
                    # a stem side: the contour going straight up (or down) from the corner on this side, along the
                    # line on the other; the wedge reaches out along the line, away from the stem
                    far = c[(i + (j - i) * 4) % n]
                    dx, dy = far[0] - p[0], far[1] - p[1]
                    if abs(dy) > 50 and abs(dx) < 0.18 * abs(dy) and (dy > 0) == (up > 0):
                        other = c[(2 * i - j) % n]
                        out_x = SERIF_LEN if other[0] < p[0] else -SERIF_LEN
                        extra.append(wedge((p[0] - math.copysign(WEIGHT, out_x), p[1]), out_x + math.copysign(WEIGHT, out_x), up))
    char = chr({v: k for k, v in font.getBestCmap().items()}.get(name, 32))
    # overshoots: sharp vertices at the letter's top or bottom
    for c in src:
        n = len(c)
        arm = 5
        if n < 2 * arm + 1:
            continue
        for i in range(n):
            p, a, b = c[i], c[i - arm], c[(i + arm) % n]
            v1, v2 = (a[0] - p[0], a[1] - p[1]), (b[0] - p[0], b[1] - p[1])
            l1, l2 = math.hypot(*v1), math.hypot(*v2)
            if l1 < 30 or l2 < 30:
                continue
            ang = math.degrees(math.acos(max(-1, min(1, (v1[0] * v2[0] + v1[1] * v2[1]) / (l1 * l2)))))
            if ang > VERTEX_ANGLE:
                continue
            if abs(v1[1]) < 0.5 * l1 or abs(v2[1]) < 0.5 * l2:  # (a vee or an apex, both sides steep: not a serif's corner)
                continue
            if p[1] >= ymax - 40 and a[1] < p[1] and b[1] < p[1]:
                extra.append(("spur", p, +1, ang))
            elif p[1] <= ymin + 40 and a[1] > p[1] and b[1] > p[1]:
                extra.append(("spur", p, -1, ang))
    spurs = [e for e in extra if isinstance(e, tuple) and e[0] == "spur"]
    others = [e for e in extra if not (isinstance(e, tuple) and e[0] == "spur")]
    # one per vertex: the sharpest within 120 units
    spurs.sort(key=lambda e: (e[3], e[1][0], e[1][1]))
    kept = []
    for s in spurs:
        if all(math.dist(s[1], k[1]) > 120 for k in kept):
            kept.append(s)
    for _, p, d, _a in kept:
        o = overshoot(out, (p[0], p[1] + d * WEIGHT), d)
        if o:
            others.append(o)
    if char in TERMINAL_HOOK + TERMINAL_SWELL:  # the top terminal: the outer edge of the top arm's end, at the right
        up = [p for p in allpts if p[1] > 0.6 * CAP and p[0] > xmax - 0.35 * (xmax - xmin)]
        if up:
            xr = max(p[0] for p in up)
            face = [p for p in up if p[0] > xr - TERMINAL_FACE]  # (the terminal's face: its points at the far right)
            low = min(face, key=lambda p: (p[1], -p[0]))
            top = max(face, key=lambda p: (p[1], p[0]))
            ends = (top[0] + WEIGHT, top[1] + WEIGHT), (low[0] + WEIGHT, low[1])
            others.append(hook(*ends) if char in TERMINAL_HOOK else swell(*ends))
    return out + others


def build(out_dir):
    font = TTFont(SRC, recalcTimestamp=False, recalcBBoxes=True)
    cmap = font.getBestCmap()
    glyf, hmtx = font["glyf"], font["hmtx"]
    names = {cmap[ord(c)]: c for c in KEEP if ord(c) in cmap}
    for gname in sorted(names):
        c = names[gname]
        adv, lsb = hmtx[gname]
        if c == " ":
            hmtx[gname] = (int(round(adv * 0.8)), 0)
            continue
        if c == "A":
            contours, adv = draw_A()
        elif c == "R":
            contours, adv = draw_R()
        elif c.isdigit():
            contours, adv = draw_figure(c)
        elif c in "+-":
            contours, adv = draw_sign(c)
        else:
            contours = letter_contours(font, gname)
        contours = [simplify(dedupe([(round(x, 2), round(y, 2)) for x, y in k])) for k in contours]
        contours = [k for k in contours if len(k) >= 3]
        pts = [p for k in contours for p in k]
        xmin, xmax = min(p[0] for p in pts), max(p[0] for p in pts)
        # tight spacing: the side bearings scaled (figures keep their tabular advance)
        if c.isdigit():
            shift, new_adv = 0, adv
        else:
            l, r = (60, 60) if c in "AR+-" else (max(lsb, 0), max(adv - xmax, 0))
            shift = l * SPACING - xmin
            new_adv = (xmax - xmin) + (l + r) * SPACING
        pen = TTGlyphPen(None)
        for k in contours:
            pen.moveTo((int(round(k[0][0] + shift)), int(round(k[0][1]))))
            for x, y in k[1:]:
                pen.lineTo((int(round(x + shift)), int(round(y))))
            pen.closePath()
        g = pen.glyph()
        glyf[gname] = g
        g.recalcBounds(glyf)
        hmtx[gname] = (int(round(new_adv)), int(g.xMin) if g.numberOfContours else 0)
    # only what we drew: every other character leaves the cmap (it would be the reserved-name font's)
    keep = set(names) | {".notdef"}
    for t in font["cmap"].tables:
        t.cmap = {k: v for k, v in t.cmap.items() if v in keep}
    for gname in font.getGlyphOrder():
        if gname not in keep and gname in glyf:
            glyf[gname] = TTGlyphPen(None).glyph()
            hmtx[gname] = (0, 0)
    for tag in ("fpgm", "prep", "cvt ", "hdmx", "LTSH", "VDMX", "GSUB"):
        if tag in font:
            del font[tag]
    font["head"].created = font["head"].modified = 3881952000  # 2027-01-04 (fixed: the build is reproducible)
    orig = font["name"].getDebugName(0) or ""
    name = font["name"]
    for rec in list(name.names):
        if rec.nameID not in (0, 13, 14):
            name.removeNames(nameID=rec.nameID)
    copyright_ = orig + " Rood Inscription: modifications (heavier outlines, wedge serifs, flared overshoots and hooks, condensed, new A, R and figures, spacing) copyright the rood-boi contributors, 2026."
    for nid, text in ((0, copyright_), (1, FAMILY), (2, "Regular"), (3, "rood-boi: Rood Inscription Regular"),
                      (4, FAMILY + " Regular"), (5, "Version 1.000; rood-boi"), (6, "RoodInscription-Regular")):
        name.setName(text, nid, 3, 1, 0x409)
        name.setName(text, nid, 1, 0, 0)
    out_dir.mkdir(parents=True, exist_ok=True)
    font.save(out_dir / "RoodInscription-Regular.ttf")
    ofl = (SRC.parent / "OFL.txt").read_text(encoding="utf-8")
    (out_dir / "OFL.txt").write_text(
        "Rood Inscription is a Modified Version of Marcellus (Reserved Font Name \"Marcellus\"), made by\n"
        "pc/tools/rood_inscription_font.py; copyright for the modifications: the rood-boi contributors, 2026.\n\n" + ofl,
        encoding="utf-8")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", type=pathlib.Path, default=OUT)
    build(ap.parse_args().out)


if __name__ == "__main__":
    main()
