//============================================================
// GameClock — DataDiver の時刻
//
//   QueryUnbiasedInterruptTime を使う。
//     ・PCのスリープ・休止中は進まない（電源オフ中ももちろん進まない）
//     ・PCの時計を変えても影響を受けない（時計をずらして亀裂を早める抜け道を塞ぐ）
//     ・基盤が眠っている（放置・ロック・画面の消灯）間は進む
//   OnUpdate の deltaMs を足し込む方式にしないのは、呼ばれ方（段階・退避・固定型）に
//   左右されず、「経った時間」を1か所で正しく数えるため。
//
//   ロジック（CrackSystem・StallSim）にはこのクラスを直接渡さず、経過時間(ms)を渡す。
//   テストでは好きな値を渡せる。
//============================================================
#pragma once
#include <windows.h>
#include <cstdint>

class GameClock {
public:
	// 数え始める（ここまでの時間は数えない）。起動時やセーブを消した時に呼ぶ。
	void Start() { m_last = Now100ns(); }

	// 前回からの経過(ms)を返す。1ms未満の端数は次回へ繰り越すので、何度呼んでもずれない。
	int64_t TakeElapsedMs() {
		const ULONGLONG now = Now100ns();
		if (now <= m_last) return 0;
		const ULONGLONG ms = (now - m_last) / 10000;   // 100ns → ms
		m_last += ms * 10000;
		return (int64_t)ms;
	}

private:
	static ULONGLONG Now100ns() {
		ULONGLONG t = 0;
		QueryUnbiasedInterruptTime(&t);
		return t;
	}
	ULONGLONG m_last = 0;
};
