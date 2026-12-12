# -*- coding: utf-8 -*-
"""按 iot1.ino 的绘制代码在 PC 上模拟出各个页面，4 倍放大拼成一张图"""
import sys
sys.path.insert(0, r"D:\arduino_documents\iot1\tools")
from oled_sim import Font, Canvas
from PIL import Image, ImageDraw

OUT = r"D:\arduino_documents\iot1\tools\ui_preview.png"
SCALE = 4

CN = Font("u8g2_font_wqy12_t_gb2312")
SM = Font("u8g2_font_6x10_tf")

TITLE_H = 13
ROW1, ROW2, ROW3 = 30, 43, 56


def title(c, txt):
    c.set_font(CN)
    c.draw_box(0, 0, 128, TITLE_H)
    w = c.text_width(txt)
    c.text((128 - w) // 2, TITLE_H - 3, txt, color=0)


def right(c, y, txt):
    c.text(126 - c.text_width(txt), y, txt)


def page_status(c, wifi=True, mqtt=True):
    title(c, "状态")
    c.set_font(CN)
    c.text(2, ROW1, "WiFi %s" % ("已连" if wifi else "断开"))
    c.set_font(SM)
    right(c, ROW1, "%d dBm" % -58)
    c.set_font(CN)
    c.text(2, ROW2, "MQTT %s" % ("在线" if mqtt else "离线"))
    c.set_font(SM)
    right(c, ROW2, "12s")
    c.set_font(CN)
    c.text(2, ROW3, "设备 %s" % "A1B2C3")
    c.set_font(SM)
    right(c, ROW3, "msg 0")


def page_msg(c, msgs):
    title(c, "消息")
    c.set_font(CN)
    if not msgs:
        c.text(40, ROW2, "暂无消息")
        return
    for i, m in enumerate(msgs[:3]):
        c.text(2, ROW1 + i * 13, m)


def page_menu(c, sel=0):
    title(c, "菜单")
    items = ["发送问候", "清空消息", "重启设备"]
    c.set_font(CN)
    for i, it in enumerate(items):
        y = ROW1 + i * 13
        if i == sel:
            c.draw_box(0, y - 11, 128, 13)
            c.text(6, y, it, color=0)
        else:
            c.text(6, y, it)


def page_ota(c, pct):
    title(c, "升级中")
    c.set_font(CN)
    c.text(2, ROW2, "正在下载固件")
    c.set_font(SM)
    right(c, ROW2, "%d%%" % pct)
    for y in range(ROW3 - 9, ROW3 + 2):
        for x in range(2, 126):
            if y in (ROW3 - 9, ROW3 + 1) or x in (2, 125):
                c.px[y][x] = 1
    if pct > 0:
        for y in range(ROW3 - 7, ROW3 - 1):
            for x in range(4, 4 + 120 * pct // 100):
                c.px[y][x] = 1


def page_boot(c):
    c.set_font(SM)
    c.text(13, 28, "DeepSeek IoT v0.1")
    c.text(10, 44, "connectingwifi...")


def main():
    builds = [
        lambda c: page_status(c),
        lambda c: page_status(c, wifi=False, mqtt=False),
        lambda c: page_msg(c, ["你好，我是设备", "手机上发的字长一点", "第三条"]),
        lambda c: page_msg(c, []),
        lambda c: page_menu(c, 0),
        lambda c: page_menu(c, 2),
        lambda c: page_ota(c, 0),
        lambda c: page_ota(c, 62),
    ]
    pages = []
    for build in builds:
        c = Canvas()
        build(c)
        pages.append(c)

    pad = 10
    w, h = Canvas.W * SCALE, Canvas.H * SCALE
    cols = 3
    rows = (len(pages) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * (w + pad) + pad, rows * (h + pad) + pad), (24, 26, 32))
    d = ImageDraw.Draw(sheet)
    for i, c in enumerate(pages):
        img = Image.new("RGB", (w, h), (0, 0, 0))
        dd = ImageDraw.Draw(img)
        for y in range(Canvas.H):
            for x in range(Canvas.W):
                if c.px[y][x]:
                    dd.rectangle([x * SCALE, y * SCALE, x * SCALE + SCALE - 1, y * SCALE + SCALE - 1],
                                 fill=(180, 230, 255))
        gx = pad + (i % cols) * (w + pad)
        gy = pad + (i // cols) * (h + pad)
        sheet.paste(img, (gx, gy))
        d.rectangle([gx - 1, gy - 1, gx + w, gy + h], outline=(70, 76, 90))
    sheet.save(OUT)
    print("saved", OUT, sheet.size)


if __name__ == "__main__":
    main()
