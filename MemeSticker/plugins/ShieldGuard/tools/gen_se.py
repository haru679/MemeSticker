# ============================================================
#  gen_se.py — シールドの効果音（WAV）を作る
#  音は全部ここで合成した自作（素材の借り物なし）。作り直す時は：
#    python gen_se.py   （numpy が要る）
#  受けた音は音階（ペンタトニック）で10段上がる。連続が伸びるほど高くなり、10ごとに和音で区切る。
# ============================================================
import numpy as np, wave, os
SR=44100
# 出力先：このスクリプトの隣の ../data/assets/se
out=os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','data','assets','se')
os.makedirs(out,exist_ok=True)
def save(name, x):
    x=np.clip(x,-1,1); d=(x*32767).astype('<i2')
    with wave.open(os.path.join(out,name+'.wav'),'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR); w.writeframes(d.tobytes())
def env(n, a=0.004, d=0.12):
    t=np.arange(n)/SR
    e=np.minimum(1, t/a)*np.exp(-t/d)
    return e
def tone(f, dur, d=0.10, amp=0.32, harm=(1.0,0.35,0.12)):
    n=int(SR*dur); t=np.arange(n)/SR
    x=sum(h*np.sin(2*np.pi*f*(k+1)*t) for k,h in enumerate(harm))
    return amp*x/sum(harm)*env(n,0.003,d)
# 受けた音：ペンタトニックで上がる（C5 D5 E5 G5 A5 C6 D6 E6 G6 A6）
base=523.25; steps=[0,2,4,7,9,12,14,16,19,21]
for i,s in enumerate(steps):
    f=base*2**(s/12)
    x=tone(f,0.16,0.07); y=tone(f*2,0.08,0.03,amp=0.12,harm=(1,)); x[:len(y)]+=0.5*y   # 少し金属っぽい「カン」
    save('block%d'%i, x)
# 10ごと：和音のアルペジオ（C6 E6 G6 C7）
n=int(SR*0.55); x=np.zeros(n)
for k,s in enumerate([0,4,7,12]):
    f=1046.5*2**(s/12); st_=int(SR*0.055*k); y=tone(f,0.55-0.055*k,0.18,amp=0.22)
    m=min(len(y),n-st_); x[st_:st_+m]+=y[:m]
save('combo', x)
# 一番長い連続を超えた：きらっと上がる
n=int(SR*0.4); x=np.zeros(n)
for k,s in enumerate([0,7,12,19,24]):
    f=1318.5*2**(s/12); st_=int(SR*0.035*k); y=tone(f,0.3,0.08,amp=0.14,harm=(1,0.2))
    m=min(len(y),n-st_); x[st_:st_+m]+=y[:m]
save('best', x)
# 外した：低く落ちる音＋少しノイズ
n=int(SR*0.32); t=np.arange(n)/SR
f=np.linspace(220,70,n); ph=2*np.pi*np.cumsum(f)/SR
x=0.45*np.sin(ph)*env(n,0.002,0.14)+0.12*np.random.default_rng(1).uniform(-1,1,n)*env(n,0.001,0.04)
save('miss', x)
# 曲がる弾の予告：短い2回の「ピピ」
n=int(SR*0.12); x=np.zeros(n)
for k in range(2):
    y=tone(1760,0.04,0.015,amp=0.18,harm=(1,0.3)); st_=int(SR*0.06*k); m=min(len(y),n-st_); x[st_:st_+m]+=y[:m]
save('turn', x)
# 始める：2音で上がる
n=int(SR*0.3); x=np.zeros(n)
for k,s in enumerate([0,7]):
    y=tone(784*2**(s/12),0.22,0.08,amp=0.25); st_=int(SR*0.08*k); m=min(len(y),n-st_); x[st_:st_+m]+=y[:m]
save('start', x)
print(sorted(os.listdir(out)))
