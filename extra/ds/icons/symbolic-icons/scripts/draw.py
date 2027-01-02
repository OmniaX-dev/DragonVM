#!/usr/bin/env python3
# The symbolic icons: small one-color pictures for buttons, toolbars, menus and title bars. Each is drawn
# on a grid of 24 x 24 units with round-ended strokes (2 units wide at 24 pixels, 1.5 pixels at 16), in
# white: only the alpha matters, libgui and Blaze color them with the theme's text. Written as QOI, 16 x 16
# in icons/16 and 24 x 24 in icons/24. From the repository:
#     python3 extra/ds/icons/symbolic-icons/scripts/draw.py              (writes icons/16, icons/24)
#     python3 extra/ds/icons/symbolic-icons/scripts/draw.py sheet.png    (and a sheet of them all, to look at)
import math, os, sys
import numpy as np

SS = 4                          # samples a pixel, across and down
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "icons")


class Icon:
    """Shapes in the 24-unit grid: strokes (round ends and joints) and fills."""

    def __init__(self):
        self.strokes = []       # ("seg", a, b) and ("arc", cx, cy, r, a0, a1)
        self.fills = []         # ("circle", cx, cy, r), ("poly", points), ("rrect", x, y, w, h, r)

    # ---- strokes ----
    def line(self, *pts, closed=False):
        pts = list(pts)
        if closed:
            pts.append(pts[0])
        for a, b in zip(pts, pts[1:]):
            self.strokes.append(("seg", a, b))
        return self

    def rect(self, x, y, w, h, r=2.0):
        # a rounded rectangle's outline: four sides and four quarter arcs
        self.line((x + r, y), (x + w - r, y))
        self.line((x + w, y + r), (x + w, y + h - r))
        self.line((x + w - r, y + h), (x + r, y + h))
        self.line((x, y + h - r), (x, y + r))
        if r > 0:
            self.arc(x + w - r, y + r, r, 270, 360)
            self.arc(x + w - r, y + h - r, r, 0, 90)
            self.arc(x + r, y + h - r, r, 90, 180)
            self.arc(x + r, y + r, r, 180, 270)
        return self

    def circle(self, cx, cy, r):
        return self.arc(cx, cy, r, 0, 360)

    def arc(self, cx, cy, r, a0, a1):
        # degrees, clockwise on the screen (0: right, 90: down), from a0 to a1 (a1 > a0)
        self.strokes.append(("arc", cx, cy, r, a0, a1))
        return self

    def arrow_head(self, tip, angle, size=4.0, spread=45):
        # two strokes back from tip, around the direction angle (degrees) it points to
        for s in (-spread, spread):
            a = math.radians(angle + 180 + s)
            self.line(tip, (tip[0] + size * math.cos(a), tip[1] + size * math.sin(a)))
        return self

    # ---- fills ----
    def dot(self, cx, cy, r=1.3):
        self.fills.append(("circle", cx, cy, r))
        return self

    def poly(self, *pts):
        self.fills.append(("poly", list(pts)))
        return self

    def box(self, x, y, w, h, r=1.0):
        self.fills.append(("rrect", x, y, w, h, r))
        return self

    # ---- drawing ----
    def render(self, size):
        scale = size / 24.0
        half = (2.0 if size >= 24 else 1.5) / 2 / scale          # half a stroke, in units
        n = size * SS
        c = (np.arange(n) + 0.5) / SS / scale                      # the samples' centers, in units
        X, Y = np.meshgrid(c, c)
        d = np.full(X.shape, 1e9)
        for s in self.strokes:
            if s[0] == "seg":
                d = np.minimum(d, seg_dist(X, Y, s[1], s[2]))
            else:
                d = np.minimum(d, arc_dist(X, Y, *s[1:]))
        inside = d <= half
        for f in self.fills:
            if f[0] == "circle":
                inside |= (X - f[1]) ** 2 + (Y - f[2]) ** 2 <= f[3] ** 2
            elif f[0] == "rrect":
                inside |= rrect_inside(X, Y, *f[1:])
            else:
                inside |= poly_inside(X, Y, f[1])
        a = inside.reshape(size, SS, size, SS).mean(axis=(1, 3))
        return np.clip(np.round(a * 255), 0, 255).astype(np.uint8)


