//============================================================
// InputState
//   基盤から届く生のキーイベント（押された/離された瞬間）を受けて、
//   ゲームでよく使う入力状態を構築する。基盤は状態を持たず生イベントだけ流す。
//   状態管理はこのヘッダで各自（ホスト/DLL）が持つ。
//   （AnimationPlayer.h と同じ思想：計算はSDKヘッダ、使うのは各自）
//
//   提供する4種類：
//     ・押した瞬間   IsPressed  … 押された最初の1フレームだけ
//     ・離した瞬間   IsReleased … 離された最初の1フレームだけ
//     ・押してる間   IsDown     … 押されている限り毎フレーム
//     ・リピート     IsRepeat   … 長押しで一定間隔ごとに1回（メニュー移動等）
//
//   使い方：
//     OnKey(vk, true/false)  … 基盤の OnKey から生イベントを流し込む
//     Update(dtMs)           … 毎フレーム先頭で1回。瞬間判定とリピートのタイマー更新
//     Is...(vk)              … OnUpdate内で問い合わせる
//
//   ※ 生イベントを直接扱いたい人は OnKey だけ見てこれを無視してもよい（補助）。
//============================================================
#pragma once
#include <cstdint>

class InputState
{
public:
	static const int kKeyCount = 256;   // 仮想キーコード分

	// 基盤の生イベントを流し込む（押された/離された瞬間）。
	// OSのキー連打（リピート）は基盤側で除去済みの前提。
	// 「押した瞬間/離した瞬間」はここでフラグに記録する（Updateの順序に依存せず
	// エッジを取りこぼさないため。フックで非同期に来ても確実に拾える）。
	void OnKey(int vk, bool down) {
		if (!InRange(vk)) return;
		if (down) {
			if (!m_now[vk]) m_pressed[vk] = true;   // 立ち上がり＝押した瞬間
			m_now[vk] = true;
		} else {
			if (m_now[vk]) m_released[vk] = true;    // 立ち下がり＝離した瞬間
			m_now[vk] = false;
		}
	}

	// 毎フレーム末尾で1回。瞬間フラグを消し、リピートのタイマーを進める。
	// ※ 判定（IsPressed等）を読んだ後に呼ぶこと（フレーム末で瞬間をクリア）。
	void Update(double dtMs) {
		for (int i = 0; i < kKeyCount; ++i) {
			if (m_now[i]) {
				m_heldMs[i] += dtMs;
			} else {
				m_heldMs[i] = 0.0;
				m_repeatCount[i] = 0;
			}
			m_pressed[i] = false;    // 瞬間フラグはこのフレームで消費済み
			m_released[i] = false;
		}
	}

	// 押してる間（今押されている）
	bool IsDown(int vk) const {
		return InRange(vk) && m_now[vk];
	}
	// 押した瞬間（このフレームで押された。OnKeyで立てたフラグを見る）
	bool IsPressed(int vk) const {
		return InRange(vk) && m_pressed[vk];
	}
	// 離した瞬間（このフレームで離された）
	bool IsReleased(int vk) const {
		return InRange(vk) && m_released[vk];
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
		if (m_pressed[vk]) {
			m_repeatCount[vk] = 1;   // 初回発火済み
			return true;
		}

		// firstDelay を過ぎたら interval ごとに発火。
		// 経過時間から「これまでに発火すべき総回数」を求め、記録より増えていれば発火。
		if (m_heldMs[vk] >= firstDelayMs) {
			int due = 2 + (int)((m_heldMs[vk] - firstDelayMs) / intervalMs);
			if (due > m_repeatCount[vk]) {
				m_repeatCount[vk] = due;
				return true;
			}
		}
		return false;
	}

	// ※【加速リピート：後で実装する（TODOではなく席として明示）】
	//   最初は間隔を長く、押し続けるほど間隔を短くしていくリピート。
	//   OSのキー入力（最初ゆっくり→だんだん速く）と同じ挙動。
	//   パズルのマス移動やスライダー等で「最初は慎重、押し続けると速く」を出す。
	//   実装案：held 時間に応じて interval を減衰させる（下限つき）。
	//     例) interval(t) = max(minInterval, startInterval - decay * (t - firstDelay))
	//   一定間隔版(IsRepeat)と使い分けたいので別関数として足す：
	//     bool IsRepeatAccel(int vk, firstDelay, startInterval, minInterval, decay);
	//   ※ ゲームの作り込みとして必ず入れる。今は一定間隔版で代替中。

	// フォーカスを失った時などに全キーを離した扱いに（押しっぱなし防止）。
	void Clear() {
		for (int i = 0; i < kKeyCount; ++i) {
			m_now[i] = false; m_pressed[i] = false; m_released[i] = false;
			m_heldMs[i] = 0.0; m_repeatCount[i] = 0;
		}
	}

private:
	static bool InRange(int vk) { return vk >= 0 && vk < kKeyCount; }

	bool   m_now[kKeyCount]      = {};   // 今押されているか
	bool   m_pressed[kKeyCount]  = {};   // このフレームで押された（OnKeyで立てUpdateで消す）
	bool   m_released[kKeyCount] = {};   // このフレームで離された
	double m_heldMs[kKeyCount]   = {};   // 押し続けている累積時間（リピート用）
	int    m_repeatCount[kKeyCount] = {}; // これまでにリピート発火した回数
};

//------------------------------------------------------------
// 仮想キーコード → 文字（0 = 文字ではない）
//   基盤がDLLへ配るのは OnKey(vk) だけで WM_CHAR は無いため、
//   「打たれた文字」が要る側（タイピング判定・テキスト入力）はここで起こす。
//   英数直接入力のみ。日本語はIME対応を入れる時に別経路で流し込む。
//   記号は配列で刻印が変わるので拾わない（ホットキーと同じ理由）。
//   windows.h に依存させないため、仮想キーコードは数値で書く。
//------------------------------------------------------------
inline char CharFromVk(int vk, bool shift) {
	if (vk >= 'A' && vk <= 'Z') return shift ? (char)vk : (char)(vk - 'A' + 'a');
	if (vk >= '0' && vk <= '9') return shift ? 0 : (char)vk;
	if (vk == 0x20) return ' ';                 // VK_SPACE
	if (vk == 0xBD) return shift ? '_' : '-';   // VK_OEM_MINUS（伸ばし棒／アンダースコア）
	if (vk == 0xBE) return shift ? 0 : '.';     // VK_OEM_PERIOD（小数点）
	return 0;
}
