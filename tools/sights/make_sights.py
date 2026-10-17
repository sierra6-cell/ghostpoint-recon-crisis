#!/usr/bin/env python3
"""Draws our own aiming-down-sights overlays from published sight specifications.

Every overlay is original artwork generated here, so it can live in this GPL
repository (no Bohemia, mod or Ghost Recon art is used). Sizes come from the
real optics, in milliradians (mils), scaled by each optic's field of view.

Output: one RGBA image per sight (transparent where you see the world), written
as 32-bit TGA for the texture converter plus a PNG preview sheet.

    python tools/sights/make_sights.py [out_dir] [--size 1024]

Sources (see docs/design notes "ads-sight-textures.md"):
- Mil-dot: 1 mil spacing, dots about 0.22 mil, heavy posts start 5 mil out
  (Leupold Mark 4 manual, US6729062). Leupold Mark 4 10x40 field of view is
  about 37 mil.
- PSO-1: 4x, 6 deg field of view; top chevron aim point, 1 mil windage ticks to
  10 mil, three holdover chevrons below, stadia rangefinder for a 1.7 m target
  from 200 to 1000 m.
- SUSAT: 4x, 10 deg field of view, single tapered post rising from the bottom
  with an illuminated tip.
- PGO-7 (stand-in for the RPG-29's PGO-29): chevron aim marks for range and
  lead, stadia rangefinder for a 2.7 m tank height.
- AT4: front blade with centre and lead posts seen through a 7 mm rear peep.
- Iron sights (M16A2, AK, MP5, pistol) are drawn from reference proportions.
"""

import argparse
import math
import os

from PIL import Image, ImageDraw, ImageFilter

SUPERSAMPLE = 4

BLACK = (0, 0, 0, 255)
CLEAR = (0, 0, 0, 0)
RETICLE = (8, 8, 8, 255)
AMBER = (255, 150, 30, 255)
RED = (220, 30, 20, 255)
HOUSING = (14, 14, 14, 255)


class Canvas:
    """Supersampled RGBA canvas with mil-based coordinates around the centre."""

    def __init__(self, size, fov_mils):
        self.size = size
        self.big = size * SUPERSAMPLE
        self.img = Image.new("RGBA", (self.big, self.big), CLEAR)
        self.draw = ImageDraw.Draw(self.img)
        # pixels per mil across the visible eyepiece (90% of the image)
        self.ppm = (self.big * 0.9) / fov_mils
        self.c = self.big / 2

    def px(self, x_mil, y_mil):
        # y grows downwards, as on screen
        return (self.c + x_mil * self.ppm, self.c + y_mil * self.ppm)

    def mil(self, m):
        return m * self.ppm

    def line(self, x0, y0, x1, y1, width_mil, color=RETICLE):
        w = max(1, int(round(self.mil(width_mil))))
        self.draw.line([self.px(x0, y0), self.px(x1, y1)], fill=color, width=w)

    def rect(self, x0, y0, x1, y1, color=RETICLE):
        self.draw.rectangle([self.px(x0, y0), self.px(x1, y1)], fill=color)

    def dot(self, x, y, r_mil, color=RETICLE):
        cx, cy = self.px(x, y)
        r = max(1.0, self.mil(r_mil))
        self.draw.ellipse([cx - r, cy - r, cx + r, cy + r], fill=color)

    def poly(self, pts, color=RETICLE):
        self.draw.polygon([self.px(x, y) for x, y in pts], fill=color)

    def chevron(self, x, y, w_mil, h_mil, t_mil, color=RETICLE):
        """Upward-pointing chevron with its tip at (x, y)."""
        self.line(x, y, x - w_mil / 2, y + h_mil, t_mil, color)
        self.line(x, y, x + w_mil / 2, y + h_mil, t_mil, color)

    def eyepiece(self, radius_frac=0.45, edge_soft=0.012):
        """Black everywhere outside a round eyepiece, with a soft dark rim."""
        mask = Image.new("L", (self.big, self.big), 255)
        md = ImageDraw.Draw(mask)
        r = self.big * radius_frac
        md.ellipse([self.c - r, self.c - r, self.c + r, self.c + r], fill=0)
        mask = mask.filter(ImageFilter.GaussianBlur(self.big * edge_soft))
        black = Image.new("RGBA", (self.big, self.big), BLACK)
        self.img = Image.composite(black, self.img, mask)
        self.draw = ImageDraw.Draw(self.img)

    def vignette(self, inner_frac, outer_frac, max_alpha=255):
        """Darken towards the edges: clear inside inner, opaque at outer."""
        mask = Image.new("L", (self.big, self.big), 0)
        md = ImageDraw.Draw(mask)
        steps = 48
        for i in range(steps, -1, -1):
            t = i / steps
            r = self.big * (inner_frac + (outer_frac - inner_frac) * t)
            a = int(max_alpha * t)
            md.ellipse([self.c - r, self.c - r, self.c + r, self.c + r], fill=a)
        # outside the outer ring is fully dark
        outside = Image.new("L", (self.big, self.big), max_alpha)
        od = ImageDraw.Draw(outside)
        r = self.big * outer_frac
        od.ellipse([self.c - r, self.c - r, self.c + r, self.c + r], fill=0)
        mask = Image.composite(outside, mask, outside)
        mask = mask.filter(ImageFilter.GaussianBlur(self.big * 0.01))
        black = Image.new("RGBA", (self.big, self.big), BLACK)
        self.img = Image.composite(black, self.img, mask)
        self.draw = ImageDraw.Draw(self.img)

    def blur_layer(self, painter, radius_frac):
        """Paint something out of focus (rear sights are close to the eye)."""
        layer = Image.new("RGBA", (self.big, self.big), CLEAR)
        saved = self.img, self.draw
        self.img, self.draw = layer, ImageDraw.Draw(layer)
        painter(self)
        layer = self.img.filter(ImageFilter.GaussianBlur(self.big * radius_frac))
        self.img, self.draw = saved
        self.img = Image.alpha_composite(self.img, layer)
        self.draw = ImageDraw.Draw(self.img)

    def result(self):
        return self.img.resize((self.size, self.size), Image.LANCZOS)