def seg_dist(X, Y, a, b):
    ax, ay = a
    bx, by = b
    dx, dy = bx - ax, by - ay
    l2 = dx * dx + dy * dy
    if l2 == 0:
        return np.hypot(X - ax, Y - ay)
    t = np.clip(((X - ax) * dx + (Y - ay) * dy) / l2, 0, 1)
    return np.hypot(X - (ax + t * dx), Y - (ay + t * dy))


def arc_dist(X, Y, cx, cy, r, a0, a1):
    ang = np.degrees(np.arctan2(Y - cy, X - cx)) % 360
    span = a1 - a0
    on = ((ang - a0) % 360) <= span if span < 360 else np.ones(X.shape, bool)
    ring = np.abs(np.hypot(X - cx, Y - cy) - r)
    p0 = (cx + r * math.cos(math.radians(a0)), cy + r * math.sin(math.radians(a0)))
    p1 = (cx + r * math.cos(math.radians(a1)), cy + r * math.sin(math.radians(a1)))
    ends = np.minimum(np.hypot(X - p0[0], Y - p0[1]), np.hypot(X - p1[0], Y - p1[1]))
    return np.where(on, ring, ends)


def rrect_inside(X, Y, x, y, w, h, r):
    qx = np.abs(X - (x + w / 2)) - (w / 2 - r)
    qy = np.abs(Y - (y + h / 2)) - (h / 2 - r)
    return np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) <= r


def poly_inside(X, Y, pts):
    inside = np.zeros(X.shape, bool)
    j = len(pts) - 1
    for i in range(len(pts)):
        xi, yi = pts[i]
        xj, yj = pts[j]
        cross = ((yi > Y) != (yj > Y)) & (X < (xj - xi) * (Y - yi) / ((yj - yi) if yj != yi else 1e-9) + xi)
        inside ^= cross
        j = i
    return inside


def qoi(width, height, rgba):
    """QOI bytes of straight RGBA pixels (a list of 4-tuples)."""
    out = bytearray(b"qoif" + width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes([4, 0]))
    index = [(0, 0, 0, 0)] * 64
    prev = (0, 0, 0, 255)
    run = 0
    for i, px in enumerate(rgba):
        if px == prev:
            run += 1
            if run == 62 or i == len(rgba) - 1:
                out.append(0xC0 | (run - 1))
                run = 0
            continue
        if run:
            out.append(0xC0 | (run - 1))
            run = 0
        h = (px[0] * 3 + px[1] * 5 + px[2] * 7 + px[3] * 11) % 64
        if index[h] == px:
            out.append(h)
        else:
            index[h] = px
            out.append(0xFF)
            out.extend(px)
        prev = px
    out.extend(b"\x00" * 7 + b"\x01")
    return bytes(out)


# ---- The icons ----
I = {}


def icon(*names):
    def put(f):
        ic = Icon()
        f(ic)
        for n in names:
            I[n] = ic
        return f
    return put


def page(ic, fold=True):
    ic.line((13, 3), (6, 3), (6, 21), (18, 21), (18, 8), (13, 3))
    if fold:
        ic.line((13, 3), (13, 8), (18, 8))


@icon("document-new")
def _(ic):
    page(ic)
    ic.line((12, 12), (12, 18)).line((9, 15), (15, 15))


@icon("text-x-generic")
def _(ic):
    page(ic)
    ic.line((9, 13), (15, 13)).line((9, 17), (15, 17))


@icon("document-open")
def _(ic):
    ic.line((3, 18), (3, 5), (9, 5), (11, 7), (18, 7), (18, 10))
    ic.line((3, 19), (6.5, 11), (21.5, 11), (18, 19), closed=True)


