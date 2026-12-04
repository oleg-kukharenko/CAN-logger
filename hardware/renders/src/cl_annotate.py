# CAN logger annotated hardware image.
# usage: cl_annotate.py hero.png rear.png open.png pos.json out.png
import json, sys, math
from PIL import Image, ImageDraw, ImageFont

HERO, REAR, OPEN, ENDS, POSF, OUT = sys.argv[1:7]
F = "/usr/share/fonts/truetype/dejavu/"
def font(sz, bold=False): return ImageFont.truetype(F + ("DejaVuSans-Bold.ttf" if bold else "DejaVuSans.ttf"), sz)
def anchors(png): return json.load(open(png.rsplit(".", 1)[0] + "_anchors.json"))

T = {
  "title": "Dual-bus CAN logger: hardware",
  "sub": "Raspberry Pi Zero 2 W · 2 × CAN 2.0B, two nodes per bus · logger or bench generator · Wi-Fi to the phone",
  # hero
  "led": "Status LED",
  "can": "CAN 1 / CAN 2: M12 locking receptacles",
  "h1": "Bus 1 harness: twisted pair\nto SAE J1939 9-pin plug",
  "h2": "Bus 2 harness: twisted pair\nto SAE J1962 (OBD-II) plug",
  "ble": "2.4 GHz antenna: Wi-Fi",
  "case": "Case 160 × 122 × 72 mm\nprototype: off-the-shelf aluminium enclosure",
  # open
  "o_title": "Inside",
  "pi": "Raspberry Pi Zero 2 W\n+ 2-channel CAN HAT (stacked)",
  "mcp": "2 × MCP2515 + TJA1050\nSPI-CAN modules",
  "o_lte": "Space for the optional\nLTE Cat-1 module (A7670E)",
  "dcdc": "DC/DC 9–36 V → 5 V",
  "bms": "4S BMS",
  "bat": "Battery compartment\n4 × 18650 Li-ion, 4S = 16.8 V",
  "rail": "Card rails along the side walls",
  # rear
  "r_title": "Rear panel, LTE option fitted",
  "btn": "Power button\n16 mm, illuminated",
  "pwr": "Power input 9–36 V\nGX12 locking connector",
  "lte": "LTE antenna on SMA (option)\nbase version: port closed with a cap",
  "e_title": "Vehicle connectors",
  "j39": "SAE J1939 9-pin, Deutsch HD16 type\ntrucks, buses: CAN-H pin C, CAN-L pin D",
  "j62": "SAE J1962 16-pin (OBD-II)\ncars, vans: CAN-H pin 6, CAN-L pin 14",
  # specs
  "h_bus": "Buses",
  "f_bus": ["2 × CAN 2.0B: J1939 (250/500 kbit/s) and OBD-II (500 kbit/s)",
            "Two nodes on each bus: CAN HAT channel + MCP2515 module",
            "Termination removed: joins a terminated backbone as a stub",
            "Listens on a vehicle; bounded J1939 requests only",
            "Generator mode: traffic and ECU replies on both buses"],
  "h_pwr": "Power and links",
  "f_pwr": ["9–36 V vehicle supply → DC/DC 5 V",
            "4S Li-ion pack with BMS: over 4 h measured (worn pack)",
            "Wi-Fi to the phone: status, live frames, files, modes",
            "Mode set in YAML, switched from the phone app",
            "LTE Cat-1 (A7670E): designed in the model, not built"],
}

W = 2400; RH = 1500
ACC = (255, 176, 32); ACC2 = (64, 170, 255); TXT = (242, 245, 249); MUT = (196, 202, 210)
POS = json.load(open(POSF))
TOP = 150; OPEN_H = 80 + 1500; LOW = 30 + 70 + 694 + 60 + 66 + 5 * 42 + 50
img = Image.new("RGB", (W, TOP + RH + OPEN_H + LOW), (58, 64, 72))
d = ImageDraw.Draw(img, "RGBA")

# ---------- title with a small bus glyph (logo style) ----------
def glyph(x, y, s):
    g = Image.new("RGBA", (s * 4, s * 4), (0, 0, 0, 0)); gd = ImageDraw.Draw(g); k = 4
    gd.ellipse((0, 0, s * k - 1, s * k - 1), fill=(222, 234, 246, 255))
    for i, (yy, col) in enumerate([(0.38, (46, 116, 181, 255)), (0.62, (140, 182, 224, 255))]):
        gd.rounded_rectangle((0.2 * s * k, yy * s * k - 0.035 * s * k, 0.8 * s * k, yy * s * k + 0.035 * s * k), radius=6, fill=col)
    for xx, yy in [(0.33, 0.38), (0.55, 0.38), (0.42, 0.62), (0.66, 0.62)]:
        cx, cy = xx * s * k, yy * s * k; r = 0.075 * s * k
        gd.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(46, 116, 181, 255), outline=(222, 234, 246, 255), width=6)
    img.paste(g.resize((s, s), Image.LANCZOS), (x, y), g.resize((s, s), Image.LANCZOS))
