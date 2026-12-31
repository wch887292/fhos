#!/usr/bin/env python3
"""把等宽 TTF 渲染成内核用的 8x16 1bpp 点阵字库头文件。

用法：python3 tools/mkfont.py [字体路径] [输出头文件]
默认使用 DejaVu Sans Mono，仅生成 ASCII 32..126。
每个字形 16 字节，逐行存储，每行 1 字节、最高位对应最左像素（MSB first）。
"""
import sys
import os

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    sys.exit("需要 Pillow：pip3 install pillow")

FONT_PATH = sys.argv[1] if len(sys.argv) > 1 else \
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
OUT_PATH = sys.argv[2] if len(sys.argv) > 2 else \
    os.path.join(os.path.dirname(__file__), "..", "kernel64", "font8x16.h")

W, H = 8, 16
FIRST, LAST = 32, 126


def render(ch, font, top):
    img = Image.new("L", (W, H), 0)
    d = ImageDraw.Draw(img)
    # 水平按字形宽度居中；垂直用整条字体的 ascent/descent 基线，
    # 不能按每个字的包围盒居中，否则句号/逗号会被抬到行中。
    bbox = d.textbbox((0, 0), ch, font=font)
    gw = bbox[2] - bbox[0]
    x = (W - gw) // 2 - bbox[0]
    d.text((x, top), ch, fill=255, font=font)
    px = img.load()
    rows = []
    for ry in range(H):
        byte = 0
        for rx in range(W):
            if px[rx, ry] >= 128:
                byte |= 1 << (7 - rx)
        rows.append(byte)
    return rows


def main():
    # 13px 时 DejaVu Sans Mono 字宽约 7.8px，正好放进 8 列。
    font = ImageFont.truetype(FONT_PATH, 13)
    ascent, descent = font.getmetrics()
    top = max(0, (H - (ascent + descent)) // 2)
    glyphs = []
    for code in range(FIRST, LAST + 1):
        glyphs.append((code, render(chr(code), font, top)))

    lines = []
    lines.append("/* 自动生成，请勿手改。来源：tools/mkfont.py + DejaVu Sans Mono。 */")
    lines.append("#ifndef FHOS_FONT8X16_H")
    lines.append("#define FHOS_FONT8X16_H")
    lines.append("")
    lines.append("#define FONT_WIDTH  8")
    lines.append("#define FONT_HEIGHT 16")
    lines.append("#define FONT_FIRST  32")
    lines.append("#define FONT_LAST   126")
    lines.append("")
    lines.append("/* 下标 = ASCII - 32；每字形 16 字节，逐行、MSB 为最左像素。 */")
    lines.append("static const unsigned char font8x16[][16] = {")
    for code, rows in glyphs:
        body = ",".join(f"0x{b:02x}" for b in rows)
        ch = chr(code)
        if ch == "\\":
            label = "'\\\\'"
        elif ch == "'":
            label = "'\\''"
        else:
            label = repr(ch)
        lines.append(f"    {{{body}}}, /* {code:3d} {label} */")
    lines.append("};")
    lines.append("")
    lines.append("#endif")
    with open(OUT_PATH, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print(f"wrote {OUT_PATH}: {len(glyphs)} glyphs x {W}x{H}")


if __name__ == "__main__":
    main()