@icon("document-save")
def _(ic):
    ic.line((4, 4), (16, 4), (20, 8), (20, 20), (4, 20), closed=True)
    ic.line((8, 4), (8, 8.5), (15, 8.5), (15, 4))
    ic.line((7.5, 20), (7.5, 14), (16.5, 14), (16.5, 20))


@icon("document-print")
def _(ic):
    ic.line((7, 8), (7, 3), (17, 3), (17, 8))
    ic.line((7, 17), (4, 17), (3, 16), (3, 9), (4, 8), (20, 8), (21, 9), (21, 16), (20, 17), (17, 17))
    ic.line((7, 13), (17, 13), (17, 21), (7, 21), closed=True)


@icon("document-edit")
def _(ic):
    ic.line((4, 20), (4.6, 16.2), (15.8, 5), (19, 8.2), (7.8, 19.4), closed=True)
    ic.line((13.6, 7.2), (16.8, 10.4))


@icon("edit-undo")
def _(ic):
    ic.line((4, 9), (14.5, 9)).arc(14.5, 14.5, 5.5, 270, 450).line((14.5, 20), (10, 20))
    ic.arrow_head((4, 9), 180, 4.6)


@icon("edit-redo")
def _(ic):
    ic.line((20, 9), (9.5, 9)).arc(9.5, 14.5, 5.5, 90, 270).line((9.5, 20), (14, 20))
    ic.arrow_head((20, 9), 0, 4.6)


@icon("edit-cut")
def _(ic):
    ic.circle(6, 6, 3).circle(6, 18, 3)
    ic.line((20, 4), (8.3, 15.7)).line((14.5, 14.5), (20, 20)).line((8.3, 8.3), (12, 12))


@icon("edit-copy")
def _(ic):
    ic.rect(9, 9, 12, 12, 2)
    ic.line((5, 15), (4.6, 15), (3, 13.4), (3, 4.6), (4.6, 3), (13.4, 3), (15, 4.6), (15, 5))


@icon("edit-paste")
def _(ic):
    ic.line((9, 4), (6, 4), (5, 5), (5, 20), (6, 21), (18, 21), (19, 20), (19, 5), (18, 4), (15, 4))
    ic.rect(9, 2.5, 6, 3.5, 1)


@icon("edit-delete", "user-trash")
def _(ic):
    ic.line((3, 6), (21, 6)).line((9, 6), (9, 3.5), (15, 3.5), (15, 6))
    ic.line((5.5, 6), (6.5, 20), (7.5, 21), (16.5, 21), (17.5, 20), (18.5, 6))
    ic.line((10, 10.5), (10, 16.5)).line((14, 10.5), (14, 16.5))


@icon("edit-find", "system-search")
def _(ic):
    ic.circle(10.5, 10.5, 6.5).line((15.3, 15.3), (20.5, 20.5))


@icon("zoom-in")
def _(ic):
    ic.circle(10.5, 10.5, 6.5).line((15.3, 15.3), (20.5, 20.5))
    ic.line((10.5, 7.5), (10.5, 13.5)).line((7.5, 10.5), (13.5, 10.5))


@icon("zoom-out")
def _(ic):
    ic.circle(10.5, 10.5, 6.5).line((15.3, 15.3), (20.5, 20.5)).line((7.5, 10.5), (13.5, 10.5))


@icon("window-close", "edit-clear")
def _(ic):
    ic.line((6, 6), (18, 18)).line((18, 6), (6, 18))


@icon("list-add")
def _(ic):
    ic.line((12, 5), (12, 19)).line((5, 12), (19, 12))


@icon("list-remove")
def _(ic):
    ic.line((5, 12), (19, 12))


@icon("object-select")
def _(ic):
    ic.line((5, 12.5), (10, 17.5), (19.5, 7))


@icon("go-previous")
def _(ic):
    ic.line((19, 12), (5, 12)).line((11.5, 5.5), (5, 12), (11.5, 18.5))


@icon("go-next")
def _(ic):
    ic.line((5, 12), (19, 12)).line((12.5, 5.5), (19, 12), (12.5, 18.5))


