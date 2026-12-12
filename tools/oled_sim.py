# -*- coding: utf-8 -*-
"""
u8g2 字体真机像素模拟器 —— 直接从 U8g2 库的 u8g2_fonts.c 里解码字体数据，
在 PC 上按 u8g2 的绘制规则把 128x64 画面画出来，用来在不上板子的情况下看 UI。

移植自 clib/u8g2_font.c: u8g2_read_font_info / u8g2_font_get_glyph_data /
u8g2_font_setup_decode / u8g2_font_decode_glyph / u8g2_font_decode_len
"""
import re, sys

FONTS_C = r"D:\arduino_documents\libraries\U8g2\src\clib\u8g2_fonts.c"
_cache = {}


def _unescape(chunk):
    out = bytearray()
    i = 0
    n = len(chunk)
    while i < n:
        c = chunk[i]
        if c != "\\":
            out.append(ord(c))
            i += 1
            continue
        i += 1
        c = chunk[i]
        if c in "01234567":
            j = i
            while j < n and j - i < 3 and chunk[j] in "01234567":
                j += 1
            out.append(int(chunk[i:j], 8) & 0xFF)
            i = j
            continue
        mapping = {"n": 10, "r": 13, "t": 9, "0": 0, "\\": 92, '"': 34, "a": 7, "b": 8, "f": 12, "v": 11}
        out.append(mapping.get(c, ord(c)))
        i += 1
    return bytes(out)


def load_font_data(name):
    if name in _cache:
        return _cache[name]
    text = open(FONTS_C, "r", encoding="utf-8", errors="ignore").read()
    m = re.search(r"const uint8_t " + re.escape(name) + r"\[\d+\][^\n]*=\s*", text)
    if not m:
        raise SystemExit("font not found: " + name)
    i = m.end()
    data = bytearray()
    while True:
        while text[i] in " \t\r\n,":
            i += 1
        if text[i] == ";":
            break
        assert text[i] == '"', repr(text[i - 10:i + 10])
        i += 1
        j = i
        while True:
            if text[j] == "\\":
                j += 2
                continue
            if text[j] == '"':
                break
            j += 1
        data += _unescape(text[i:j])
        i = j + 1
    _cache[name] = bytes(data)
    return _cache[name]


class Font:
    def __init__(self, name):
        self.name = name
        self.data = load_font_data(name)
        d = self.data
        self.glyph_cnt = d[0]
        self.bbx_mode = d[1]
        self.bits_per_0 = d[2]
        self.bits_per_1 = d[3]
        self.bw = d[4]
        self.bh = d[5]
        self.bx = d[6]
        self.by = d[7]
        self.bd = d[8]
        self.max_w = d[9]
        self.max_h = d[10]
        self.ascent_A = self._s8(d[13])
        self.descent_g = self._s8(d[14])
        self.ascent_para = self._s8(d[15])
        self.start_upper = self._word(d, 17)
        self.start_lower = self._word(d, 19)
        self.start_uni = self._word(d, 21) if len(d) > 22 else 0
        self.base = 23

    @staticmethod
    def _s8(v):
        return v - 256 if v > 127 else v

    @staticmethod
    def _word(d, i):
        return (d[i] << 8) | d[i + 1]

    def glyph_data(self, enc):
        d, p = self.data, self.base
        if enc <= 255:
            if enc >= ord("a"):
                p += self.start_lower
            elif enc >= ord("A"):
                p += self.start_upper
            while True:
                if d[p + 1] == 0:
                    return None
                if d[p] == enc:
                    return p + 2
                p += d[p + 1]
        if not self.start_uni:
            return None
        p = self.base + self.start_uni
        lut = p
        while True:
            p += self._word(d, lut)
            e = self._word(d, lut + 2)
            lut += 4
            if not (e < enc):
                break
        while True:
            e = (d[p] << 8) | d[p + 1]
            if e == 0:
                return None
            if e == enc:
                return p + 3
            p += d[p + 2]

    def glyph(self, enc):
        """返回 (w, h, x, y, delta_x, 像素集合) 或 None"""
        gd = self.glyph_data(enc)
        if gd is None:
            return None
        br = BitReader(self.data, gd)
        w = br.unsigned(self.bw)
        h = br.unsigned(self.bh)
        x = br.signed(self.bx)
        y = br.signed(self.by)
        dx = br.signed(self.bd)
        px = set()
        if w > 0:
            lx = ly = 0
            while True:
                a = br.unsigned(self.bits_per_0)
                b = br.unsigned(self.bits_per_1)
                while True:
                    lx, ly = _run(px, w, a, lx, ly, False)
                    lx, ly = _run(px, w, b, lx, ly, True)
                    if br.unsigned(1) == 0:
                        break
                if ly >= h:
                    break
        return (w, h, x, y, dx, px)


