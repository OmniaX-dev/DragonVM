#!/usr/bin/env python3
# Phoenix Neo's icon (48 x 48), drawn 4 times as large and made smaller: a dark rounded square, a flame in
# orange and yellow, and "</>" in front of it. Then, from the repository:
#     python3 extra/ds/user_programs/phoenix-neo/app/make-icon.py /tmp/phoenix-neo.png
#     bin/dtools image /tmp/phoenix-neo.png extra/ds/user_programs/phoenix-neo/app/phoenix-neo.qoi
import sys, math
from PIL import Image, ImageDraw

K = 4
S = 48 * K
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
grad = Image.new("RGBA", (S, S))
top, bottom = (58, 40, 52), (22, 18, 26)
for y in range(S):
    t = y / (S - 1)
    c = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,)
    ImageDraw.Draw(grad).line([(0, y), (S, y)], fill=c)
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([2 * K, 2 * K, S - 2 * K - 1, S - 2 * K - 1], radius=11 * K, fill=255)
img.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(img)
d.rounded_rectangle([2 * K, 2 * K, S - 2 * K - 1, S - 2 * K - 1], radius=11 * K, outline=(110, 84, 96, 255), width=K)

# A flame: a drop whose tip leans, as points around (cx, cy).
def flame(cx, cy, w, h, lean):
    pts = []
    for i in range(60):
        a = i / 60 * 2 * math.pi
        x = math.sin(a)
        y = -math.cos(a)
        if y < 0:                                   # the upper half narrows to the tip
            k = (1 + y) ** 1.6
            px = cx + x * w * k + lean * (-y) * h * 0.25
            py = cy + y * h
        else:
            px = cx + x * w
            py = cy + y * w * 0.9
        pts.append((px * K, py * K))
    return pts

d.polygon(flame(24, 25, 11, 17, 0.35), fill=(236, 92, 40, 255))
d.polygon(flame(24.5, 27, 7, 11, 0.25), fill=(250, 170, 50, 255))
d.polygon(flame(25, 29, 3.5, 6, 0.15), fill=(255, 232, 140, 255))
# "</>"
ink = (255, 255, 255, 235)
w = int(2.2 * K)
d.line([(17 * K, 34 * K), (13 * K, 38 * K), (17 * K, 42 * K)], fill=ink, width=w, joint="curve")
d.line([(31 * K, 34 * K), (35 * K, 38 * K), (31 * K, 42 * K)], fill=ink, width=w, joint="curve")
d.line([(26 * K, 33 * K), (22 * K, 43 * K)], fill=ink, width=w)
img.resize((48, 48), Image.LANCZOS).save(sys.argv[1] if len(sys.argv) > 1 else "phoenix-neo.png")