@icon("go-up")
def _(ic):
    ic.line((12, 19), (12, 5)).line((5.5, 11.5), (12, 5), (18.5, 11.5))


@icon("go-down")
def _(ic):
    ic.line((12, 5), (12, 19)).line((5.5, 12.5), (12, 19), (18.5, 12.5))


@icon("pan-down")
def _(ic):
    ic.line((6, 9), (12, 15), (18, 9))


@icon("pan-up")
def _(ic):
    ic.line((6, 15), (12, 9), (18, 15))


@icon("pan-start")
def _(ic):
    ic.line((15, 6), (9, 12), (15, 18))


@icon("pan-end")
def _(ic):
    ic.line((9, 6), (15, 12), (9, 18))


@icon("go-home")
def _(ic):
    ic.line((3, 11), (12, 3.5), (21, 11))
    ic.line((5.5, 9), (5.5, 20), (6.5, 21), (17.5, 21), (18.5, 20), (18.5, 9))
    ic.line((10, 21), (10, 15), (14, 15), (14, 21))


@icon("view-refresh")
def _(ic):
    ic.arc(12, 12, 8, 20, 290)
    a = math.radians(290)
    ic.arrow_head((12 + 8 * math.cos(a), 12 + 8 * math.sin(a)), 20, 4.5)


@icon("preferences-system")
def _(ic):
    for y, x in ((6, 14), (12, 8), (18, 16)):
        ic.circle(x, y, 2.2)
        ic.line((3.5, y), (x - 2.2, y)).line((x + 2.2, y), (20.5, y))


@icon("help-about", "dialog-information")
def _(ic):
    ic.circle(12, 12, 9).line((12, 11), (12, 16.5)).dot(12, 7.6, 1.35)


@icon("help-contents")
def _(ic):
    ic.circle(12, 12, 9)
    ic.arc(12, 9.8, 2.8, 180, 400)
    a = math.radians(40)
    ic.line((12 + 2.8 * math.cos(a), 9.8 + 2.8 * math.sin(a)), (12, 13.6))
    ic.dot(12, 16.8, 1.35)


@icon("dialog-warning")
def _(ic):
    ic.line((12, 3.5), (21.5, 20), (2.5, 20), closed=True)
    ic.line((12, 9.5), (12, 13.8)).dot(12, 16.7, 1.35)


@icon("dialog-error")
def _(ic):
    ic.circle(12, 12, 9).line((9, 9), (15, 15)).line((15, 9), (9, 15))


@icon("open-menu")
def _(ic):
    ic.line((4, 6), (20, 6)).line((4, 12), (20, 12)).line((4, 18), (20, 18))


@icon("view-more")
def _(ic):
    ic.dot(12, 5, 1.8).dot(12, 12, 1.8).dot(12, 19, 1.8)


@icon("view-more-horizontal")
def _(ic):
    ic.dot(5, 12, 1.8).dot(12, 12, 1.8).dot(19, 12, 1.8)


@icon("view-grid")
def _(ic):
    for x, y in ((3.5, 3.5), (13.5, 3.5), (3.5, 13.5), (13.5, 13.5)):
        ic.rect(x, y, 7, 7, 1.5)


@icon("view-list")
def _(ic):
    for y in (6, 12, 18):
        ic.dot(4.5, y, 1.5).line((9, y), (20, y))


@icon("view-fullscreen")
def _(ic):
    ic.line((4, 9), (4, 4), (9, 4)).line((15, 4), (20, 4), (20, 9))
    ic.line((20, 15), (20, 20), (15, 20)).line((9, 20), (4, 20), (4, 15))


@icon("folder")
def _(ic):
    ic.line((3, 19), (3, 5), (9, 5), (11, 7), (21, 7), (21, 19), closed=True)


@icon("folder-new")
def _(ic):
    ic.line((3, 19), (3, 5), (9, 5), (11, 7), (21, 7), (21, 19), closed=True)
    ic.line((12, 10.5), (12, 16)).line((9.25, 13.25), (14.75, 13.25))


