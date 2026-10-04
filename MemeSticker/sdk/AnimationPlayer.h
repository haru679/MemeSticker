//============================================================
// AnimationPlayer
//   経過時間＋各コマの遅延 → 今のコマ番号 を計算する純粋関数群。
//   GPU・時間の実物に依存しないのでテスト可能。
//   GIFもスプライトも「複数コマの再生」として共通で使う。
//
//   速度可変の土台：FrameAtは速度倍率を引数に取る（今は常に1.0）。
//   将来コマ毎に遅延を変えたい場合も、この関数の中身だけ差し替えれば
//   呼び出し側は変わらない。
//============================================================
#pragma once
#include <vector>
#include <string>
#include <unordered_map>
#include "Placement.h"   // AnimatedObject のローカル配置に使う

// 経過時間(ms)・各コマ遅延(ms)・速度倍率・ループ有無 → 今のコマ番号。
//   delays: 各コマの表示時間。空や総和0なら常に0を返す（0除算回避）。
//   speed : 再生速度倍率。1.0が等速。2.0で倍速。0以下は1.0扱い。
//   loop  : true=ループ、false=最終コマで停止。
inline int FrameAt(double elapsedMs, const std::vector<int>& delays, double speed, bool loop)
{
	const int n = (int)delays.size();
	if (n <= 0) return 0;
	if (speed <= 0.0) speed = 1.0;

	// 総再生時間
	long long total = 0;
	for (int d : delays) total += (d > 0 ? d : 0);
	if (total <= 0) return 0;   // 全コマ遅延0なら進めようがない

	double t = elapsedMs * speed;

	if (loop) {
		// ループ：総時間で剰余を取って先頭へ巻き戻す
		t = t - (double)total * (long long)(t / total);
		if (t < 0) t += total;
	} else {
		// 非ループ：総時間を超えたら最終コマで止める
		if (t >= (double)total) return n - 1;
		if (t < 0) return 0;
	}

	// 各コマの遅延を累積して、t がどのコマに入るか探す
	double acc = 0;
	for (int i = 0; i < n; ++i) {
		acc += (delays[i] > 0 ? delays[i] : 0);
		if (t < acc) return i;
	}
	return n - 1;   // 数値誤差の保険
}

// 次にコマが切り替わるまでの時間(ms)。FrameAt と同じ規則で数える。
//   ループしないアニメが最終コマに着いていたら -1（もう変わらない）。
//   delays が空・総和0なら -1（進めようがない）。
// ダーティ制御に参加するDLLが「次にいつ起きればよいか」を決めるのに使う
// （GIFのために毎フレーム起きず、コマが変わる時だけ起きる）。
inline int MsUntilNextFrame(double elapsedMs, const std::vector<int>& delays, double speed, bool loop)
{
	const int n = (int)delays.size();
	if (n <= 0) return -1;
	if (speed <= 0.0) speed = 1.0;

	long long total = 0;
	for (int d : delays) total += (d > 0 ? d : 0);
	if (total <= 0) return -1;

	double t = elapsedMs * speed;
	if (loop) {
		t = t - (double)total * (long long)(t / total);
		if (t < 0) t += total;
	} else {
		if (t >= (double)total) return -1;   // 最終コマで止まっている
		if (t < 0) t = 0;
	}

	// t を含むコマの終わりまでの残り（再生時間）を、実時間へ戻す
	double acc = 0;
	for (int i = 0; i < n; ++i) {
		acc += (delays[i] > 0 ? delays[i] : 0);
		if (t < acc) {
			if (!loop && i == n - 1) return -1;   // 最終コマに入ったら、もう変わらない
			const double remain = (acc - t) / speed;
			const int ms = (int)(remain + 0.999);  // 切り上げ（早すぎて同じコマを描かない）
			return ms > 0 ? ms : 1;
		}
	}
	return 1;   // 数値誤差の保険
}

