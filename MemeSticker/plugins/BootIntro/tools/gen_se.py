# ============================================================
#  gen_se.py — 起動演出の効果音（WAV）を作る
#  音は全部ここで合成した自作（素材の借り物なし）。ブラウザの試作（WebAudio）と同じ作り方。
#  作り直す時は：
#    python gen_se.py   （numpy が要る）
#
#  基盤の PlaySE は鳴らすだけで、高さ・左右・大きさを変えられない。そこで、貼る音は
#  高さ4段×左・中・右の12個を作っておき、プラグインが貼った位置と大きさで選ぶ。
#
#  貼る音 … スライムのような「ぺちょっ」を、OSのUI音のような合成音で（共鳴の強いフィルタを下へ掃く）
#  3音   … ロゴ・シンプル版で同じ3音（ソ・レ・ソ）を、こだまを控えめにした澄んだ音で
# ============================================================
import os, wave
import numpy as np

SR = 44100
PKG = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'data', 'boot', 'packages')
MOTIF = [783.99, 1174.66, 1567.98]
rng = np.random.default_rng(7)


class Mix:
    """長さ dur 秒のステレオの入れ物。音を時刻と左右を決めて足していく"""
    def __init__(self, dur):
        self.buf = np.zeros((2, int(SR * dur)))

    def add(self, x, t0, pan=0.0):
        i = int(SR * t0)
        if i >= self.buf.shape[1]: return
        x = x[:self.buf.shape[1] - i]
        a = (pan + 1) * np.pi / 4          # 左右の振り分け（真ん中で両方 0.707）
        self.buf[0, i:i + len(x)] += x * np.cos(a)
        self.buf[1, i:i + len(x)] += x * np.sin(a)


def env(n, a, pk, dec):
    """立ち上がり a 秒で pk まで、その後 dec 秒で消える（指数のカーブ）"""
    t = np.arange(n) / SR
    up = 0.0001 * (pk / 0.0001) ** np.clip(t / max(a, 1e-6), 0, 1)
    down = pk * (0.0001 / pk) ** np.clip((t - a) / dec, 0, 1)
    return np.where(t < a, up, down)


def sweep(n, f0, f1, ramp):
    """f0 から f1 へ ramp 秒かけて指数で動く周波数"""
    if not f1: return np.full(n, float(f0))
    t = np.arange(n) / SR
    return f0 * (f1 / f0) ** np.clip(t / ramp, 0, 1)


def osc(kind, f):
    ph = 2 * np.pi * np.cumsum(f) / SR
    if kind == 'sine': return np.sin(ph)
    if kind == 'square': return np.sign(np.sin(ph))
    if kind == 'triangle': return 2 / np.pi * np.arcsin(np.sin(ph))
    raise ValueError(kind)


def tone(kind, f0, f1, pk, a, dec, ramp=None):
    n = int(SR * (a + dec + 0.05))
    f = sweep(n, f0, f1, ramp if ramp else a + dec * 0.6)
    return osc(kind, f) * env(n, a, pk, dec)