@icon("media-playback-start")
def _(ic):
    ic.line((7, 4.5), (19, 12), (7, 19.5), closed=True)


@icon("media-playback-pause")
def _(ic):
    ic.rect(6, 4.5, 4, 15, 1).rect(14, 4.5, 4, 15, 1)


@icon("media-playback-stop")
def _(ic):
    ic.rect(5, 5, 14, 14, 2)


@icon("starred")
def _(ic):
    pts = []
    for k in range(10):
        r = 9.5 if k % 2 == 0 else 4.2
        a = math.radians(-90 + k * 36)
        pts.append((12 + r * math.cos(a), 12.8 + r * math.sin(a)))
    ic.line(*pts, closed=True)


@icon("bookmark-new")
def _(ic):
    ic.line((6, 3), (18, 3), (18, 21), (12, 16.5), (6, 21), closed=True)


@icon("mail-message")
def _(ic):
    ic.rect(3, 5, 18, 14, 2).line((3.5, 7), (12, 13), (20.5, 7))


@icon("emblem-shared")
def _(ic):
    ic.circle(18, 5, 2.7).circle(6, 12, 2.7).circle(18, 19, 2.7)
    ic.line((8.4, 10.7), (15.6, 6.3)).line((8.4, 13.3), (15.6, 17.7))


@icon("avatar-default")
def _(ic):
    ic.circle(12, 8, 4).arc(12, 21, 8, 180, 360)


@icon("system-lock-screen")
def _(ic):
    ic.rect(5, 11, 14, 10, 2).arc(12, 7, 4, 180, 360).line((8, 7), (8, 11)).line((16, 7), (16, 11))


@icon("preferences-desktop-theme")
def _(ic):
    ic.circle(12, 12, 9)
    ic.poly(*[(12 + 9 * math.cos(math.radians(a)), 12 + 9 * math.sin(math.radians(a))) for a in range(90, 271, 6)])


@icon("utilities-terminal")
def _(ic):
    ic.rect(3, 4, 18, 16, 2).line((7, 9), (10, 12), (7, 15)).line((12.5, 15), (17, 15))


@icon("computer")
def _(ic):
    ic.rect(3, 4, 18, 12, 2).line((12, 16), (12, 20)).line((8, 20), (16, 20))


@icon("image-x-generic")
def _(ic):
    ic.rect(3, 3, 18, 18, 2).circle(9, 9, 1.8).line((20.5, 15), (16, 10.5), (5, 20.5))


@icon("system-shutdown")
def _(ic):
    ic.arc(12, 13, 8, 305, 595).line((12, 3), (12, 11.5))


@icon("x-office-calendar")
def _(ic):
    ic.rect(3, 5, 18, 16, 2).line((3, 10), (21, 10)).line((8, 3), (8, 7)).line((16, 3), (16, 7))


@icon("document-open-recent")
def _(ic):
    ic.circle(12, 12, 9).line((12, 7), (12, 12), (15.5, 14))


@icon("folder-download")
def _(ic):
    ic.line((12, 3.5), (12, 15)).line((7, 10), (12, 15), (17, 10)).line((4, 16), (4, 20), (20, 20), (20, 16))


@icon("send-to")
def _(ic):
    ic.line((12, 15), (12, 3.5)).line((7, 8.5), (12, 3.5), (17, 8.5)).line((4, 16), (4, 20), (20, 20), (20, 16))


@icon("view-filter")
def _(ic):
    ic.line((3, 4), (21, 4), (14, 12.5), (14, 19.5), (10, 17.5), (10, 12.5), closed=True)