glyph(52, 22, 104)
d.text((176, 28), T["title"], font=font(54, True), fill=TXT)
d.text((178, 96), T["sub"], font=font(28), fill=MUT)

def box(x, y, text, f, col, pad=14, fill=(46, 51, 58, 235)):
    bb = d.multiline_textbbox((x, y), text, font=f, spacing=6)
    r = (bb[0] - pad, bb[1] - pad, bb[2] + pad, bb[3] + pad)
    d.rounded_rectangle(r, radius=10, fill=fill, outline=col + (255,), width=2)
    d.multiline_text((x, y), text, font=f, fill=TXT, spacing=6)
    return r
def callout(text, a, off, col, f, area, leader=True):
    x0, y0, x1, y1 = area
    ax, ay = a
    tw = d.multiline_textbbox((0, 0), text, font=f, spacing=6)
    w, hh = tw[2] - tw[0], tw[3] - tw[1]
    lx, ly = ax + off[0], ay + off[1]
    bx = lx - w if off[0] < 0 else lx
    by = ly - hh / 2
    bx = max(x0 + 30, min(x1 - w - 30, bx)); by = max(y0 + 20, min(y1 - hh - 20, by))
    r = box(bx, by, text, f, col)
    if leader:
        ex = r[2] if ax > r[2] else (r[0] if ax < r[0] else ax)
        ey = r[3] if ay > r[3] else (r[1] if ay < r[1] else (r[1] + r[3]) / 2)
        d.line([(ex, ey), (ax, ay)], fill=col + (255,), width=3)
        d.ellipse((ax - 9, ay - 9, ax + 9, ay + 9), outline=col + (255,), width=3, fill=(0, 0, 0, 120))
def place(png, x, y, w, h):
    im = Image.open(png).convert("RGB"); s = w / im.width
    img.paste(im.resize((w, h), Image.LANCZOS), (x, y))
    return {k: (x + v[0] * s, y + v[1] * s) for k, v in anchors(png).items()}
def section(y, title, col):
    d.rectangle((60, y, 68, y + 46), fill=col)
    d.text((84, y), title, font=font(38, True), fill=TXT)

# ---------- hero ----------
a = place(HERO, 0, TOP, W, RH); area = (0, TOP, W, TOP + RH)
for k, off in POS["hero"].items():
    callout(T["can" if k == "can2" else k], a[k], off, ACC, font(28), area)
# the CAN callout points at both receptacles
r1 = a["can1"]; r2 = a["can2"]
d.ellipse((r1[0] - 9, r1[1] - 9, r1[0] + 9, r1[1] + 9), outline=ACC + (255,), width=3, fill=(0, 0, 0, 120))
d.line([(r1[0] + 9, r1[1]), (r2[0] - 9, r2[1])], fill=ACC + (255,), width=3)

# ---------- open view ----------
y0 = TOP + RH + 30
section(y0, T["o_title"], ACC2)
a = place(OPEN, 0, y0 + 80, W, RH); area = (0, y0 + 80, W, y0 + 80 + RH)
for k, off in POS["open"].items():
    callout(T["o_lte" if k == "lte" else k], a[k], off, ACC2, font(28), area)
m1 = a["mcp"]; m2 = a["mcp2"]
d.line([m1, m2], fill=ACC2 + (255,), width=3)
d.ellipse((m2[0] - 9, m2[1] - 9, m2[0] + 9, m2[1] + 9), outline=ACC2 + (255,), width=3, fill=(0, 0, 0, 120))

# ---------- rear view + vehicle connectors ----------
y1 = y0 + OPEN_H + 30
tw_ = (W - 180) // 2; th_ = int(tw_ * 0.625)
for i, (png, key, title, col) in enumerate([(REAR, "rear", T["r_title"], ACC), (ENDS, "ends", T["e_title"], ACC2)]):
    x = 60 + i * (tw_ + 60)
    d.rectangle((x, y1, x + 8, y1 + 46), fill=col); d.text((x + 24, y1), title, font=font(38, True), fill=TXT)
    a = place(png, x, y1 + 70, tw_, th_)
    d.rounded_rectangle((x - 1, y1 + 69, x + tw_ + 1, y1 + 70 + th_ + 1), radius=6, outline=(110, 118, 128), width=2)
    for k, off in POS[key].items():
        callout(T[k], a[k], off, col, font(24), (x, y1 + 70, x + tw_, y1 + 70 + th_))
# ---------- specs ----------
y2 = y1 + 70 + th_ + 60
colw = (W - 180) // 2
for i, (h, items, col) in enumerate([(T["h_bus"], T["f_bus"], ACC2), (T["h_pwr"], T["f_pwr"], ACC)]):
    x = 60 + i * (colw + 60); yy = y2
    d.rectangle((x, yy, x + 8, yy + 44), fill=col)
    d.text((x + 24, yy - 2), h, font=font(36, True), fill=TXT)
    yy += 66
    for it in items:
        d.text((x + 24, yy), "•  " + it, font=font(27), fill=TXT); yy += 42
img.save(OUT, optimize=True)
print("saved", OUT, img.size)