def _run(px, w, cnt, lx, ly, fill):
    while cnt > 0:
        rem = w - lx
        cur = rem if cnt >= rem else cnt
        if fill:
            for i in range(cur):
                px.add((lx + i, ly))
        if cnt < rem:
            lx += cnt
            cnt = 0
        else:
            cnt -= rem
            lx = 0
            ly += 1
    return lx, ly


class BitReader:
    def __init__(self, data, ptr):
        self.data = data
        self.ptr = ptr
        self.bit = 0

    def unsigned(self, cnt):
        if cnt == 0:
            return 0
        val = self.data[self.ptr] >> self.bit
        bitpos = self.bit + cnt
        if bitpos >= 8:
            s = 8 - self.bit
            self.ptr += 1
            val |= self.data[self.ptr] << s
            bitpos -= 8
        val &= (1 << cnt) - 1
        self.bit = bitpos
        return val

    def signed(self, cnt):
        if cnt == 0:
            return 0
        v = self.unsigned(cnt)
        return Font._s8((v - (1 << (cnt - 1))) & 0xFF)


def _utf8_codepoints(s):
    return [ord(c) for c in s]


class Canvas:
    W, H = 128, 64

    def __init__(self):
        self.px = [[0] * self.W for _ in range(self.H)]
        self.font = None

    def clear(self):
        self.px = [[0] * self.W for _ in range(self.H)]

    def set_font(self, f):
        self.font = f

    def draw_box(self, x, y, w, h):
        for yy in range(max(0, y), min(self.H, y + h)):
            for xx in range(max(0, x), min(self.W, x + w)):
                self.px[yy][xx] = 1

    def text(self, x, y, s, color=1):
        """等价于 u8g2 drawUTF8(x, y, s)：y 是基线，color=0 用于反白（透明模式）"""
        f = self.font
        for cp in _utf8_codepoints(s):
            g = f.glyph(cp)
            if g is None:
                continue
            w, h, gx, gy, dx, px = g
            if w > 0:
                ox = x + gx
                oy = y - (h + gy)
                for (lx, ly) in px:
                    xx, yy = ox + lx, oy + ly
                    if 0 <= xx < self.W and 0 <= yy < self.H:
                        self.px[yy][xx] = color
            x += dx
        return x

    def text_width(self, s):
        f = self.font
        total = 0
        for cp in _utf8_codepoints(s):
            g = f.glyph(cp)
            if g:
                total += g[4]
        return total

    def save(self, path, scale=4):
        from PIL import Image, ImageDraw
        img = Image.new("RGB", (self.W * scale, self.H * scale), (0, 0, 0))
        d = ImageDraw.Draw(img)
        for yy in range(self.H):
            for xx in range(self.W):
                if self.px[yy][xx]:
                    d.rectangle([xx * scale, yy * scale, xx * scale + scale - 1, yy * scale + scale - 1],
                                fill=(255, 255, 255))
        img.save(path)
        return img