# --- magnified optics -------------------------------------------------------


def mil_dot(size):
    """M24: Leupold Mark 4 10x40 mil-dot."""
    c = Canvas(size, fov_mils=37)
    thin, thick = 0.035, 0.28
    c.line(-5, 0, 5, 0, thin)
    c.line(0, -5, 0, 5, thin)
    for s in (-1, 1):
        c.line(5 * s, 0, 30 * s, 0, thick)
        c.line(0, 5 * s, 0, 30 * s, thick)
        for i in range(1, 5):
            c.dot(i * s, 0, 0.11)
            c.dot(0, i * s, 0.11)
    c.eyepiece()
    return c.result()


def pso1(size):
    """SVD: PSO-1, 4x, 6 deg field of view (about 105 mil)."""
    c = Canvas(size, fov_mils=105)
    t = 0.45
    # main aim chevron, tip at the centre
    c.chevron(0, 0, 3.0, 2.2, t)
    # holdover chevrons beneath (1100, 1200, 1300 m marks)
    for y in (3.3, 6.6, 10.0):
        c.chevron(0, y, 2.4, 1.8, t)
    # windage/lead scale: 1 mil ticks to 10 mil each side, long ticks at 5 and 10
    c.line(-10, 0.9, 10, 0.9, t * 0.6)
    for i in range(-10, 11):
        if i == 0:
            continue
        h = 1.6 if i % 5 == 0 else 0.9
        c.line(i, 0.9, i, 0.9 - h, t * 0.6)
    # stadia rangefinder, lower left: 1.7 m target, 200 m to 1000 m
    base_y = 14.0
    x0 = -22.0
    c.line(x0, base_y, x0 + 16, base_y, t * 0.6)
    pts = []
    for k in range(0, 41):
        d = 200 + k * 20
        h = 1700.0 / d  # mils subtended by 1.7 m at d metres
        x = x0 + (d - 200) / 800 * 16
        pts.append((x, base_y - h))
    for a, b in zip(pts, pts[1:]):
        c.line(a[0], a[1], b[0], b[1], t * 0.5)
    for d in (200, 400, 600, 800, 1000):
        x = x0 + (d - 200) / 800 * 16
        c.line(x, base_y, x, base_y + 0.8, t * 0.5)
    c.eyepiece()
    return c.result()


def susat(size):
    """SA80: SUSAT 4x, 10 deg field of view (about 175 mil)."""
    c = Canvas(size, fov_mils=175)
    # tapered post rising from the bottom edge to the aim point
    c.poly([(-6, 90), (6, 90), (1.2, 4), (0, 0), (-1.2, 4)], HOUSING)
    # illuminated tip
    c.poly([(0, 0), (0.9, 3), (-0.9, 3)], AMBER)
    c.eyepiece(radius_frac=0.44, edge_soft=0.02)
    return c.result()


