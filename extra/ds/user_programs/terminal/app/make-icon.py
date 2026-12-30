#!/usr/bin/env python3
# The terminal's icon (48 x 48), drawn 4 times as large and made smaller: a dark rounded square with a
# lighter top edge, a green prompt ">" and the cursor "_". Then, from the repository:
#     python3 extra/ds/user_programs/terminal/app/make-icon.py /tmp/terminal.png
#     bin/dtools image /tmp/terminal.png extra/ds/user_programs/terminal/app/terminal.qoi
import sys
from PIL import Image, ImageDraw

K = 4
S = 48 * K
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
grad = Image.new("RGBA", (S, S))
top, bottom = (64, 66, 76), (24, 25, 30)
for y in range(S):
    t = y / (S - 1)
    c = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,)
    ImageDraw.Draw(grad).line([(0, y), (S, y)], fill=c)
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([2 * K, 2 * K, S - 2 * K - 1, S - 2 * K - 1], radius=11 * K, fill=255)
img.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(img)
# A thin light border.
d.rounded_rectangle([2 * K, 2 * K, S - 2 * K - 1, S - 2 * K - 1], radius=11 * K, outline=(96, 98, 110, 255), width=K)
# The prompt: ">" and "_".
green = (80, 220, 120, 255)
d.line([(13 * K, 17 * K), (21 * K, 24 * K), (13 * K, 31 * K)], fill=green, width=3 * K, joint="curve")
d.line([(24 * K, 31 * K), (35 * K, 31 * K)], fill=(220, 222, 230, 255), width=3 * K)
img.resize((48, 48), Image.LANCZOS).save(sys.argv[1] if len(sys.argv) > 1 else "terminal.png")