def biquad(x, kind, freq, q):
    """周波数が時間で動くフィルタ（RBJ のクックブックの式）。freq は配列でもよい"""
    freq = np.broadcast_to(np.asarray(freq, float), x.shape)
    y = np.zeros_like(x); x1 = x2 = y1 = y2 = 0.0
    for i in range(len(x)):
        w = 2 * np.pi * min(freq[i], SR * 0.45) / SR
        cw, sw = np.cos(w), np.sin(w); al = sw / (2 * q)
        if kind == 'lowpass':   b0, b1, b2 = (1 - cw) / 2, 1 - cw, (1 - cw) / 2
        elif kind == 'highpass': b0, b1, b2 = (1 + cw) / 2, -(1 + cw), (1 + cw) / 2
        else:                    b0, b1, b2 = al, 0.0, -al
        a0, a1, a2 = 1 + al, -2 * cw, 1 - al
        v = (b0 * x[i] + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0
        x2, x1, y2, y1 = x1, x[i], y1, v
        y[i] = v
    return y


def noise(kind, f, q, pk, a, dec, f1=None, ramp=None):
    n = int(SR * (a + dec + 0.05))
    x = rng.uniform(-1, 1, n)
    fr = sweep(n, f, f1, ramp if ramp else a + dec) if f1 else f
    return biquad(x, kind, fr, q) * env(n, a, pk, dec)


def press(m, t0, p, v, pan, big):
    """ぺちょっ：四角い波を、共鳴の強いフィルタで高い所から低い所へ掃く＋音程の下がる丸い音"""
    n = int(SR * 0.3)
    sq = osc('square', sweep(n, 250 * p, 135 * p, 0.075))
    sq = biquad(sq, 'lowpass', sweep(n, 3000 * p, 470 * p, 0.11 if big else 0.07), 4.5)
    m.add(sq * env(n, 0.0045, 0.08 * v, 0.15 if big else 0.075), t0, pan)
    m.add(tone('triangle', 300 * p, 150 * p, 0.1 * v, 0.005, 0.14 if big else 0.075), t0, pan)
    m.add(tone('sine', 720 * p, 245 * p, 0.32 * v, 0.0045, 0.13 if big else 0.07), t0, pan)
    m.add(noise('lowpass', 1500, 0.5, 0.04 * v, 0.003, 0.025), t0, pan)


def note(m, t0, i, v=1.0, pan=0.0):
    """3音の1つ。澄んだ音に、弱いこだまを1回"""
    f = MOTIF[i]
    for e in range(2):
        k = 0.3 ** e
        m.add(tone('sine', f, 0, 0.1 * v * k, 0.002, 0.45), t0 + e * 0.11, -pan if e % 2 else pan)
        m.add(tone('sine', f * 2, 0, 0.035 * v * k, 0.002, 0.25), t0 + e * 0.11, pan)


def reverb(buf, wet=0.1, length=0.5):
    """短い残響（減っていく雑音を畳み込む）"""
    n = int(SR * length)
    out = buf.copy()
    for c in range(2):
        ir = rng.uniform(-1, 1, n) * (1 - np.arange(n) / n) ** 4
        ir /= np.sqrt(np.sum(ir ** 2))
        wetc = np.convolve(buf[c], ir)[:buf.shape[1]]
        out[c] += wet * wetc
    return out


GAIN = 2.0   # 全部の音にかける大きさ（音どうしの大きさの比は保つ）


def save(name, m, rev=0.1, pkg='sticker_dive'):
    x = reverb(m.buf, rev) * GAIN
    x = np.tanh(x * 1.2) / 1.2                       # 大きすぎる所だけを丸める
    end = np.max(np.nonzero(np.max(np.abs(x), axis=0) > 1e-4)[0], initial=0) + int(SR * 0.02)
    x = x[:, :end]
    d = (np.clip(x.T, -1, 1) * 32767).astype('<i2')
    out = os.path.join(PKG, pkg, 'se')
    os.makedirs(out, exist_ok=True)
    with wave.open(os.path.join(out, name + '.wav'), 'wb') as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes(d.tobytes())
    print(pkg, name, '%.2fs' % (x.shape[1] / SR), 'peak %.2f' % np.max(np.abs(x)))


# 貼る音：高さ4段（0が低い＝大きいステッカー）×左・中・右
for pi, p in enumerate([0.85, 0.97, 1.1, 1.24]):
    for c, pan in zip('LCR', (-0.6, 0.0, 0.6)):
        m = Mix(0.4); press(m, 0, p, 0.5, pan, False); save('press_%d%c' % (pi, c), m)

m = Mix(0.5); press(m, 0, 0.9, 1.0, 0, True); save('press_big', m)            # 最初の数枚・文字のロゴ
m = Mix(0.5); press(m, 0, 0.9, 0.4, 0, True); save('press_soft', m)           # 1枚目の押さえ直し
m = Mix(0.2); m.add(tone('sine', 900, 1500, 0.025, 0.03, 0.05), 0); save('air', m, 0)   # 近づく音

# しゃもじ猫がドーン：大きいぺちょっ＋低い音＋3音
m = Mix(1.6)
press(m, 0, 0.5, 1.5, -0.3, True)
m.add(tone('sine', 70, 38, 0.5, 0.003, 0.35), 0)
gap = 0.08
for i in range(3): note(m, 0.09 + i * gap, i, 1.0)
note(m, 0.09 + 3 * gap, 2, 0.5)
save('logo', m)

# 潜る：上がっていく風と音
D = 2.05
m = Mix(D + 0.6)
m.add(noise('bandpass', 300, 1.2, 0.22, D * 0.85, 0.35, f1=2600, ramp=D), 0)
m.add(tone('sine', 150, 700, 0.1, D * 0.85, 0.3, ramp=D), 0)
save('dive', m)

# badge（自動起動）：猫・名前・トレイに1音ずつ
m = Mix(1.0); press(m, 0, 1.1, 0.35, 0.55, False); note(m, 0.02, 0, 0.9, 0.55); save('icon', m, pkg='badge')
m = Mix(1.0); note(m, 0, 1, 0.8, 0.55); save('name', m, pkg='badge')
m = Mix(1.0)
m.add(noise('highpass', 6000, 0.7, 0.05, 0.0005, 0.004), 0, 0.6)
note(m, 0.005, 2, 0.8, 0.6)
save('tray', m, pkg='badge')
