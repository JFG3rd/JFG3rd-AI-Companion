#!/usr/bin/env python3
"""Make the body's add-on fonts: German umlauts and other letters LVGL's built-in Montserrat lacks.

LVGL's built-in Montserrat fonts hold only ASCII, the degree sign and the symbol icons, so "ä", "ß" or
"€" showed as boxes on the body (user, 2026-12-04). This draws the missing letters from the same typeface
(Montserrat Medium, SIL Open Font License) at each size the body uses, in LVGL's own text-font format
(4 bits per pixel, uncompressed), with the built-in font as the fallback: ASCII and the icons still come
from it, the look stays the same.

    python3 tools/gen_fonts.py            # writes src/BodyFonts.c (commit it; Pillow needed, not at build time)

The typeface is downloaded once into tools/.cache/.
"""

from __future__ import annotations

import sys
import urllib.request
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
TTF_URL = "https://github.com/JulietaUla/Montserrat/raw/master/fonts/ttf/Montserrat-Medium.ttf"
TTF = HERE / ".cache" / "Montserrat-Medium.ttf"
# Icons LVGL's symbol set lacks, from the same icon font its symbols come from (Font Awesome 5 Free
# Solid, SIL Open Font License 1.1), at their Font Awesome code points.
FA_URL = "https://github.com/FortAwesome/Font-Awesome/raw/5.15.4/webfonts/fa-solid-900.ttf"
FA_TTF = HERE / ".cache" / "fa-solid-900.ttf"
ICONS = {0xF796: "ethernet", 0xF030: "camera"}  # BODY_SYMBOL_ETHERNET, BODY_SYMBOL_CAMERA in BodyFonts.h
OUT = HERE.parent / "src" / "BodyFonts.c"
SIZES = (12, 14, 16, 24, 36, 48)  # every lv_font_montserrat_NN the body uses (enabled in sdkconfig)
SPACES = (0x00A0, 0x202F, 0x2009)  # no-break, narrow no-break and thin spaces (Claude writes "12 °C")
CHARS = (
    "ÄÖÜäöüß"  # German
    "ÀÁÂÃÅÆÇÈÉÊËÌÍÎÏÑÒÓÔÕØÙÚÛÝàáâãåæçèéêëìíîïñòóôõøùúûýÿŒœ"  # French, Spanish and their neighbours
    "€£¥¢§©®™¶µ±×÷¼½¾¹²³ªº¿¡«»‹›„“”‚‘’–—…•·′″†"  # money, marks, quotes, dashes
)


def codepoints() -> list[int]:
    return sorted({ord(c) for c in CHARS} | set(SPACES) | set(ICONS))


_BIG: dict[int, ImageFont.FreeTypeFont] = {}


def big(font: ImageFont.FreeTypeFont) -> ImageFont.FreeTypeFont:
    """The same typeface at 16 times the size: its advances, divided by 16, are not hinted."""
    if font.size not in _BIG:
        _BIG[font.size] = ImageFont.truetype(str(TTF), font.size * 16)
    return _BIG[font.size]


