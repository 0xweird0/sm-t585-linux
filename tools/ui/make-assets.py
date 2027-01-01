#!/usr/bin/env python3
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
"""Makes the files that ui.h needs. Needs Pillow and the DejaVu Sans Mono font.

  fonts.bin                       built into bootmenu and rescueterm
  ../../initramfs/etc/wallpaper   wallpaper.png, or another picture:
                                  make-assets.py my-picture.jpg

Only a picture for your own tablet, to copy to /data/linux/wallpaper:
  make-assets.py my-picture.jpg wallpaper
"""
import os, struct, sys
from PIL import Image, ImageDraw, ImageFont, ImageOps

here = os.path.dirname(os.path.abspath(__file__))
DJV = '/usr/share/fonts/truetype/dejavu/DejaVuSansMono%s.ttf'
FONTS = [(15, ''), (16, ''), (18, ''), (18, '-Bold'), (20, '')]
CHARS = '\u2191\u2193\u2190\u2192\u00d7' + ''.join(map(chr, range(32, 127)))


def fonts():
    out = bytearray()
    for w, style in FONTS:
        h = w * 2
        size = w / 0.60205
        f = ImageFont.truetype(DJV % style, size)
        base = round(h * .75)
        for ch in CHARS:
            im = Image.new('L', (w, h))
            ImageDraw.Draw(im).text((0, base), ch, 255, font=f, anchor='ls')
            px = [(v + 8) // 17 for v in im.tobytes()]
            for y in range(h):
                row = px[y * w:(y + 1) * w] + [0] * (w & 1)
                out += bytes(row[i] << 4 | row[i + 1] for i in range(0, len(row), 2))
    return bytes(out)


def plane(im, step):
    """Each value as the difference to its neighbours: gzip likes that."""
    w, h = im.size
    q = [round(v / step) for v in im.tobytes()]
    out = bytearray()
    for y in range(h):
        for x in range(w):
            left = q[y * w + x - 1] if x else (q[(y - 1) * w] if y else 0)
            up = q[(y - 1) * w + x] if y else left
            out.append((q[y * w + x] - (left + up) // 2) & 255)
    return bytes(out)


def wallpaper(path, w=1200, h=1920, step=2):
    im = ImageOps.fit(Image.open(path).convert('RGB'), (w, h), Image.LANCZOS)
    y, cb, cr = im.convert('YCbCr').split()
    small = (w // 8, h // 8)
    return (b'T585WP1\0' + struct.pack('<HHHH', w, h, step, 0) + plane(y, step) +
            plane(cb.resize(small, Image.BOX), 1) + plane(cr.resize(small, Image.BOX), 1))


if __name__ == '__main__':
    if len(sys.argv) > 2:
        open(sys.argv[2], 'wb').write(wallpaper(sys.argv[1]))
        sys.exit()
    open(here + '/fonts.bin', 'wb').write(fonts())
    src = sys.argv[1] if len(sys.argv) > 1 else here + '/wallpaper.png'
    open(here + '/../../initramfs/etc/wallpaper', 'wb').write(wallpaper(src))
