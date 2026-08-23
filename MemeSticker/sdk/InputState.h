//============================================================
// InputState
//   基盤から届く生のキーイベント（押された/離された瞬間）を受けて、
//   ゲームでよく使う入力状態を構築する。基盤は状態を持たず生イベントだけ流す
//   状態管理はこのヘッダで各自（ホスト/DLL）が持つ
//   （AnimationPlayer.h と同じ思想：計算はSDKヘッダ、使うのは各自）
//
//     ・押した瞬間   IsPressed  … 押された最初の1フレームだけ
//     ・離した瞬間   IsReleased … 離された最初の1フレームだけ
//     ・押してる間   IsDown     … 押されている限り毎フレーム
//     ・リピート     IsRepeat   … 長押しで一定間隔ごとに1回（メニュー移動等）
//
//   使い方：
//     OnKey(vk, true/false)  … 基盤のOnKeyから生イベントを流し込む
//     Update(dtMs)           … 毎フレーム先頭で1回。瞬間判定とリピートのタイマー更新
//     Is...(vk)              … OnUpdate内で問い合わせる
//
//   生イベントを直接扱いたい人は OnKey だけ見てこれを無視してもいい
//============================================================
#pragma once
#include <cstdint>

class InputState
{
public:
	static const int kKeyCount = 256;   // 仮想キーコード分

	// 基盤の生イベントを流し込む（押された/離された瞬間）
	// OSのキー連打（リピート）は基盤側で除去済みの前提だが、ここでも冪等
	void OnKey(int vk, bool down) {
		if (!InRange(vk)) return;
		m_now[vk] = down;
	}

	// 毎フレーム先頭で1回。dtMsは前フレームからの経過時間（リピートのタイマー用）
	void Update(double dtMs) {
		for (int i = 0; i < kKeyCount; ++i) {
			// リピートのタイマー進行（押されている間だけ積算）
			if (m_now[i]) {
				m_heldMs[i] += dtMs;
			}
			else {
				m_heldMs[i] = 0.0;
				m_repeatCount[i] = 0;
			}
			m_prev[i] = m_now[i];   // 瞬間判定の基準を退避
		}
	}

	// 押してる間（今押されている）
	bool IsDown(int vk) const {
		return InRange(vk) && m_now[vk];
	}
	// 押した瞬間（前は押されてない、今押されている）
	bool IsPressed(int vk) const {
		return InRange(vk) && m_now[vk] && !m_prev[vk];
	}
	// 離した瞬間（前は押されてた、今離されている）
	bool IsReleased(int vk) const {
		return InRange(vk) && !m_now[vk] && m_prev[vk];
	}

	// リピート（一定間隔）：長押しで firstDelayMs 後に最初の1回、
	// 以降 intervalMs ごとに true を返す。メニュー/マス移動/UI操作用。
	//   ・押した瞬間も true（初回入力）
	//   ・以降は「押し続けた累積時間」がしきい値を跨ぐたびに true
	// 呼ぶ側は毎フレーム同じ引数で呼ぶこと（Update後の状態を見る）。
	bool IsRepeat(int vk, double firstDelayMs = 400.0, double intervalMs = 100.0) {
		if (!InRange(vk)) return false;
		if (!m_now[vk]) return false;

		// 押した瞬間は必ず1回（初回入力）
		if (m_now[vk] && !m_prev[vk]) {
			m_repeatCount[vk] = 1;   // 初回
			return true;
		}

		// firstDelayを過ぎたらintervalごとに。
		// 経過時間から「これまでに発火すべき総回数」を求め、記録より増えていれば。
		if (m_heldMs[vk] >= firstDelayMs) {
			int due = 2 + (int)((m_heldMs[vk] - firstDelayMs) / intervalMs);
			if (due > m_repeatCount[vk]) {
				m_repeatCount[vk] = due;
				return true;
			}
		}
		return false;
	}

	//  【加速リピート：後で実装する】
	//   最初は間隔を長く、押し続けるほど間隔を短くしていくリピート。
	//   最初ゆっくり→だんだん速く
	//   パズルのマス移動やスライダー等で「最初は慎重、押し続けると速く」を出す。
	//   実装案：held 時間に応じて interval を減衰させる（下限つき）。
	//     例) interval(t) = max(minInterval, startInterval - decay * (t - firstDelay))
	//   一定間隔版(IsRepeat)と使い分けたいので別関数として足す：
	//     bool IsRepeatAccel(int vk, firstDelay, startInterval, minInterval, decay);
	//   ※ゲームの作り込みとして必ず入れる。今は一定間隔版で代替中。

	// フォーカスを失った時などに全キーを離した扱いに（押しっぱなし防止）。
	void Clear() {
		for (int i = 0; i < kKeyCount; ++i) {
			m_now[i] = false; m_prev[i] = false;
			m_heldMs[i] = 0.0; m_repeatCount[i] = 0;
		}
	}

private:
	static bool InRange(int vk) { return vk >= 0 && vk < kKeyCount; }

	bool   m_now[kKeyCount] = {};   // 今フレームの押下状態
	bool   m_prev[kKeyCount] = {};   // 前フレームの押下状態（瞬間判定用）
	double m_heldMs[kKeyCount] = {}; // 押し続けている累積時間（リピート用）
	int    m_repeatCount[kKeyCount] = {}; // これまでにリピートした回数
};