//============================================================
// AnimationClip
//   1つのアニメーション定義（例："walk"）。
//   テクスチャ配列の中の「どのコマ範囲を・全体で何msかけて・ループするか」を
//   登録時に確定させる不変のテンプレート。呼び出しは尺や範囲を持たない。
//
//   ・start/end：テクスチャ配列内の使用コマ範囲（両端含む）
//   ・loop     ：ループするか
//   ・delays   ：各コマの表示時間(ms)。総時間を均等割りして持つ。
//                コマ毎に違う値も持てる器なので、将来の緩急(per-frame)も
//                この配列の配分を変えるだけで足せる（FrameAtは無変更）。
//
//   再生速度は Clip に持たせない（尺は総時間で決まる）。スロー等の演出は
//   再生時に FrameOfClip の speed 引数で外から掛ける（通常1.0）。
//============================================================
struct AnimationClip
{
	int start = 0;
	int end = 0;
	bool loop = true;
	std::vector<int> delays;   // 各コマの遅延(ms)。総時間の均等割り

	// 範囲と総時間からClipを作る。総時間をコマ数で均等割りして各コマの遅延にする。
	//   例: Make(0, 5, 1000, true) → コマ0〜5(6コマ)を合計1000msで1周。
	static AnimationClip Make(int start, int end, int totalMs, bool loop)
	{
		AnimationClip c;
		c.start = start;
		c.end = end;
		c.loop = loop;

		int n = end - start + 1;
		if (n <= 0) return c;             // 無効範囲は空（delays空でFrameAtが0を返す）
		if (totalMs <= 0) totalMs = n;    // 0以下は最低1ms/コマに

		// 総時間を均等割り。端数は先頭コマから1msずつ配って合計を保つ。
		int base = totalMs / n;
		int rem = totalMs % n;
		for (int i = 0; i < n; ++i) {
			c.delays.push_back(base + (i < rem ? 1 : 0));
		}
		return c;
	}
};

// Clip と経過時間から、テクスチャ配列内の実コマ番号を返す。
//   speed：再生速度倍率（演出用。通常1.0、2.0で倍速、0.5でスロー）。
//   範囲内でのコマ位置を FrameAt で求め、start を足して実番号にする。
inline int FrameOfClip(const AnimationClip& c, double elapsedMs, double speed = 1.0)
{
	int local = FrameAt(elapsedMs, c.delays, speed, c.loop);
	return c.start + local;
}

//============================================================
// AnimationSet
//   名前 → Clip の対応表（"walk", "attack" ...）。
//   キャラ種別ごとに1つ持ち、複数のキャラで共有される定義集（不変）。
//   状態は持たない（再生位置は AnimatedObject 側）。
//============================================================
struct AnimationSet
{
	std::unordered_map<std::string, AnimationClip> clips;

	void Add(const std::string& name, const AnimationClip& clip) { clips[name] = clip; }

	// 名前で引く。無ければ nullptr（呼ぶ側が握りつぶせる）。
	const AnimationClip* Find(const std::string& name) const {
		auto it = clips.find(name);
		return it != clips.end() ? &it->second : nullptr;
	}
};

//============================================================
// AnimatedObject
//   サーフェス内に置かれる描画対象1個（キャラ）。
//   「何を・どこに・今どのアニメを・どれだけ再生したか」を持つ。
//   経過時間はこのオブジェクトが各自持つ（複数キャラが独立して動く肝）。
//   基盤は dt を配るだけ、累積はここ。計算(FrameOfClip)はホスト提供を使う。
//
//   実体はゲーム(DLL)が持つ想定。今はホスト(ランチャー)でも同じ構造で使う。
//============================================================
struct AnimatedObject
{
	int texIndex = 0;                      // 分割済みスプライトのテクスチャ配列番号
	Placement place{};                     // サーフェス内のローカル配置（Anchor）
	const AnimationSet* anims = nullptr;   // 参照するアニメセット（共有・不変）
	std::string current;                   // 今再生中のアニメ名
	double elapsedMs = 0.0;                // このオブジェクトの再生位置（各自持つ）
	double speed = 1.0;                    // 再生速度倍率（演出用）

	// アニメを切り替える。頭から再生し直す（経過時間リセット）。
	void Play(const std::string& name) {
		if (name != current) { current = name; elapsedMs = 0.0; }
	}

	// 基盤から配られた dt を自分の経過時間に足す（進行はここ）。
	void Update(double deltaMs) { elapsedMs += deltaMs; }

	// 今描くべきテクスチャ配列のコマ番号。アニメ未設定なら0。
	int CurrentFrame() const {
		if (!anims) return 0;
		const AnimationClip* c = anims->Find(current);
		return c ? FrameOfClip(*c, elapsedMs, speed) : 0;
	}
};
