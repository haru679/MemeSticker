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