def pgo7(size):
    """RPG-29 (PGO-7 layout as a stand-in for the PGO-29), 2.7x, 13 deg."""
    c = Canvas(size, fov_mils=230)
    t = 0.9
    # range chevrons straight down the centre, every 100 m from 200 to 500 m
    for i, y in enumerate((0, 7, 14, 21)):
        c.chevron(0, y, 5, 3, t)
    # lead chevrons left and right on the 200 m line
    for s in (-1, 1):
        for i in range(1, 5):
            c.chevron(10 * i * s, 0, 4, 2.4, t * 0.8)
    # stadia rangefinder for a 2.7 m tall target, 200 to 800 m, lower left
    base_y = 50.0
    x0 = -60.0
    c.line(x0, base_y, x0 + 36, base_y, t * 0.6)
    pts = []
    for k in range(0, 31):
        d = 200 + k * 20
        h = 2700.0 / d
        x = x0 + (d - 200) / 600 * 36
        pts.append((x, base_y - h))
    for a, b in zip(pts, pts[1:]):
        c.line(a[0], a[1], b[0], b[1], t * 0.5)
    c.eyepiece(radius_frac=0.45)
    return c.result()


# --- iron sights ------------------------------------------------------------


def m16a2(size):
    """M16A2: front post with protective wings, through the small rear aperture."""
    c = Canvas(size, fov_mils=120)
    # front sight: square post up to the aim point, flanked by the wings
    c.rect(-0.9, 0, 0.9, 40, HOUSING)
    for s in (-1, 1):
        c.poly([(5.5 * s, 3), (7.5 * s, 3), (9.5 * s, 40), (5.5 * s, 40)], HOUSING)
    c.rect(-9.5, 12, 9.5, 40, HOUSING)

    # rear aperture: out of focus, a dark ring with a clear hole
    def rear(cc):
        ring = Image.new("L", (cc.big, cc.big), 0)
        rd = ImageDraw.Draw(ring)
        r_out = cc.big * 0.5
        r_in = cc.mil(26)
        rd.ellipse([cc.c - r_out, cc.c - r_out, cc.c + r_out, cc.c + r_out], fill=205)
        rd.ellipse([cc.c - r_in, cc.c - r_in, cc.c + r_in, cc.c + r_in], fill=0)
        black = Image.new("RGBA", (cc.big, cc.big), BLACK)
        cc.img = Image.composite(black, cc.img, ring)

    c.blur_layer(rear, 0.03)
    c.vignette(0.42, 0.70, 215)
    return c.result()


def ak(size):
    """AK-47/74: hooded front post sitting in the rear tangent notch."""
    c = Canvas(size, fov_mils=120)
    # front post and its hood
    c.rect(-0.8, 0, 0.8, 40, HOUSING)
    for s in (-1, 1):
        c.poly([(6 * s, -2), (7.5 * s, -2), (7.5 * s, 40), (6 * s, 40)], HOUSING)

    # rear leaf with a U notch, blurred
    def rear(cc):
        cc.rect(-80, 0.4, 80, 80, HOUSING)
        cc.draw.ellipse([*cc.px(-3.6, -3.2), *cc.px(3.6, 4.0)], fill=CLEAR)
        cc.rect(-3.6, -5, 3.6, 0.4, CLEAR)

    c.blur_layer(rear, 0.008)
    c.vignette(0.36, 0.52, 200)
    return c.result()


def mp5(size):
    """MP5: ringed front post seen through the drum's rear aperture."""
    c = Canvas(size, fov_mils=120)
    c.rect(-0.7, 0, 0.7, 40, HOUSING)
    # front ring hood
    cx, cy = c.px(0, 0)
    r_out, r_in = c.mil(7.5), c.mil(6.3)
    c.draw.ellipse([cx - r_out, cy - r_out, cx + r_out, cy + r_out], fill=HOUSING)
    c.draw.ellipse([cx - r_in, cy - r_in, cx + r_in, cy + r_in], fill=CLEAR)
    c.rect(-0.7, 0, 0.7, 40, HOUSING)

    def rear(cc):
        ring = Image.new("L", (cc.big, cc.big), 0)
        rd = ImageDraw.Draw(ring)
        r_o = cc.big * 0.5
        r_i = cc.mil(28)
        rd.ellipse([cc.c - r_o, cc.c - r_o, cc.c + r_o, cc.c + r_o], fill=205)
        rd.ellipse([cc.c - r_i, cc.c - r_i, cc.c + r_i, cc.c + r_i], fill=0)
        black = Image.new("RGBA", (cc.big, cc.big), BLACK)
        cc.img = Image.composite(black, cc.img, ring)

    c.blur_layer(rear, 0.03)
    c.vignette(0.42, 0.70, 215)
    return c.result()


