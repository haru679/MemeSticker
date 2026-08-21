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
