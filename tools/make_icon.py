"""Generate the ScreenBlur application icon.

Draws a frosted-glass plane over a colorful backdrop: everything behind the
pane is blurred, while the border stays crisp. Run from the repo root:

    python tools/make_icon.py
"""
from __future__ import annotations

import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets"
S = 1024  # master size
SS = 2    # supersampling factor for the master


def lerp(a, b, t):
    return a + (b - a) * t


def lerp_color(c1, c2, t):
    return tuple(int(round(lerp(c1[i], c2[i], t))) for i in range(len(c1)))


def make_background(size: int) -> Image.Image:
    """A vivid multi-stop gradient with a few crisp shapes (the 'screen')."""
    w = h = size
    img = Image.new("RGB", (w, h), (0, 0, 0))
    px = img.load()
    c_tl = (44, 24, 118)    # indigo
    c_tr = (26, 104, 214)   # azure
    c_bl = (20, 158, 214)   # cyan-blue
    c_br = (92, 232, 244)   # aqua
    for y in range(h):
        ty = y / (h - 1)
        for x in range(w):
            tx = x / (w - 1)
            top = lerp_color(c_tl, c_tr, tx)
            bot = lerp_color(c_bl, c_br, tx)
            px[x, y] = lerp_color(top, bot, ty)

    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    # crisp sun and colored bars — these become soft blooms behind the glass
    u = size / 256.0
    d.ellipse((150 * u, 34 * u, 236 * u, 120 * u), fill=(255, 190, 64, 235))
    d.ellipse((168 * u, 48 * u, 210 * u, 90 * u), fill=(255, 236, 160, 235))
    d.rounded_rectangle((20 * u, 176 * u, 132 * u, 214 * u), radius=19 * u, fill=(255, 86, 156, 235))
    d.rounded_rectangle((54 * u, 198 * u, 122 * u, 238 * u), radius=18 * u, fill=(112, 255, 190, 220))
    d.rounded_rectangle((190 * u, 162 * u, 250 * u, 198 * u), radius=18 * u, fill=(255, 244, 230, 225))
    return Image.alpha_composite(img.convert("RGBA"), layer)


def rounded_mask(size: int, box, radius: int) -> Image.Image:
    mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(mask).rounded_rectangle(box, radius=radius, fill=255)
    return mask


def draw_icon(master: int = S) -> Image.Image:
    n = master * SS
    u = n / 256.0
    bg = make_background(n).convert("RGBA")

    # rounded app tile
    tile_box = (8 * u, 8 * u, 248 * u, 248 * u)
    tile_radius = 54 * u
    tile_mask = rounded_mask(n, tile_box, int(tile_radius))
    icon = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    icon.paste(bg, (0, 0), tile_mask)

    # glass plane geometry (in logical 0..256 units)
    gx0, gy0, gx1, gy1 = 38 * u, 54 * u, 218 * u, 200 * u
    gr = 30 * u

    # soft drop shadow under the pane
    shadow = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    ImageDraw.Draw(shadow).rounded_rectangle(
        (gx0 - 3 * u, gy0 + 8 * u, gx1 + 3 * u, gy1 + 14 * u), radius=gr, fill=(4, 12, 40, 150)
    )
    shadow = shadow.filter(ImageFilter.GaussianBlur(12 * u))
    shadow.putalpha(Image.composite(shadow.getchannel("A"), Image.new("L", (n, n), 0), tile_mask))
    icon = Image.alpha_composite(icon, shadow)

    # blurred view of what lies behind, clipped to the glass pane
    blurred = bg.filter(ImageFilter.GaussianBlur(30 * u))
    blurred = Image.blend(blurred, Image.new("RGBA", (n, n), (228, 242, 255, 255)), 0.16)
    pane_mask = rounded_mask(n, (int(gx0), int(gy0), int(gx1), int(gy1)), int(gr))
    glass = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    glass.paste(blurred, (0, 0), pane_mask)

    # frosted tint overlay
    tint = Image.new("RGBA", (n, n), (255, 255, 255, 0))
    td = ImageDraw.Draw(tint)
    td.rounded_rectangle((gx0, gy0, gx1, gy1), radius=gr, fill=(214, 236, 255, 58))
    td.rounded_rectangle((gx0, gy0, gx1, gy0 + 44 * u), radius=gr, fill=(255, 255, 255, 26))
    glass = Image.alpha_composite(glass, Image.composite(tint, Image.new("RGBA", (n, n), (0, 0, 0, 0)), pane_mask))
    icon = Image.alpha_composite(icon, glass)

    # diagonal glare strokes inside the pane
    glare = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glare)
    gd.polygon(
        [(gx0 + 22 * u, gy0 - 4 * u), (gx0 + 74 * u, gy0 - 4 * u), (gx0 + 18 * u, gy1 + 4 * u), (gx0 - 8 * u, gy1 + 4 * u)],
        fill=(255, 255, 255, 34),
    )
    gd.polygon(
        [(gx0 + 92 * u, gy0 - 4 * u), (gx0 + 108 * u, gy0 - 4 * u), (gx0 + 52 * u, gy1 + 4 * u), (gx0 + 36 * u, gy1 + 4 * u)],
        fill=(255, 255, 255, 22),
    )
    glare.putalpha(Image.composite(glare.getchannel("A"), Image.new("L", (n, n), 0), pane_mask))
    icon = Image.alpha_composite(icon, glare)

    # crisp rim highlight
    rim = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    rd = ImageDraw.Draw(rim)
    rd.rounded_rectangle((gx0, gy0, gx1, gy1), radius=gr, outline=(255, 255, 255, 225), width=max(2, int(round(3.4 * u))))
    rd.arc((gx0 + 4 * u, gy0 + 4 * u, gx1 - 4 * u, gy1 - 4 * u), 200, 285, fill=(255, 255, 255, 255), width=max(2, int(round(2.2 * u))))
    # faint outer accent ring for legibility on light/dark taskbars
    rd.rounded_rectangle((8 * u, 8 * u, 248 * u, 248 * u), radius=tile_radius, outline=(255, 255, 255, 44), width=max(2, int(round(2.0 * u))))
    icon = Image.alpha_composite(icon, rim)

    # tiny corner resize grip on the pane (bottom-right)
    grip = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    gd = ImageDraw.Draw(grip)
    for i, off in enumerate((10, 17, 24)):
        cx = gx1 - off * u
        cy = gy1 - off * u
        r = 2.35 * u
        gd.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(255, 255, 255, 190 - i * 35))
    icon = Image.alpha_composite(icon, grip)

    return icon.resize((master, master), Image.Resampling.LANCZOS)


def main() -> None:
    ASSETS.mkdir(parents=True, exist_ok=True)
    master = draw_icon(S)
    master.save(ASSETS / "icon_preview.png")
    sizes = [(256, 256), (128, 128), (64, 64), (48, 48), (40, 40), (32, 32), (24, 24), (20, 20), (16, 16)]
    master.save(ASSETS / "screenblur.ico", format="ICO", sizes=sizes)
    print(f"wrote {ASSETS / 'screenblur.ico'}")


if __name__ == "__main__":
    main()
