"""uirender.bin (from test/uirender.c) -> a PNG of the OLED frames and rings.

    python uirender.py <uirender.bin> <out.png>
"""
import math
import sys

from PIL import Image, ImageDraw

FB, LEDS = 1024, 16 * 16 * 3
NAMES = ["grid", "turned: bipolar (from the scene)", "turned: custom -12.0..+12.0 dB, bipolar",
         "turned: long label + long value", "turned: plain 0-127", "Shift: pages",
         "grid, LED 40% / background 0%", "grid, LED 100% / background 60%",
         "turned: swap knob on Dest 2 (label 2)", "grid: knob 8 on Dest 2 shows label 2",
         "looper: armed; K1 recording, K3 looped, K6 count-in (Fixed)", "pages: Capt reads End, Play on",
         "pages: hold Capt 1 s = clear all loops?", "Hold menu (Shift held): knobs 1-8, Mode touched",
         "Hold menu: knobs 9-16 (Fixed Sync), Len touched", "looper: capture off, stopped",
         "turned: transport icon in the corner", "turned: icon left of the SWAP tag",
         "Snapshot knob 15, Random knob 16; only A stored", "Morph turned: no B yet",
         "Morph at 37 % (A and B stored)", "Random turned: amount", "Random held + turned: glide",
         "Morph held: snapshot members (2, 4 out)", "Morph held + turned right: release stores B",
         "Random held: members (4, 10 out)", "presets: 3 loaded, 6 highlighted (CC 113)",
         "presets from Prst", "pages: Prst lit", "remote morph (CC 115)",
         "remote Random amount, page 2", "remote store A: flash", "grid: short labels Fold, SIZE",
         "presets named: Verse loaded, Drop highlighted, Outro empty", "screensaver", "screensaver +4.7 s", "screensaver +9.4 s",
         "remote Random hold (CC 117): members", "remote Snapshot hold (CC 116), page 2",
         "K1 dark grey, K2 black; bipolar at the CW end", "bipolar at the CCW end", "bipolar centred: none lit",
         "bipolar one step up: LED 8", "K1 at 0: none; K2 at the top: all 16", "K1 one step up: LED 0; K2 one down: 15",
         "Steps: K1 5 states at 3 (LEDs 6-8, split bar), K2 2 states on", "Steps: K1 first state, K2 off",
         "edit: knob 3's list, cursor on Colour", "edit: Dest 1, changing Max", "edit: custom display, scrolled",
         "edit: the label, 4th character turned", "edit: the scene's list",
         "morph header at 100.0%", "morph header at 05.5%",
         "turned: Live dB, -36 .. 0 dB, halfway", "turned: Live dB from -inf, at the bottom",
         "edit: Live dB, Min / Max / Anchor in dB"]
S = 4                      # OLED scale
RING, PITCH = 26, 64       # ring radius, spacing


def oled(fb):
    im = Image.new("RGB", (128 * S, 64 * S), (8, 8, 10))
    d = ImageDraw.Draw(im)
    for y in range(64):
        for x in range(128):
            if fb[(y >> 3) * 128 + x] >> (y & 7) & 1:
                d.rectangle([x * S, y * S, x * S + S - 2, y * S + S - 2], fill=(225, 235, 255))
    return im


def rings(leds):
    im = Image.new("RGB", (4 * PITCH, 4 * PITCH), (18, 18, 20))
    d = ImageDraw.Draw(im)
    for r in range(16):
        cx, cy = (r % 4) * PITCH + PITCH // 2, (r // 4) * PITCH + PITCH // 2
        d.ellipse([cx - 14, cy - 14, cx + 14, cy + 14], fill=(40, 40, 44))
        for i in range(16):
            a = math.radians(120 + 20 * i)       # LED 0 at 7 o'clock, clockwise to LED 15 at 5
            x, y = cx + RING * math.cos(a), cy + RING * math.sin(a)
            o = 3 * (r * 16 + i)
            # LED drive is linear light: show it in sRGB
            c = tuple(int(round(255 * (min(v, 85) / 85) ** (1 / 2.2))) for v in leds[o:o + 3])
            d.ellipse([x - 3.5, y - 3.5, x + 3.5, y + 3.5], fill=c if any(leds[o:o + 3]) else (30, 30, 32))
    return im


def main(src, dst):
    data = open(src, "rb").read()
    n = len(data) // (FB + LEDS)
    pad, cap = 12, 18
    fw, fh = 128 * S + pad + 4 * PITCH, 64 * S
    cols = 2
    rows = (n + cols - 1) // cols
    sheet = Image.new("RGB", (cols * (fw + 2 * pad), rows * (fh + cap + 2 * pad)), (0, 0, 0))
    d = ImageDraw.Draw(sheet)
    for k in range(n):
        rec = data[k * (FB + LEDS):(k + 1) * (FB + LEDS)]
        x0 = (k % cols) * (fw + 2 * pad) + pad
        y0 = (k // cols) * (fh + cap + 2 * pad) + pad
        d.text((x0, y0), f"{k}: {NAMES[k] if k < len(NAMES) else ''}", fill=(200, 200, 200))
        sheet.paste(oled(rec[:FB]), (x0, y0 + cap))
        sheet.paste(rings(rec[FB:]), (x0 + 128 * S + pad, y0 + cap))
    sheet.save(dst)
    print(f"uirender: {n} frames -> {dst}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
