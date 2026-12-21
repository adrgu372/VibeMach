#!/usr/bin/env python3
"""Rasterize the small Latin and Romanian glyph subset used by VibeSDK."""

import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


ASCII = "".join(chr(code) for code in range(32, 127))
ROMANIAN = "ĂÂÎȘȚăâîșț"
WIDTH, HEIGHT = 12, 16


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--font", default="/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf")
    args = parser.parse_args()
    font = ImageFont.truetype(args.font, 12)
    with args.output.open("w", encoding="utf-8") as output:
        output.write("/* DejaVu Sans masks. See ../../VibeDesktopKDE/GLYPH-LICENSE.txt. */\n")
        output.write(f"#define UI_FONT_WIDTH {WIDTH}u\n#define UI_FONT_HEIGHT {HEIGHT}u\n")
        output.write("static const uint16_t ui_romanian[] = {" +
                     ", ".join(hex(ord(char)) for char in ROMANIAN) + "};\n")
        output.write("static const struct ui_glyph {uint8_t advance; uint16_t row[UI_FONT_HEIGHT];}\n")
        output.write("ui_glyphs[] = {\n")
        for char in ASCII + ROMANIAN:
            image = Image.new("L", (WIDTH, HEIGHT))
            ImageDraw.Draw(image).text((0, 0), char, font=font, fill=255)
            masks = []
            for y in range(HEIGHT):
                mask = sum((image.getpixel((x, y)) >= 120) << x for x in range(WIDTH))
                masks.append(f"0x{mask:03x}")
            advance = max(3, round(font.getlength(char)))
            output.write(f"    {{{advance}, {{{', '.join(masks)}}}}}, /* U+{ord(char):04X} */\n")
        output.write("};\n")


if __name__ == "__main__":
    main()
