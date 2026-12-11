# ============================================================
#  gen_images.py — 起動演出の仮の画像を作る（stickers と badge の2つの演出の分）
#  全部ここで描いた自作。作り直す時は：
#    python gen_images.py   （Pillow と numpy が要る）
#  色の図形のステッカー・ロゴの文字・部品を作る。作品の画像から作る物は make_from_works.py。
#  図形は、敷き詰める画像の種類を増やすために、プラグインのアイコンと混ぜている。
# ============================================================
import os, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'data', 'boot', 'packages')
FONT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, '..', '..', '..', 'host', 'data', 'assets', 'NotoSansJP-VariableFont_wght.ttf')
SS = 4   # 大きく描いて縮める（ふちを滑らかに）
COLORS = [(239, 90, 76), (244, 196, 48), (47, 128, 237)]

def font(px, weight='Bold'):
    f = ImageFont.truetype(FONT, px)
    try: f.set_variation_by_name(weight)
    except Exception: pass
    return f

def shape_mask(kind, size, inset):
    """白いふちも含めた形（size 四方の中）。inset だけ内側に描く"""
    m = Image.new('L', (size, size), 0); d = ImageDraw.Draw(m)
    a, b = inset, size - inset
    if kind == 'rect':
        d.rounded_rectangle([a, a, b, b], radius=(b - a) * 0.18, fill=255)
    elif kind == 'circ':
        d.ellipse([a, a, b, b], fill=255)
    else:
        h = b - a; cx = size / 2
        pts = [(cx, a), (b, a + h * 0.92), (a, a + h * 0.92)]
        d.polygon(pts, fill=255)
        m = m.filter(ImageFilter.MaxFilter(1))
    return m

def round_corners(mask, r):
    # 三角の角を丸める：少しぼかしてから二値に戻す
    return mask.filter(ImageFilter.GaussianBlur(r)).point(lambda v: 255 if v > 128 else 0)

def sticker(kind, color, px=256):
    S = px * SS
    border = int(S * 0.055)
    outer = shape_mask(kind, S, int(S * 0.02))
    inner = shape_mask(kind, S, int(S * 0.02) + border)
    if kind == 'tri':
        outer = round_corners(outer, S * 0.02); inner = round_corners(inner, S * 0.012)
        outer = outer.filter(ImageFilter.MaxFilter(1))
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    white = Image.new('RGBA', (S, S), (255, 255, 255, 255))
    img.paste(white, (0, 0), outer)
    # 色の面に斜めの光（左上が明るく、右下が少し暗い）
    y, x = np.mgrid[0:S, 0:S].astype(np.float32) / S
    g = (x + y) / 2
    light = np.clip(0.38 * (1 - g / 0.45), 0, None) - np.clip((g - 0.45) / 0.55, 0, 1) * 0.14
    rgb = np.array(color, np.float32)[None, None, :]
    col = np.where(light[..., None] > 0, rgb + (255 - rgb) * light[..., None], rgb * (1 + light[..., None]))
    face = Image.fromarray(np.clip(col, 0, 255).astype(np.uint8), 'RGB').convert('RGBA')
    img.paste(face, (0, 0), inner)
    img = img.resize((px, px), Image.LANCZOS)
    return img.crop(img.getbbox())

def placeholder(w, h, label, sub=None, plate=True):
    """しゃもじ猫の仮の枠（白いふち＋点線＋文字）"""
    W, H = w * SS, h * SS
    img = Image.new('RGBA', (W, H), (0, 0, 0, 0)); d = ImageDraw.Draw(img)
    r = min(W, H) * 0.17
    if plate: d.rounded_rectangle([0, 0, W - 1, H - 1], radius=r, fill=(255, 255, 255, 255))
    p = int(min(W, H) * 0.07)
    d.rounded_rectangle([p, p, W - 1 - p, H - 1 - p], radius=r * 0.7, fill=(236, 235, 230, 255))
    # 点線のふち
    dash, gap, lw = int(min(W, H) * 0.06), int(min(W, H) * 0.045), max(2, int(min(W, H) * 0.022))
    q = p + lw * 2
    for x0 in range(q, W - q, dash + gap):
        d.line([(x0, q), (min(x0 + dash, W - q), q)], fill=(143, 140, 132, 255), width=lw)
        d.line([(x0, H - q), (min(x0 + dash, W - q), H - q)], fill=(143, 140, 132, 255), width=lw)
    for y0 in range(q, H - q, dash + gap):
        d.line([(q, y0), (q, min(y0 + dash, H - q))], fill=(143, 140, 132, 255), width=lw)
        d.line([(W - q, y0), (W - q, min(y0 + dash, H - q))], fill=(143, 140, 132, 255), width=lw)
    f = font(int(min(W, H) * (0.15 if len(label) > 2 else 0.42)))
    d.text((W / 2, H / 2 - (min(W, H) * 0.06 if sub else 0)), label, font=f, fill=(95, 92, 85, 255), anchor='mm')
    if sub:
        d.text((W / 2, H / 2 + min(W, H) * 0.12), sub, font=font(int(min(W, H) * 0.09), 'Medium'), fill=(95, 92, 85, 255), anchor='mm')
    return img.resize((w, h), Image.LANCZOS)

def word(text, px=150):
    f = font(px * SS, 'ExtraBold')
    stroke = int(px * SS * 0.12)
    tmp = Image.new('RGBA', (1, 1)); bb = ImageDraw.Draw(tmp).textbbox((0, 0), text, font=f, stroke_width=stroke)
    W, H = bb[2] - bb[0] + stroke * 2, bb[3] - bb[1] + stroke * 2
    img = Image.new('RGBA', (W, H), (0, 0, 0, 0)); d = ImageDraw.Draw(img)
    d.text((stroke - bb[0], stroke - bb[1]), text, font=f, fill=(35, 37, 41, 255), stroke_width=stroke, stroke_fill=(255, 255, 255, 255))
    img = img.resize((W // SS, H // SS), Image.LANCZOS)
    return img.crop(img.getbbox())

def disc(px=128):
    S = px * SS; img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(img).ellipse([0, 0, S - 1, S - 1], fill=(255, 255, 255, 255))
    return img.resize((px, px), Image.LANCZOS)

def streak(w=256, h=16):
    x = np.linspace(-1, 1, w)[None, :]; y = np.linspace(-1, 1, h)[:, None]
    a = np.clip(1 - np.abs(y) ** 2, 0, 1) * np.clip(1 - np.abs(x) ** 4, 0, 1)
    rgba = np.zeros((h, w, 4), np.uint8); rgba[..., :3] = 255; rgba[..., 3] = (a * 255).astype(np.uint8)
    return Image.fromarray(rgba, 'RGBA')

def save(img, rel):
    p = os.path.join(OUT, rel); os.makedirs(os.path.dirname(p), exist_ok=True); img.save(p)

# sticker_dive（手動起動の演出）
for kind in ('rect', 'circ', 'tri'):
    for i, c in enumerate(COLORS):
        save(sticker(kind, c), 'sticker_dive/fill/%s%d.png' % (kind, i))
save(word('MemeSticker'), 'sticker_dive/logo/word.png')
save(streak(), 'sticker_dive/parts/streak.png')
# badge（自動起動の演出）
save(disc(), 'badge/parts/disc.png')
print('done')
