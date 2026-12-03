"""Draws installer/smloader.ico: an amber wrench with "SM" on the handle (from 32 px up).

    python installer/make-icon.py [preview.png]

Shapes are drawn large and scaled down per icon size, with an outline that stays about one pixel wide at
every size, so the icon reads on light and dark backgrounds. Needs Pillow and Segoe UI Black (Windows).
"""
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

AMBER = (0xF0, 0xA4, 0x3A, 255)      # the installer's accent
CHARCOAL = (0x1E, 0x1D, 0x1B, 255)   # the installer's banner
M = 1024                             # master canvas
SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]
FONT = os.path.join(os.environ.get("WINDIR", r"C:\Windows"), "Fonts", "seguibl.ttf")


def wrench_mask():
    """The wrench lying flat, jaw on the right, ring on the left (white = metal)."""
    m = Image.new("L", (M, M), 0)
    d = ImageDraw.Draw(m)
    cy = M // 2
    # handle
    d.rounded_rectangle((250, cy - 112, 790, cy + 112), radius=48, fill=255)
    # ring end, with a hexagonal hole
    d.ellipse((60, cy - 175, 410, cy + 175), fill=255)
    d.regular_polygon((235, cy, 92), 6, rotation=30, fill=0)
    # open end: a round head with a slot that opens to the right
    d.ellipse((640, cy - 215, 1000, cy + 215), fill=255)
    d.rectangle((830, cy - 88, M, cy + 88), fill=0)
    d.ellipse((760, cy - 88, 900, cy + 88), fill=0)
    return m


def text_mask(px_height):
    """ "SM" centred on the handle, as a mask."""
    m = Image.new("L", (M, M), 0)
    d = ImageDraw.Draw(m)
    font = ImageFont.truetype(FONT, px_height)
    x0, y0, x1, y1 = d.textbbox((0, 0), "SM", font=font)
    cx = (250 + 790) // 2 + 10
    d.text((cx - (x1 - x0) / 2 - x0, M // 2 - (y1 - y0) / 2 - y0), "SM", font=font, fill=255)
    return m


def render(size):
    """One icon image: drawn at 1024 px, rotated to the diagonal, scaled to size."""
    outline = max(18, round(M * 1.15 / size))          # ~1.15 px after scaling
    metal = wrench_mask()
    text = text_mask(196) if size >= 32 else None   # below 32 px the letters only smudge the wrench
    # outline = metal grown by `outline` px (also narrows the hole and slot from inside)
    grown = metal.filter(ImageFilter.MaxFilter(outline * 2 + 1)) if outline < 60 else metal
    if outline >= 60:   # MaxFilter gets slow; grow in steps
        grown = metal
        left = outline
        while left > 0:
            step = min(left, 25)
            grown = grown.filter(ImageFilter.MaxFilter(step * 2 + 1))
            left -= step
    img = Image.new("RGBA", (M, M), (0, 0, 0, 0))
    img.paste(CHARCOAL, (0, 0), grown)
    img.paste(AMBER, (0, 0), metal)
    if text:
        img.paste(CHARCOAL, (0, 0), ImageChops.multiply(text, metal))
    img = img.rotate(45, resample=Image.BICUBIC, center=(M / 2, M / 2))
    # fit the rotated wrench to the canvas with a small margin
    box = img.getbbox()
    side = max(box[2] - box[0], box[3] - box[1])
    pad = round(side * 0.03)
    cx, cy = (box[0] + box[2]) / 2, (box[1] + box[3]) / 2
    half = side / 2 + pad
    img = img.crop((round(cx - half), round(cy - half), round(cx + half), round(cy + half)))
    return img.resize((size, size), Image.LANCZOS)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    images = [render(s) for s in SIZES]
    out = os.path.join(here, "smloader.ico")
    images[-1].save(out, format="ICO", sizes=[(s, s) for s in SIZES], append_images=images[:-1])
    print("wrote", out)
    if len(sys.argv) > 1:   # preview sheet: every size on light and dark
        w = sum(SIZES) + 20 * (len(SIZES) + 1)
        sheet = Image.new("RGBA", (w, 2 * (256 + 40)), (255, 255, 255, 255))
        ImageDraw.Draw(sheet).rectangle((0, 296, w, 592), fill=(32, 32, 32, 255))
        x = 20
        for s, im in zip(SIZES, images):
            sheet.alpha_composite(im, (x, 20 + 256 - s))
            sheet.alpha_composite(im, (x, 316 + 256 - s))
            x += s + 20
        sheet.save(sys.argv[1])
        print("preview", sys.argv[1])


if __name__ == "__main__":
    main()
