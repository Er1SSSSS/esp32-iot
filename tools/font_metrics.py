# -*- coding: utf-8 -*-
"""从 u8g2_fonts.c 里读字体的头 23 字节，拿到 ascent/descent/宽高等真实度量"""
import re, sys

PATH = r"D:\arduino_documents\libraries\U8g2\src\clib\u8g2_fonts.c"
text = open(PATH, "r", encoding="utf-8", errors="ignore").read()


def nums_for(name):
    i = text.find(name + "[")
    if i < 0:
        raise SystemExit("font not found: " + name)
    j = text.find("{", text.find("=", i))
    tail = text[j + 1:j + 400]
    vals = re.findall(r"0x[0-9a-fA-F]{2}|\b\d+\b", tail)
    return [int(v, 0) for v in vals[:23]]


def parse(name):
    v = nums_for(name)
    word = lambda i: v[i] | (v[i + 1] << 8)
    u8 = lambda x: x - 256 if x > 127 else x      # int8 解释
    return dict(
        glyph_cnt=v[0], bbx_mode=v[1], bits=[v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9]],
        max_w=u8(v[9]), max_h=u8(v[10]), x_off=u8(v[11]), y_off=u8(v[12]),
        ascent_A=u8(v[13]), descent_g=u8(v[14]), ascent_para=u8(v[15]), descent_para=u8(v[16]),
        pos_upper=word(17), pos_lower=word(19), pos_uni=word(21),
    )


for name in ["u8g2_font_wqy12_t_gb2312", "u8g2_font_6x10_tf"]:
    d = parse(name)
    print(name)
    print("  glyphs={glyph_cnt} max_w={max_w} max_h={max_h} x_off={x_off} y_off={y_off}".format(**d))
    print("  ascent_A={ascent_A} descent_g={descent_g} ascent_para={ascent_para} descent_para={descent_para}"
          "  行高={lh}".format(lh=d["ascent_A"] - d["descent_g"], **d))
    print("  bits=", d["bits"], " pos_upper/lower/uni=", d["pos_upper"], d["pos_lower"], d["pos_uni"])