@icon("insert-link")
def _(ic):
    # two links of a chain, from the bottom left to the top right
    def stadium(cx, cy, half, r, ang):
        u = (math.cos(math.radians(ang)), math.sin(math.radians(ang)))
        n = (-u[1], u[0])
        e1 = (cx - half * u[0], cy - half * u[1])
        e2 = (cx + half * u[0], cy + half * u[1])
        ic.line((e1[0] + r * n[0], e1[1] + r * n[1]), (e2[0] + r * n[0], e2[1] + r * n[1]))
        ic.line((e1[0] - r * n[0], e1[1] - r * n[1]), (e2[0] - r * n[0], e2[1] - r * n[1]))
        ic.arc(e2[0], e2[1], r, ang - 90 + 360, ang + 90 + 360)
        ic.arc(e1[0], e1[1], r, ang + 90 + 360, ang + 270 + 360)
    stadium(8.3, 15.7, 3, 3, -45)
    stadium(15.7, 8.3, 3, 3, -45)


# ---- A file manager's (libgui's Sidebar, PathBar, Unicorn) ----
@icon("view-list-details")
def _(ic):
    for y in (6, 12, 18):
        ic.line((3.5, y), (9, y)).line((12.5, y), (20.5, y))


@icon("user-home")
def _(ic):
    ic.line((3, 11.5), (12, 3.5), (21, 11.5))
    ic.line((5.5, 9.5), (5.5, 20), (18.5, 20), (18.5, 9.5))
    ic.line((10, 20), (10, 14.5), (14, 14.5), (14, 20))


@icon("user-desktop")
def _(ic):
    ic.rect(3, 3.5, 18, 17, 2).line((3, 16.5), (21, 16.5))
    ic.box(6, 6.5, 3, 3, 0.8).box(6, 11, 3, 3, 0.8)


@icon("folder-documents")
def _(ic):
    ic.line((3, 19), (3, 5), (9, 5), (11, 7), (21, 7), (21, 19), closed=True)
    ic.line((8, 12), (16, 12)).line((8, 15.5), (13.5, 15.5))


@icon("folder-remote")
def _(ic):
    ic.line((3, 14), (3, 4), (9, 4), (11, 6), (21, 6), (21, 14), closed=True)
    ic.line((12, 14), (12, 19)).line((4, 19), (20, 19)).dot(12, 19, 2)


@icon("drive-harddisk")
def _(ic):
    ic.rect(3, 7, 18, 10, 2).line((6.5, 12), (11, 12)).dot(17, 12, 1.4)


@icon("drive-removable-media")
def _(ic):
    ic.rect(7, 9, 10, 12, 2).line((9.5, 9), (9.5, 3.5), (14.5, 3.5), (14.5, 9))
    ic.line((11, 6), (11, 6.5)).line((13, 6), (13, 6.5))


@icon("media-eject")
def _(ic):
    ic.line((5, 14), (12, 6), (19, 14), closed=True).line((5, 18.5), (19, 18.5))


@icon("user-trash-full")
def _(ic):
    ic.line((3, 6), (21, 6)).line((9, 6), (9, 3.5), (15, 3.5), (15, 6))
    ic.line((5.5, 6), (6.5, 20), (7.5, 21), (16.5, 21), (17.5, 20), (18.5, 6))
    ic.box(8.5, 10, 7, 8.5, 1)


# ---- File types (/etc/filetypes' icons): a page with a mark of what it holds ----
@icon("file")
def _(ic):
    page(ic)


@icon("file-text")
def _(ic):
    page(ic)
    ic.line((9, 12), (15, 12)).line((9, 15), (15, 15)).line((9, 18), (13, 18))


@icon("file-code")
def _(ic):
    page(ic)
    ic.line((10.5, 11.5), (8.5, 14.5), (10.5, 17.5)).line((13.5, 11.5), (15.5, 14.5), (13.5, 17.5))


@icon("file-script")
def _(ic):
    page(ic)
    ic.line((9, 12), (11.5, 14.5), (9, 17)).line((12.5, 17.5), (15.5, 17.5))


@icon("file-program")
def _(ic):
    ic.rect(3, 5, 18, 15, 2).line((3, 9), (21, 9))
    ic.dot(5.8, 7, 0.9).dot(8.4, 7, 0.9)
    ic.line((8, 12.5), (10.5, 15), (8, 17.5)).line((12.5, 17.5), (16, 17.5))


