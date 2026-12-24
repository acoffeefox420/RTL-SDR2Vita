"""Build the LiveArea art from the 98.3 MHz gradient-spectrum capture."""

from pathlib import Path

from PIL import Image, ImageDraw, ImageFont, ImageOps

ROOT = Path(__file__).resolve().parents[1]
SCREENSHOT = ROOT / "assets" / "art" / "rtlsdr-vita-98.3-spectrum.png"
LOGO = ROOT / "assets" / "art" / "developer-logo.jpg"
CONTENTS = ROOT / "assets" / "livearea" / "contents"

ACCENT = (94, 232, 192)
TEXT = (233, 242, 250)


def font(size, bold=True):
    for name in (["segoeuib.ttf", "arialbd.ttf"] if bold else ["segoeui.ttf", "arial.ttf"]):
        path = Path("C:/Windows/Fonts") / name
        if path.exists():
            return ImageFont.truetype(str(path), size)
    return ImageFont.load_default()


def rounded_paste(canvas, image, xy, radius):
    mask = Image.new("L", image.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, image.width - 1, image.height - 1),
                                             radius=radius, fill=255)
    canvas.paste(image, xy, mask)


def make_background():
    shot = Image.open(SCREENSHOT).convert("RGB")
    W, H = 840, 500
    canvas = Image.new("RGB", (W, H), (5, 10, 20))
    scaled = shot.resize((840, 476), Image.Resampling.LANCZOS)
    canvas.paste(scaled, (0, 12))

    # Small developer portrait card on the right, with the GitHub name beneath.
    card = Image.new("RGBA", (122, 175), (0, 0, 0, 0))
    draw = ImageDraw.Draw(card)
    draw.rounded_rectangle((0, 0, 121, 174), radius=12,
                           fill=(6, 15, 29, 238), outline=ACCENT, width=2)
    logo = Image.open(LOGO).convert("RGB")
    logo = ImageOps.fit(logo, (96, 120), method=Image.Resampling.LANCZOS,
                        centering=(0.5, 0.30)).convert("RGBA")
    rounded_paste(card, logo, (13, 10), 8)
    label = "acoffeefox420"
    label_font = font(14)
    bbox = draw.textbbox((0, 0), label, font=label_font)
    draw.text((61 - (bbox[2] - bbox[0]) / 2, 138), label, font=label_font, fill=TEXT)
    canvas.paste(card, (696, 144), card)
    return canvas


def make_icon():
    shot = Image.open(SCREENSHOT).convert("RGB")
    crop = ImageOps.fit(shot.crop((280, 58, 680, 458)), (128, 128),
                        method=Image.Resampling.LANCZOS)
    icon = Image.new("RGB", (128, 128), (5, 10, 20))
    mask = Image.new("L", (124, 124), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, 123, 123), radius=18, fill=255)
    icon.paste(crop.resize((124, 124), Image.Resampling.LANCZOS), (2, 2), mask)
    ImageDraw.Draw(icon).rounded_rectangle((1, 1, 126, 126), radius=19,
                                           outline=ACCENT, width=2)
    return icon


def save_indexed(image, path):
    image.quantize(colors=256, method=Image.Quantize.MEDIANCUT,
                   dither=Image.Dither.FLOYDSTEINBERG).save(path)


def main():
    CONTENTS.mkdir(parents=True, exist_ok=True)
    bg = make_background()
    save_indexed(bg, CONTENTS / "bg.png")
    save_indexed(ImageOps.fit(bg, (280, 158), method=Image.Resampling.LANCZOS),
                 CONTENTS / "startup.png")
    (CONTENTS / "template.xml").write_text(
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<livearea style="a1" format-ver="01.00" content-rev="1">\n'
        '  <livearea-background>\n'
        '    <image>bg.png</image>\n'
        '  </livearea-background>\n'
        '  <gate>\n'
        '    <startup-image>startup.png</startup-image>\n'
        '  </gate>\n'
        '</livearea>\n', encoding="utf-8")
    save_indexed(make_icon(), ROOT / "assets" / "icon0.png")
    # Optional 960x544 boot/splash card, kept in the same 8-bit indexed format.
    save_indexed(Image.open(SCREENSHOT).convert("RGB").resize((960, 544), Image.Resampling.LANCZOS),
                 ROOT / "assets" / "pic0.png")
    print("wrote", CONTENTS / "bg.png")
    print("wrote", CONTENTS / "startup.png")
    print("wrote", ROOT / "assets" / "icon0.png")
    print("wrote", ROOT / "assets" / "pic0.png")


if __name__ == "__main__":
    main()
