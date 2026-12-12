# -*- coding: utf-8 -*-
"""接线图：ESP32-S3 + OLED + 2 按键"""
from PIL import Image, ImageDraw, ImageFont

W, H = 1240, 860
OUT = r"D:\arduino_documents\iot1\wiring.png"

BG = (246, 247, 250)
DARK = (28, 33, 43)
GRAY = (120, 130, 148)

F_BIG = ImageFont.truetype("C:/Windows/Fonts/msyhbd.ttc", 30)
F_CN = ImageFont.truetype("C:/Windows/Fonts/msyh.ttc", 21)
F_PIN = ImageFont.truetype("C:/Windows/Fonts/consolab.ttf", 22)
F_SM = ImageFont.truetype("C:/Windows/Fonts/msyh.ttc", 18)

img = Image.new("RGB", (W, H), BG)
d = ImageDraw.Draw(img)

d.text((60, 26), "ESP32-S3 + OLED + 2 按键", font=F_BIG, fill=DARK)
d.text((62, 72), "I2C 8/9 · 按键 1/2 接地 · 状态灯 GPIO48（板载）", font=F_SM, fill=GRAY)

# ---------------- board ----------------
bx0, by0, bx1, by1 = 90, 130, 420, 740
d.rounded_rectangle([bx0, by0, bx1, by1], radius=20, fill=DARK, outline=(90, 100, 120), width=2)
d.text((bx0 + 26, by0 + 24), "ESP32-S3", font=F_CN, fill=(255, 255, 255))
d.text((bx0 + 26, by0 + 56), "N16R8 DevKit", font=F_SM, fill=(150, 160, 180))
d.rounded_rectangle([bx0 + 250, by0 - 14, bx0 + 320, by0 + 6], radius=5, fill=(150, 155, 165))
d.rounded_rectangle([bx0 + 20, by1 - 84, bx0 + 104, by1 - 22], radius=8, fill=(45, 52, 66))
d.text((bx0 + 34, by1 - 68), "ANT", font=F_SM, fill=(120, 130, 150))

pins = [("3V3", 200), ("GND", 270), ("GPIO8", 340), ("GPIO9", 410),
        ("GPIO1", 560), ("GPIO2", 655)]
for name, y in pins:
    d.rounded_rectangle([bx1 - 4, y - 12, bx1 + 22, y + 12], radius=4, fill=(205, 170, 60))
    d.text((bx1 - 22, y), name, font=F_PIN, fill=(230, 235, 245), anchor="rm")

# ---------------- OLED ----------------
ox0, oy0, ox1, oy1 = 800, 150, 1170, 470
d.rounded_rectangle([ox0, oy0, ox1, oy1], radius=16, fill=(35, 39, 48), outline=(95, 105, 125), width=2)
d.rounded_rectangle([ox0 + 118, oy0 + 24, ox1 - 24, oy0 + 214], radius=6, fill=(8, 10, 14), outline=(70, 78, 92), width=2)
d.text((ox0 + 118, oy1 - 44), "0.96\" OLED", font=F_CN, fill=(235, 240, 250), anchor="lm")
d.text((ox0 + 118, oy1 - 16), "SSD1306  128x64  I2C", font=F_SM, fill=(140, 150, 170), anchor="lm")

opins = [("VCC", 210), ("GND", 280), ("SDA", 350), ("SCL", 420)]
for name, y in opins:
    d.rounded_rectangle([ox0 - 20, y - 12, ox0 + 4, y + 12], radius=4, fill=(205, 170, 60))
    d.text((ox0 + 22, y), name, font=F_PIN, fill=(230, 235, 245), anchor="lm")

# ---------------- wires to OLED ----------------
COL = {"VCC": (225, 62, 62), "GND": (55, 55, 62), "SDA": (55, 110, 235), "SCL": (40, 170, 115)}
route = {"VCC": 200, "GND": 270, "SDA": 340, "SCL": 410}
dst = {"VCC": 210, "GND": 280, "SDA": 350, "SCL": 420}
for i, name in enumerate(["VCC", "GND", "SDA", "SCL"]):
    y1, y2 = route[name], dst[name]
    mx = 590 + i * 24
    pts = [(bx1 + 22, y1), (mx, y1), (mx, y2), (ox0 - 20, y2)]
    d.line(pts, fill=COL[name], width=7, joint="curve")
    for p in pts:
        d.ellipse([p[0] - 5, p[1] - 5, p[0] + 5, p[1] + 5], fill=COL[name])

# ---------------- buttons ----------------
def gnd_symbol(x, y, color=(70, 70, 78)):
    d.line([(x, y), (x, y + 14)], fill=color, width=4)
    for i, w in enumerate((22, 14, 7)):
        d.line([(x - w, y + 14 + i * 6), (x + w, y + 14 + i * 6)], fill=color, width=4)
    d.text((x + 30, y + 18), "GND", font=F_SM, fill=(90, 96, 110))

def button(label, y, pin_y, color):
    x0, x1 = 830, 960
    y0, y1 = y - 26, y + 26
    d.rounded_rectangle([x0, y0, x1, y1], radius=10, fill=(246, 248, 252),
                        outline=(150, 158, 172), width=2)
    d.text(((x0 + x1) // 2, y), label, font=F_CN, fill=DARK, anchor="mm")
    # 左侧引脚 -> 板子
    d.line([(bx1 + 22, pin_y), (x0 - 22, pin_y), (x0 - 22, y), (x0, y)],
           fill=color, width=7, joint="curve")
    for p in [(bx1 + 22, pin_y), (x0 - 22, pin_y), (x0 - 22, y)]:
        d.ellipse([p[0] - 5, p[1] - 5, p[0] + 5, p[1] + 5], fill=color)
    # 右侧引脚 -> GND
    d.line([(x1, y), (x1 + 26, y)], fill=color, width=7)
    gnd_symbol(x1 + 26, y)

button("按键 A", 560, 560, (200, 120, 40))
button("按键 B", 655, 655, (150, 90, 190))
d.text((bx1 + 40, 500), "另一端统一接 GND，用内部上拉", font=F_SM, fill=GRAY)

# ---------------- legend ----------------
ly = 800
d.text((60, ly - 12), "对应关系：", font=F_SM, fill=GRAY)
x = 150
for label, color in [("3V3 → VCC", COL["VCC"]), ("GND → GND", COL["GND"]),
                     ("GPIO8 → SDA", COL["SDA"]), ("GPIO9 → SCL", COL["SCL"]),
                     ("GPIO1/2 → 按键", (190, 105, 35))]:
    d.rounded_rectangle([x, ly - 9, x + 26, ly + 9], radius=5, fill=color)
    d.text((x + 36, ly), label, font=F_SM, fill=DARK, anchor="lm")
    x += 212

img.save(OUT)
print("saved", OUT, img.size)