@icon("file-man")
def _(ic):
    ic.line((12, 6.5), (12, 20)).line((12, 6.5), (7, 4.5), (3, 4.5), (3, 18), (7, 18), (12, 20))
    ic.line((12, 6.5), (17, 4.5), (21, 4.5), (21, 18), (17, 18), (12, 20))


@icon("file-settings")
def _(ic):
    page(ic)
    ic.circle(12, 15, 2.2)
    for a in range(0, 360, 60):
        r = math.radians(a)
        ic.line((12 + 3.3 * math.cos(r), 15 + 3.3 * math.sin(r)), (12 + 4.3 * math.cos(r), 15 + 4.3 * math.sin(r)))


@icon("file-image")
def _(ic):
    page(ic)
    ic.line((8.5, 19), (11, 15), (13, 17), (14.5, 15.5), (16, 17.5)).dot(10, 11.5, 1.1)


@icon("file-font")
def _(ic):
    page(ic)
    ic.line((9, 18), (12, 11), (15, 18)).line((10.3, 15.5), (13.7, 15.5))


@icon("file-library")
def _(ic):
    ic.rect(3.5, 4, 4.5, 16, 1).rect(9.75, 4, 4.5, 16, 1)
    ic.line((16.2, 5.2), (20.6, 4.2), (21.5, 19), (18.5, 19.7), closed=True)


@icon("file-package")
def _(ic):
    ic.line((12, 3), (20, 7), (20, 17), (12, 21), (4, 17), (4, 7), closed=True)
    ic.line((4, 7), (12, 11), (20, 7)).line((12, 11), (12, 21)).line((8, 5), (16, 9))


@icon("file-archive")
def _(ic):
    page(ic)
    for y in (4.5, 7.5, 10.5):
        ic.line((10.5, y), (12, y)).line((12, y + 1.5), (13.5, y + 1.5))
    ic.rect(10, 14, 4, 4.5, 1)


@icon("file-disk")
def _(ic):
    ic.rect(3, 5, 18, 14, 2).circle(12, 12, 4).dot(12, 12, 1).line((17.5, 16.5), (17.5, 16.6))


@icon("file-music")
def _(ic):
    page(ic)
    ic.line((13.5, 17), (13.5, 11), (16, 12)).circle(11.8, 17, 1.8)


def write_all():
    for size in (16, 24):
        folder = os.path.join(OUT, str(size))
        os.makedirs(folder, exist_ok=True)
        for name, ic in I.items():
            a = ic.render(size)
            px = [(255, 255, 255, int(v)) if v else (0, 0, 0, 0) for v in a.flatten()]
            with open(os.path.join(folder, name + ".qoi"), "wb") as f:
                f.write(qoi(size, size, px))


def sheet(path):
    from PIL import Image, ImageDraw
    names = sorted(I)
    cols = 8
    rows = (len(names) + cols - 1) // cols
    cw, ch = 150, 64
    img = Image.new("RGB", (cols * cw, rows * ch), (30, 30, 34))
    d = ImageDraw.Draw(img)
    for k, name in enumerate(names):
        x, y = (k % cols) * cw, (k // cols) * ch
        for size, ox in ((24, 8), (16, 40)):
            a = I[name].render(size)
            glyph = Image.new("RGB", (size, size), (235, 235, 238))
            img.paste(glyph, (x + ox, y + 8), Image.fromarray(a, "L"))
        big = I[name].render(24)
        glyph = Image.new("RGB", (48, 48), (235, 235, 238))
        img.paste(glyph, (x + 64, y + 6), Image.fromarray(big, "L").resize((48, 48), Image.NEAREST))
        d.text((x + 4, y + 52), name[:24], fill=(150, 150, 160))
    img.save(path)


if __name__ == "__main__":
    write_all()
    if len(sys.argv) > 1:
        sheet(sys.argv[1])
    print(len(I), "icons")
