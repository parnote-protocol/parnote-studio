#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = ["pillow"]
# ///
"""Build Parnote Studio's program icons from the official Par monogram.

  uv run tools/parnote_icons.py [--out assets] [--offsets]

The geometry is the Parnote "Par Monogram (Light)" mark of the
parnote-brand repository (logos/parnote-mark-light.svg), on its 64 unit
grid, drawn here exactly: the P of #1A1D1B and the two bars of #2F5D50 on
#F6F3EC. assets/parnote.png is the same mark at 4 pixels a unit on a
full tile with corners of 6 units. Every image is drawn 8 times larger
and reduced, so edges stay sharp at every size. From it:

- parnote.ico: the Windows icon (src/gui_win32.cpp), 32-bit BMPs of 16,
  20, 24, 32, 40, 48 and 64 pixels, then a 256-pixel PNG, in that order,
  as the .incbin slices there expect (rerun with --offsets to print
  them; they change whenever the images do);
- parnote.icns: Parnote Studio.app's icon, the mark on a rounded tile on
  Apple's grid (an 824-pixel tile in 1024), PNG images of 16 to 1024
  pixels. Written by Pillow, so it builds on any platform.
"""

import argparse
import io
import math
import struct

from PIL import Image, ImageDraw

BG = (0xF6, 0xF3, 0xEC, 255)
INK = (0x1A, 0x1D, 0x1B, 255)
GREEN = (0x2F, 0x5D, 0x50, 255)

BMPS = [16, 20, 24, 32, 40, 48, 64]
PNG = 256
ICNS = [16, 32, 64, 128, 256, 512, 1024]
SS = 8  # supersampling factor


def p_outline(steps=96):
    """The P: M11 11 H39 A14 14 0 0 1 53 25 H45 A6 6 0 0 0 39 19 H19 V53 H11 Z."""
    pts = [(11.0, 11.0), (39.0, 11.0)]
    # Outer arc, centre (39, 25), radius 14, from the top to the right
    for i in range(1, steps + 1):
        a = -math.pi/2 + (math.pi/2)*i/steps
        pts.append((39 + 14*math.cos(a), 25 + 14*math.sin(a)))
    pts.append((45.0, 25.0))
    # Inner arc, same centre, radius 6, from the right back to the top
    for i in range(1, steps + 1):
        a = -(math.pi/2)*i/steps
        pts.append((39 + 6*math.cos(a), 25 + 6*math.sin(a)))
    pts += [(19.0, 19.0), (19.0, 53.0), (11.0, 53.0)]
    return pts


BARS = [(25, 31, 53, 39), (25, 45, 53, 53)]


def render(n, inset=0.0, radius=6.0):
    """The mark at n pixels: its 64-unit tile inset by `inset` (a fraction
    of n) on each side, corners of `radius` units, transparent outside."""
    s = n*SS
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    t = inset*s
    u = (s - 2*t)/64
    d.rounded_rectangle((t, t, s - t, s - t), radius*u, fill=BG)
    d.polygon([(t + x*u, t + y*u) for x, y in p_outline()], fill=INK)
    for x0, y0, x1, y1 in BARS:
        d.rectangle((t + x0*u, t + y0*u, t + x1*u, t + y1*u), fill=GREEN)
    return im.resize((n, n), Image.LANCZOS)


def apple(n):
    """The mark on Apple's icon grid: an 824-pixel tile in 1024, its
    corners about 22.5% of the tile."""
    return render(n, inset=100/1024, radius=64*185/824)


def dib(im):
    """A 32-bit BMP icon image: header, bottom-up BGRA, then AND mask."""
    n = im.width
    hdr = struct.pack("<IiiHHIIiiII", 40, n, 2*n, 1, 32, 0, 0, 0, 0, 0, 0)
    px = im.tobytes("raw", "BGRA", 0, -1)
    stride = (n + 31)//32*4
    mask = bytearray()
    a = im.getchannel("A").transpose(Image.FLIP_TOP_BOTTOM).tobytes()
    for y in range(n):
        row = bytearray(stride)
        for x in range(n):
            if a[y*n + x] == 0:
                row[x//8] |= 0x80 >> (x % 8)
        mask += row
    return hdr + px + bytes(mask)


def png(im):
    b = io.BytesIO()
    im.save(b, "PNG", optimize=True)
    return b.getvalue()


def ico():
    images = [dib(render(n)) for n in BMPS] + [png(render(PNG))]
    sizes = BMPS + [PNG]
    out = struct.pack("<HHH", 0, 1, len(images))
    off = 6 + 16*len(images)
    for n, d in zip(sizes, images):
        out += struct.pack("<BBBBHHII", n % 256, n % 256, 0, 0, 1, 32, len(d), off)
        off += len(d)
    return out + b"".join(images)


def icns(path):
    images = {n: apple(n) for n in ICNS}
    images[1024].save(path, format="ICNS",
                      append_images=[images[n] for n in ICNS if n != 1024])


def offsets(path):
    with open(path, "rb") as f:
        data = f.read()
    _, _, count = struct.unpack_from("<HHH", data)
    for i in range(count):
        e = 6 + 16*i
        w = data[e] or 256
        size, off = struct.unpack_from("<II", data, e + 8)
        print(f"entry {e}, 12; {w}x{w} at {off}, {size} bytes")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--out", default="assets")
    p.add_argument("--offsets", action="store_true",
                   help="print parnote.ico's layout, build nothing")
    args = p.parse_args()
    if not args.offsets:
        with open(f"{args.out}/parnote.ico", "wb") as f:
            f.write(ico())
        icns(f"{args.out}/parnote.icns")
    offsets(f"{args.out}/parnote.ico")


if __name__ == "__main__":
    main()
