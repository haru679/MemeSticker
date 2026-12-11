# ============================================================
#  make_from_works.py — 作品の中にある画像から、起動演出のステッカーを作る
#  しゃもじ猫（本体の絵）・自分の作品の絵・各プラグインのアイコンに白いフチを付けて、ステッカーにする。
#  最初に貼る数枚（作品の顔）は自分の作品の物だけ。他の人のプラグインのアイコンは、敷き詰める方にだけ混ぜる。
#  tools\src の画像は、自分で撮った写真から被写体を切り抜いた物（背景を消す道具を使用。ブロッコリーは縦に起こした）。
#  ネギウオは起動演出の、ブロッコリーはチュートリアルのアイコンにもしている。
#  作り直す時は（リポジトリの一番上で）：
#    python plugins/BootIntro/tools/make_from_works.py
#  元の画像を描き直したら、これを流し直せば起動演出にも反映される（Pillow が要る）。
# ============================================================
import os, sys
from PIL import Image, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, '..', '..', '..')
PKG = os.path.join(HERE, '..', 'data', 'boot', 'packages')

def src(rel):
    return os.path.join(ROOT, rel)

def load(path):
    im = Image.open(path).convert('RGBA')
    im.putalpha(im.getchannel('A').point(lambda v: v if v > 60 else 0))   # 薄いにじみは捨てる（フチの外に残るため）
    return im.crop(im.getbbox())

def fit(im, inner, pixel):
    s = inner / max(im.size)
    size = (max(1, round(im.width * s)), max(1, round(im.height * s)))
    return im.resize(size, Image.NEAREST if pixel else Image.LANCZOS)   # ドット絵はぼかさない

def finish(im, mask, pad, dst):
    out = Image.new('RGBA', mask.size, (255, 255, 255, 0))
    out.putalpha(mask.filter(ImageFilter.GaussianBlur(1.2)))
    out.alpha_composite(im, (pad, pad))
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    out.save(dst)

def cut(path, dst, longside, border, pixel=False):
    # 形に沿ったフチ（アイコンのように、まとまった形の物）
    im = fit(load(path), longside - 2 * border, pixel)
    mask = Image.new('L', (im.width + 2 * border, im.height + 2 * border), 0)
    mask.paste(im.getchannel('A').point(lambda v: 255 if v > 60 else 0), (border, border))
    for _ in range(border // 4): mask = mask.filter(ImageFilter.MaxFilter(9))
    finish(im, mask, border, dst)

def keep(path, dst, longside):
    # もうフチが付いている物は、切り抜いて大きさを合わせるだけ
    im = fit(load(path), longside, False)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    im.save(dst)

def blob(path, dst, longside, pad, blur, pixel=False):
    # ふくらんだフチ（細かい物・離れた部品がある物を、1枚のステッカーにまとめる）
    im = fit(load(path), longside - 2 * pad, pixel)
    mask = Image.new('L', (im.width + 2 * pad, im.height + 2 * pad), 0)
    mask.paste(im.getchannel('A').point(lambda v: 255 if v > 20 else 0), (pad, pad))
    mask = mask.filter(ImageFilter.MaxFilter(15)).filter(ImageFilter.GaussianBlur(blur)).point(lambda v: 255 if v > 10 else 0)
    finish(im, mask, pad, dst)

S = os.path.join(PKG, 'sticker_dive')
# ロゴの横の全身の猫
cut(src('plugins/WordShot/data/assets/syamojineko.png'), os.path.join(S, 'logo', 'cat_full.png'), 900, 22)
# 最初に貼る4枚（package.json の first）。作品の顔なので、全部自作の物
cut(src('plugins/WordShot/data/assets/syamojineko.png'), os.path.join(S, 'first', 'cat.png'), 512, 16)
blob(src('plugins/WordShot/data/assets/魔法使い32ドット.png'), os.path.join(S, 'first', 'wordshot_player.png'), 512, 40, 22, pixel=True)
cut(os.path.join(HERE, 'src', 'negiuo.png'), os.path.join(S, 'first', 'negiuo.png'), 640, 18)
cut(os.path.join(HERE, 'src', 'broccoli_upright.png'), os.path.join(S, 'first', 'broccoli.png'), 512, 16)
# 敷き詰める方：最初の数枚以外のプラグインのアイコンと、基盤の既定のアイコン（ランダムに選ばれる）。
# 色の図形（gen_images.py）も混ざる。自分で足したい画像は fill に置けば、同じように混ざる
cut(src('host/data/assets/default_icon.png'), os.path.join(S, 'fill', 'icon_base.png'), 384, 12)
blob(src('plugins/DataDiver/data/assets/icon.png'), os.path.join(S, 'fill', 'icon_datadiver.png'), 384, 44, 26)
blob(src('plugins/WordShot/data/assets/icon.png'), os.path.join(S, 'fill', 'icon_wordshot.png'), 384, 44, 18, pixel=True)
cut(src('plugins/ShieldGuard/data/assets/icon.png'), os.path.join(S, 'fill', 'icon_shield.png'), 384, 12)
cut(src('plugins/StickerPlugin/data/assets/icon.png'), os.path.join(S, 'fill', 'icon_sticker.png'), 384, 12)
cut(src('release/MemeSticker/plugins/CaveDig/assets/icon.png'), os.path.join(S, 'fill', 'icon_cavedig.png'), 384, 12, pixel=True)
cut(src('release/MemeSticker/plugins/CrackAndCollect/assets/icon.png'), os.path.join(S, 'fill', 'icon_crack.png'), 384, 12)
blob(src('plugins/SniperPlugin/data/assets/icon.png'), os.path.join(S, 'fill', 'icon_sniper.png'), 384, 40, 20)
# badge（自動起動・再起動）の猫。高解像度の画面でもぼけない大きさ
cut(src('plugins/StickerPlugin/data/assets/icon.png'), os.path.join(PKG, 'badge', 'icon.png'), 192, 8)
print('done')
