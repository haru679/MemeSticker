//============================================================
// SpawnLayout — 亀裂の出現場所を決める
//
//   設計：設計メモ_ゲーム.md 3.5章「出現場所」
//     この作品の共通の考え方：多くの人に合わせた1つの答えではなく、人に合った物を選べる。
//     簡単に済ませたい人は何もしなくてよく、深くやりたい人は深くできる。
//       1. おまかせ（既定）：画面全体にまばらに置く。避ける範囲（アイコンなど）を渡せば避ける
//       2. パターンを選ぶ：画面の端・片側・中央寄り など（10/25 以降）
//       3. 自分で置く：編集モードで出現場所を置く・消す（10/25 以降）
//
//   座標は「画面を 0〜10000 とした割合」で持つ。解像度が変わっても同じ所に出る。
//   同じ種なら同じ並びになり、数を増やしても前の点は変わらない（先頭から順に決めるため）。
//   → 強化で枠が増えて出現場所が増えても、今ある亀裂の場所はずれない。
//============================================================
#pragma once
#include <cstdint>
#include <vector>
#include "CrackSystem.h"   // Mix

struct SpawnPoint { int x = 0, y = 0; };           // 中心（0〜10000）
struct NormRect   { int l = 0, t = 0, r = 0, b = 0; };   // 避ける範囲（0〜10000）

namespace SpawnLayout {

constexpr int kScale = 10000;

// 枠の数に対して用意する出現場所の数（枠より多く）
inline int PointCountFor(int slotCount) {
	const int n = slotCount * 2;
	return (n < 8) ? 8 : n;
}

inline bool Inside(const NormRect& rc, int x, int y, int pad) {
	return x >= rc.l - pad && x <= rc.r + pad && y >= rc.t - pad && y <= rc.b + pad;
}

// おまかせ：画面全体にまばらに置く。
// 1点ずつ、候補をいくつか出して「今ある点から一番遠い物」を選ぶ（偏らず、規則的にもならない）。
//   margin … 画面の端から離す量（タスクバーや画面の縁にかからないように）
//   avoid  … 避ける範囲（アイコンなど）。全部の候補が避ける範囲に入った時は、一番遠い物を使う
inline std::vector<SpawnPoint> Scattered(int count, uint32_t seed,
	const std::vector<NormRect>& avoid = {}, int margin = 700, int avoidPad = 300)
{
	std::vector<SpawnPoint> pts;
	if (count <= 0) return pts;
	const int span = kScale - 2 * margin;
	if (span <= 0) return pts;
	constexpr int kCandidates = 24;

	for (int i = 0; i < count; ++i) {
		SpawnPoint best{};
		long long bestScore = -1;
		for (int k = 0; k < kCandidates; ++k) {
			const uint32_t h1 = CrackSystem::Mix(seed ^ (uint32_t)(i * 7919 + k * 104729 + 1));
			const uint32_t h2 = CrackSystem::Mix(h1 ^ 0x9e3779b9U);
			const int x = margin + (int)(h1 % (uint32_t)span);
			const int y = margin + (int)(h2 % (uint32_t)span);

			long long d = (long long)kScale * kScale * 2;   // 一番近い点までの距離（の2乗）
			for (const SpawnPoint& p : pts) {
				const long long dx = x - p.x, dy = y - p.y;
				const long long dd = dx * dx + dy * dy;
				if (dd < d) d = dd;
			}
			bool blocked = false;
			for (const NormRect& rc : avoid) if (Inside(rc, x, y, avoidPad)) { blocked = true; break; }
			// 避ける範囲に入った候補は、入っていない候補より必ず後回し
			const long long score = blocked ? d / 1000 : d + (long long)kScale * kScale * 2;
			if (score > bestScore) { bestScore = score; best = SpawnPoint{ x, y }; }
		}
		pts.push_back(best);
	}
	return pts;
}

} // namespace SpawnLayout
