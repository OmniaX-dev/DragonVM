#!/usr/bin/env python3
# blazedemo's icon (48 x 48), drawn 4 times as large and made smaller: a rounded square from blue to
# violet with a little window (its traffic lights) and the demo's orange ball. Then, from the repository:
#     python3 extra/ds/user_programs/blazedemo/app/make-icon.py /tmp/blazedemo.png
#     bin/dtools image /tmp/blazedemo.png extra/ds/user_programs/blazedemo/app/blazedemo.qoi
import sys
from PIL import Image, ImageDraw

K = 4
S = 48 * K
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
# The background: a vertical gradient, then cut to a rounded square.
grad = Image.new("RGBA", (S, S))
top, bottom = (61, 123, 253), (142, 92, 246)
for y in range(S):
    t = y / (S - 1)
    c = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,)
    ImageDraw.Draw(grad).line([(0, y), (S, y)], fill=c)
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([2 * K, 2 * K, S - 2 * K - 1, S - 2 * K - 1], radius=11 * K, fill=255)
img.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(img)
# The window.
wx0, wy0, wx1, wy1 = 10 * K, 13 * K, 38 * K, 36 * K
d.rounded_rectangle([wx0, wy0, wx1, wy1], radius=3 * K, fill=(30, 30, 34, 255))
d.rounded_rectangle([wx0, wy0, wx1, wy0 + 6 * K], radius=3 * K, fill=(52, 52, 58, 255))
d.rectangle([wx0, wy0 + 3 * K, wx1, wy0 + 6 * K], fill=(52, 52, 58, 255))
for i, c in enumerate([(255, 95, 87), (254, 188, 46), (40, 200, 64)]):
    cx = wx0 + 4 * K + i * 4 * K
    d.ellipse([cx - K, wy0 + 2 * K, cx + K, wy0 + 4 * K], fill=c + (255,))
# The ball.
d.ellipse([25 * K, 23 * K, 33 * K, 31 * K], fill=(255, 120, 60, 255))
img.resize((48, 48), Image.LANCZOS).save(sys.argv[1] if len(sys.argv) > 1 else "blazedemo.png")