def glyph(font: ImageFont.FreeTypeFont, cp: int, space_w: float) -> tuple[dict, bytes]:
    """One glyph: its descriptor (LVGL units) and its 4-bit pixels, packed without row padding."""
    if cp in SPACES:
        width = space_w * (0.5 if cp in (0x202F, 0x2009) else 1.0)
        return {"adv_w": round(width * 16), "box_w": 0, "box_h": 0, "ofs_x": 0, "ofs_y": 0}, b""
    ch = chr(cp)
    adv = big(font).getlength(ch) / 16  # unhinted, as LVGL's converter measures it
    left, top, right, bottom = font.getbbox(ch, anchor="ls")  # relative to the baseline, y down
    pad = 2
    img = Image.new("L", (right - left + 2 * pad, bottom - top + 2 * pad), 0)
    ImageDraw.Draw(img).text((pad - left, pad - top), ch, font=font, fill=255, anchor="ls")
    ink = img.getbbox()  # the pixels actually drawn
    if ink is None:
        return {"adv_w": round(adv * 16), "box_w": 0, "box_h": 0, "ofs_x": 0, "ofs_y": 0}, b""
    img = img.crop(ink)
    w, h = img.size
    x0 = ink[0] - pad + left  # ink box relative to the pen position and the baseline
    y1 = ink[3] - pad + top
    left, bottom = x0, y1
    px = [(v * 15 + 127) // 255 for v in img.tobytes()]
    if len(px) % 2:
        px.append(0)
    packed = bytes((px[i] << 4) | px[i + 1] for i in range(0, len(px), 2))
    return {"adv_w": round(adv * 16), "box_w": w, "box_h": h, "ofs_x": left, "ofs_y": -bottom}, packed


def icon(font: ImageFont.FreeTypeFont, cp: int) -> tuple[dict, bytes]:
    """An icon: drawn like a letter, with its own advance."""
    ch = chr(cp)
    left, top, right, bottom = font.getbbox(ch, anchor="ls")
    pad = 2
    img = Image.new("L", (right - left + 2 * pad, bottom - top + 2 * pad), 0)
    ImageDraw.Draw(img).text((pad - left, pad - top), ch, font=font, fill=255, anchor="ls")
    ink = img.getbbox()
    adv = font.getlength(ch)
    if ink is None:
        return {"adv_w": round(adv * 16), "box_w": 0, "box_h": 0, "ofs_x": 0, "ofs_y": 0}, b""
    img = img.crop(ink)
    w, h = img.size
    x0, y1 = ink[0] - pad + left, ink[3] - pad + top
    px = [(v * 15 + 127) // 255 for v in img.tobytes()]
    if len(px) % 2:
        px.append(0)
    packed = bytes((px[i] << 4) | px[i + 1] for i in range(0, len(px), 2))
    return {"adv_w": round(adv * 16), "box_w": w, "box_h": h, "ofs_x": x0, "ofs_y": -y1}, packed


def font_c(size: int, cps: list[int]) -> str:
    font = ImageFont.truetype(str(TTF), size)
    icons = ImageFont.truetype(str(FA_TTF), size)
    space_w = big(font).getlength(" ") / 16
    bitmap = bytearray()
    dscs = ["    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0} /* id 0: none */"]
    for cp in cps:
        d, data = icon(icons, cp) if cp in ICONS else glyph(font, cp, space_w)
        if not (0 <= d["box_w"] < 256 and 0 <= d["box_h"] < 256 and -128 <= d["ofs_x"] < 128 and -128 <= d["ofs_y"] < 128):
            raise SystemExit(f"U+{cp:04X} at {size} px does not fit LVGL's small glyph format")
        dscs.append(
            f"    {{.bitmap_index = {len(bitmap)}, .adv_w = {d['adv_w']}, .box_w = {d['box_w']}, "
            f".box_h = {d['box_h']}, .ofs_x = {d['ofs_x']}, .ofs_y = {d['ofs_y']}}} /* U+{cp:04X} {chr(cp)!r} */"
        )
        bitmap += data
    if len(bitmap) >= 1 << 20:
        raise SystemExit("too many glyphs for LVGL's small font format")
    first = cps[0]
    offsets = ", ".join(str(cp - first) for cp in cps)
    hexes = ",".join(f"0x{b:02x}" for b in bitmap) or "0"
    lines = [hexes[i : i + 110] for i in range(0, len(hexes), 110)]
    return f"""
/* ---- {size} px ---- */
static const uint8_t bitmap_{size}[] = {{
    {chr(10).join("    " + ln if i else ln for i, ln in enumerate(lines))}
}};
static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc_{size}[] = {{
{(","+chr(10)).join(dscs)}
}};
static const uint16_t unicode_list_{size}[] = {{{offsets}}};
static const lv_font_fmt_txt_cmap_t cmaps_{size}[] = {{
    {{.range_start = {first}, .range_length = {cps[-1] - first + 1}, .glyph_id_start = 1,
     .unicode_list = unicode_list_{size}, .glyph_id_ofs_list = NULL, .list_length = {len(cps)},
     .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}},
}};
static const lv_font_fmt_txt_dsc_t dsc_{size} = {{
    .glyph_bitmap = bitmap_{size}, .glyph_dsc = glyph_dsc_{size}, .cmaps = cmaps_{size}, .kern_dsc = NULL,
    .kern_scale = 0, .cmap_num = 1, .bpp = 4, .kern_classes = 0, .bitmap_format = 0,
}};
/* The letters above, then everything else (ASCII, the icons) from LVGL's own font of this size. */
lv_font_t body_font_{size} = {{  /* not const: body_fonts_init() sets the line metrics */
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,
    .line_height = 0, /* set from the fallback by body_fonts_init() */
    .base_line = 0,
    .subpx = LV_FONT_SUBPX_NONE,
    .underline_position = -1,
    .underline_thickness = 1,
    .static_bitmap = 1,
    .dsc = &dsc_{size},
    .fallback = &lv_font_montserrat_{size},
    .user_data = NULL,
}};
"""


def main() -> int:
    for url, path in ((TTF_URL, TTF), (FA_URL, FA_TTF)):
        if not path.exists():
            path.parent.mkdir(parents=True, exist_ok=True)
            print(f"downloading {url}")
            urllib.request.urlretrieve(url, path)
    cps = codepoints()
    parts = [
        "/* Generated by tools/gen_fonts.py: do not edit. Letters LVGL's built-in Montserrat lacks (umlauts,\n"
        " * accents, euro, quotes), drawn from Montserrat Medium (SIL Open Font License 1.1, The Montserrat\n"
        " * Project Authors), and the Ethernet and camera icons from Font Awesome 5 Free Solid (SIL OFL 1.1),\n"
        f" * {len(cps)} characters at {', '.join(map(str, SIZES))} px. */\n",
        '#include "BodyFonts.h"\n',
    ]
    parts += [font_c(size, cps) for size in SIZES]
    # line_height/base_line must match the fallback, so the line spacing is the built-in font's.
    inits = "\n".join(
        f"    copy_metrics(&body_font_{s}, &lv_font_montserrat_{s});" for s in SIZES
    )
    parts.append(
        f"""
static void copy_metrics(lv_font_t* font, const lv_font_t* from)
{{
    font->line_height = from->line_height;
    font->base_line   = from->base_line;
#if LV_VERSION_CHECK(9, 6, 0)
    font->cap_height = from->cap_height;
    font->x_height   = from->x_height;
#endif
}}

void body_fonts_init(void)
{{
{inits}
}}
"""
    )
    OUT.write_text("".join(parts))
    print(f"wrote {OUT.relative_to(HERE.parent)} ({OUT.stat().st_size // 1024} kB of source)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