def pistol(size):
    """Pistol: three-dot post and notch."""
    c = Canvas(size, fov_mils=100)

    def rear(cc):
        cc.rect(-80, 0, 80, 80, HOUSING)
        cc.rect(-2.4, -1, 2.4, 3.2, CLEAR)
        cc.dot(-4.6, 1.6, 0.7, (235, 235, 235, 255))
        cc.dot(4.6, 1.6, 0.7, (235, 235, 235, 255))

    c.blur_layer(rear, 0.004)
    c.rect(-1.1, 0, 1.1, 30, HOUSING)
    c.dot(0, 1.4, 0.65, (235, 235, 235, 255))
    c.vignette(0.36, 0.52, 160)
    return c.result()


def at4(size):
    """AT4: front blade with centre and lead posts through the 7 mm rear peep."""
    c = Canvas(size, fov_mils=160)
    # front sight blade with the centre post and two lead posts each side
    c.rect(-14, 3, 14, 6, HOUSING)
    c.rect(-0.8, 0, 0.8, 3, HOUSING)
    for s in (-1, 1):
        for x in (6, 12):
            c.rect(x * s - 0.6, 1.2, x * s + 0.6, 3, HOUSING)
    c.rect(-1.5, 6, 1.5, 60, HOUSING)

    def rear(cc):
        ring = Image.new("L", (cc.big, cc.big), 0)
        rd = ImageDraw.Draw(ring)
        r_o = cc.big * 0.5
        r_i = cc.mil(40)
        rd.ellipse([cc.c - r_o, cc.c - r_o, cc.c + r_o, cc.c + r_o], fill=205)
        rd.ellipse([cc.c - r_i, cc.c - r_i, cc.c + r_i, cc.c + r_i], fill=0)
        black = Image.new("RGBA", (cc.big, cc.big), BLACK)
        cc.img = Image.composite(black, cc.img, ring)

    c.blur_layer(rear, 0.03)
    c.vignette(0.42, 0.70, 215)
    return c.result()


SIGHTS = {
    "gr_sight_mildot": (mil_dot, "M24"),
    "gr_sight_pso1": (pso1, "SVD"),
    "gr_sight_susat": (susat, "SA80"),
    "gr_sight_pgo7": (pgo7, "RPG-29"),
    "gr_sight_m16a2": (m16a2, "M16A2, M4A1, M16/M203, M249"),
    "gr_sight_ak": (ak, "AK-47, AK-74, AKS-74U, AK-74/GP-25, RPK-74"),
    "gr_sight_mp5": (mp5, "MP5A3, MP5SD"),
    "gr_sight_pistol": (pistol, "pistols"),
    "gr_sight_at4": (at4, "AT4"),
}


def preview_sheet(images, out_path, tile=320):
    """Contact sheet over a grey-green 'world' so the transparent parts show."""
    cols = 3
    rows = (len(images) + cols - 1) // cols
    sheet = Image.new("RGBA", (cols * tile, rows * tile), (0, 0, 0, 255))
    world = Image.new("RGBA", (tile, tile), (118, 128, 104, 255))
    wd = ImageDraw.Draw(world)
    wd.rectangle([0, tile * 0.55, tile, tile], fill=(92, 102, 70, 255))
    for i, (name, img) in enumerate(images):
        cell = world.copy()
        cell = Image.alpha_composite(cell, img.resize((tile, tile), Image.LANCZOS))
        sheet.paste(cell, ((i % cols) * tile, (i // cols) * tile))
    sheet.convert("RGB").save(out_path)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("out_dir", nargs="?", default="packages/sights")
    ap.add_argument("--size", type=int, default=1024)
    args = ap.parse_args()
    os.makedirs(args.out_dir, exist_ok=True)
    images = []
    for name, (fn, _) in SIGHTS.items():
        img = fn(args.size)
        img.save(os.path.join(args.out_dir, name + ".tga"))
        images.append((name, img))
    preview_sheet(images, os.path.join(args.out_dir, "preview.png"))
    for name, (_, weapons) in SIGHTS.items():
        print(f"{name}.tga  {weapons}")


if __name__ == "__main__":
    main()
