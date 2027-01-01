#!/usr/bin/env python3
"""Make display/Fonts.st, the letters that a Canvas can draw, from TrueType fonts. Needs Pillow.

    tools/makefont.py > display/Fonts.st

A project with fonts of its own can import this and call show.

The format is described in src/prims_draw.c."""
from PIL import Image, ImageDraw, ImageFont

FOLDER = "/usr/share/fonts/truetype/dejavu/"
ALL = [chr(c) for c in range(32, 127)]
DIGITS = [chr(c) for c in range(ord("+"), ord(":") + 1)]
FONTS = [  # method, file, size, characters, comment
    ("small", "DejaVuSans.ttf", 18, ALL, "Answer letters of about 13 pixels, for much text."),
    ("medium", "DejaVuSans.ttf", 28, ALL, "Answer letters of about 20 pixels."),
    ("large", "DejaVuSans-Bold.ttf", 44, ALL, "Answer bold letters of about 32 pixels, for titles."),
    ("digits", "DejaVuSans-Bold.ttf", 96, DIGITS, "Answer bold digits of about 70 pixels, and + , - . / and the colon. There are no letters."),
]


def make(file, size, characters):
    font = ImageFont.truetype(file, size)
    up, down = font.getmetrics()
    # Rows above the highest and below the lowest character are left out.
    boxes = [font.getbbox(c) for c in characters]
    top = min(b[1] for b in boxes if b[2] > b[0] and b[3] > b[1])
    height = max(b[3] for b in boxes) - top
    head, pictures = [], bytearray()
    start = 3 + 8 * len(characters)
    for c, (x1, y1, x2, y2) in zip(characters, boxes):
        w, h = (x2 - x1, y2 - y1) if c != " " else (0, 0)
        at = start + len(pictures)
        advance = round(font.getlength(c))
        assert w < 256 and h < 256 and advance < 256 and -128 <= x1 < 128
        head += [advance, x1 & 255, max(y1 - top, 0) if h else 0, w, h, at >> 16, at >> 8 & 255, at & 255]
        if not h:
            continue
        image = Image.new("L", (w, h))
        ImageDraw.Draw(image).text((-x1, -y1), c, font=font, fill=255)
        for y in range(h):
            row = [(image.getpixel((x, y)) + 8) // 17 for x in range(w)] + [0]
            pictures += bytes(row[x] << 4 | row[x + 1] for x in range(0, w, 2))
    return bytes([height, ord(characters[0]), len(characters)] + head) + pictures


def show(class_name, comment, fonts):
    """Print a class. Each of the fonts is a method name, a file, a size, the characters and a comment."""
    print(f'''"{comment}"!

Object subclass: #{class_name}
    instanceVariableNames: ''!

!{class_name} class methodsFor: 'fonts'!''')
    for i, (name, file, size, characters, about) in enumerate(fonts):
        lines, line = [], ""
        for b in make(file, size, characters):
            if len(line) + 4 > 110:
                lines.append(line)
                line = ""
            line += (" " if line else "") + str(b)
        lines.append(line)
        print(f'{name}\n    "{about}"\n\n    ^#[' + "\n        ".join(lines) + "]." + ("! !" if i == len(fonts) - 1 else "!\n"))


if __name__ == "__main__":
    show("Fonts", """The letters that a Canvas can draw. Made by tools/makefont.py from DejaVu Sans, which may be used and changed freely;
its license is in display/DejaVu-license.txt. Each is a ByteArray, which stays in flash.""",
         [(name, FOLDER + file, *rest) for name, file, *rest in FONTS])
