#!/usr/bin/env python3
# guidemo's icon (48 x 48), drawn 4 times as large and made smaller: a rounded square from teal to
# blue with a little window of widgets (a check box, a slider, a button). Then, from the repository:
#     python3 extra/ds/user_programs/guidemo/scripts/icon.py /tmp/guidemo.png
#     bin/dtools image /tmp/guidemo.png extra/ds/user_programs/guidemo/app/guidemo.qoi
import sys
from PIL import Image, ImageDraw

K = 4
S = 48 * K
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
grad = Image.new("RGBA", (S, S))
top, bottom = (31, 163, 122), (61, 123, 253)
for y in range(S):
    t = y / (S - 1)
    c = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,)
    ImageDraw.Draw(grad).line([(0, y), (S, y)], fill=c)
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([2 * K, 2 * K, S - 2 * K - 1, S - 2 * K - 1], radius=11 * K, fill=255)
img.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(img)
# The window.
wx0, wy0, wx1, wy1 = 9 * K, 11 * K, 39 * K, 37 * K
d.rounded_rectangle([wx0, wy0, wx1, wy1], radius=3 * K, fill=(30, 30, 34, 255))
# A check box, checked, and its line of text.
d.rounded_rectangle([12 * K, 15 * K, 17 * K, 20 * K], radius=K, fill=(61, 123, 253, 255))
d.line([(13 * K, 17 * K + K // 2), (14 * K + K // 2, 19 * K), (16 * K + K // 2, 16 * K)], fill=(255, 255, 255, 255), width=K)
d.rounded_rectangle([19 * K, 16 * K + K // 2, 33 * K, 18 * K + K // 2], radius=K, fill=(110, 110, 118, 255))
# A slider.
d.rounded_rectangle([12 * K, 24 * K, 36 * K, 25 * K], radius=K // 2, fill=(70, 70, 78, 255))
d.rounded_rectangle([12 * K, 24 * K, 25 * K, 25 * K], radius=K // 2, fill=(61, 123, 253, 255))
d.ellipse([23 * K, 22 * K + K // 2, 27 * K, 26 * K + K // 2], fill=(230, 230, 236, 255))
# A button.
d.rounded_rectangle([24 * K, 29 * K, 36 * K, 34 * K], radius=2 * K, fill=(61, 123, 253, 255))
d.rounded_rectangle([27 * K, 31 * K, 33 * K, 32 * K], radius=K // 2, fill=(255, 255, 255, 255))
img.resize((48, 48), Image.LANCZOS).save(sys.argv[1] if len(sys.argv) > 1 else "guidemo.png")
