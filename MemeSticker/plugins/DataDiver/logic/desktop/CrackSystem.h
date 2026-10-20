//============================================================
// CrackSystem — 亀裂のルール（生まれる・溢れたらローテ・取り置き）
//
//   設計：制作時のメモや資料\設計メモ_ゲーム.md 3.5章
//     ・通常の枠（既定5、強化で増える）。時間で生まれる。
//     ・枠が埋まっている時に生まれたら、一番古い亀裂を上書きする（ローテ）。
//       上書きされた亀裂は、元と違う出現場所に生える。
//     ・出現場所は枠より多く用意する（SpawnLayout.h）。
//     ・取り置きの枠：通常の枠から移して、ローテで流されないようにする。時間では変わらない。
//
//   時刻は外から渡す（GameState の稼働時間）。Windows にも基盤にも依存しない。
//   乱数は状態に持たず、「種 × 亀裂の通し番号」から決める。同じ種なら必ず同じ結果になり、
//   テストもしやすい。将来の「亀裂コード」の共有もこの性質を使える。
//============================================================
#pragma once
#include <cstdint>
#include <vector>

struct Crack {
	bool     active = false;
	uint32_t id = 0;          // 通し番号（生まれた順）。古さの比較と、表示との対応に使う
	int      spawnIndex = -1; // 出現場所の番号（SpawnLayout の何番目か）
	int      depth = 0;       // 何階まであるか（レア度）
	int64_t  bornMs = 0;      // 生まれた時の稼働時間（ms）
};

struct CrackState {
	std::vector<Crack> slots;     // 通常の枠
	std::vector<Crack> reserve;   // 取り置きの枠（形だけ。時間で変わらない）
	uint32_t nextId = 1;
	int64_t  nextSpawnMs = -1;    // 次に生まれる稼働時間（-1 = まだ決めていない＝新しいゲーム）
	uint32_t seed = 1;            // 乱数の種（新しいゲームの時に決める。0 は使わない）
	uint32_t protectedId = 0;     // 入っている亀裂。満杯の時の上書きで選ばない（セーブしない）
};

// 数値（後で crack.json に出す）
struct CrackRules {
	int     slotCount = 5;                     // 通常の枠（強化で増える）
	int     reserveCount = 2;                  // 取り置きの枠
	int64_t intervalMs = 20LL * 60 * 1000;     // 生まれる間隔
	int     depthMin = 2;                      // 深さ（何階まであるか）の範囲
	int     depthMax = 6;
};

namespace CrackSystem {

// 32bit の値をよく混ぜる（同じ入力なら同じ出力）
inline uint32_t Mix(uint32_t x) {
	x ^= x >> 16; x *= 0x7feb352dU;
	x ^= x >> 15; x *= 0x846ca68bU;
	x ^= x >> 16;
	return x;
}

// 枠の数を合わせる。増える時は空の枠を足す。減らすことはしない（強化で増えるだけ）
inline void EnsureSlots(CrackState& s, const CrackRules& r) {
	if ((int)s.slots.size() < r.slotCount) s.slots.resize((size_t)r.slotCount);
	if ((int)s.reserve.size() < r.reserveCount) s.reserve.resize((size_t)r.reserveCount);
}

inline int ActiveCount(const CrackState& s) {
	int n = 0;
	for (const Crack& c : s.slots) if (c.active) ++n;
	return n;
}

// 次に上書きされる亀裂（枠が全部埋まっている時の一番古い物）。埋まっていなければ 0
inline uint32_t NextToBeReplaced(const CrackState& s) {
	uint32_t oldest = 0;
	for (const Crack& c : s.slots) {
		if (!c.active) return 0;   // 空きがあるうちは上書きされない
		if (s.protectedId != 0 && c.id == s.protectedId) continue;   // 入っている亀裂は上書きされない
		if (oldest == 0 || c.id < oldest) oldest = c.id;
	}
	return oldest;
}

// 1つ生やす。空いた枠があればそこ、無ければ一番古い亀裂を上書きする。
// 戻り値：上書きされた亀裂の id（空きに入ったなら 0）
inline uint32_t SpawnAt(CrackState& s, const CrackRules& r, int64_t bornMs, int pointCount) {
	EnsureSlots(s, r);
	if (s.slots.empty()) return 0;

	// 入れる枠
	size_t slot = s.slots.size();
	for (size_t i = 0; i < s.slots.size(); ++i) if (!s.slots[i].active) { slot = i; break; }
	if (slot == s.slots.size()) {
		// 一番古い亀裂を上書きする。入っている亀裂（protectedId）は選ばない
		for (size_t i = 0; i < s.slots.size(); ++i) {
			if (s.protectedId != 0 && s.slots[i].id == s.protectedId) continue;
			if (slot == s.slots.size() || s.slots[i].id < s.slots[slot].id) slot = i;
		}
		if (slot == s.slots.size()) return 0;   // 全部守られている（枠が1つで入っている時）
	}
	const uint32_t replaced = s.slots[slot].active ? s.slots[slot].id : 0;
	const int replacedPoint = s.slots[slot].active ? s.slots[slot].spawnIndex : -1;

	const uint32_t id = s.nextId++;
	const uint32_t h = Mix(s.seed ^ (id * 2654435761U));

	// 出現場所：他の亀裂がいない所で、上書きした亀裂とも違う所から選ぶ
	int point = 0;
	if (pointCount > 0) {
		std::vector<int> free;
		for (int p = 0; p < pointCount; ++p) {
			if (p == replacedPoint) continue;
			bool used = false;
			for (size_t i = 0; i < s.slots.size(); ++i)
				if (i != slot && s.slots[i].active && s.slots[i].spawnIndex == p) { used = true; break; }
			for (const Crack& c : s.reserve) if (c.active && c.spawnIndex == p) { used = true; break; }
			if (!used) free.push_back(p);
		}
		if (!free.empty()) point = free[h % free.size()];
		else point = (replacedPoint + 1 + (int)(h % (uint32_t)pointCount)) % pointCount;   // 場所が足りない時
	}

	const int span = (r.depthMax >= r.depthMin) ? (r.depthMax - r.depthMin + 1) : 1;
	Crack c;
	c.active = true;
	c.id = id;
	c.spawnIndex = point;
	c.depth = r.depthMin + (int)(Mix(h) % (uint32_t)span);
	c.bornMs = bornMs;
	s.slots[slot] = c;
	return replaced;
}

// 稼働時間 nowMs まで進める。戻り値：生まれた数（表示を作り直す目安）。
// 長く離れていた後でも、生まれた回数を数えて「最後の枠の数だけ」作る
//（それより前に生まれた物は、どのみち上書きされて残らないため）。
inline int Advance(CrackState& s, const CrackRules& r, int64_t nowMs, int pointCount) {
	EnsureSlots(s, r);
	if (r.intervalMs <= 0) return 0;
	if (s.nextSpawnMs < 0) { s.nextSpawnMs = nowMs + r.intervalMs; return 0; }   // 新しいゲーム
	if (nowMs < s.nextSpawnMs) return 0;

	const int64_t n = (nowMs - s.nextSpawnMs) / r.intervalMs + 1;   // 生まれる回数
	const int64_t keep = (n > (int64_t)s.slots.size()) ? (int64_t)s.slots.size() : n;
	const int64_t skip = n - keep;
	s.nextId += (uint32_t)skip;   // 飛ばした分も番号は進める（番号＝生まれた順を保つ）
	for (int64_t j = skip; j < n; ++j)
		SpawnAt(s, r, s.nextSpawnMs + j * r.intervalMs, pointCount);
	s.nextSpawnMs += n * r.intervalMs;
	return (int)keep;
}

// 間隔が短くなった時（crack.json を変えた・強化した）、もう決まっている「次に生まれる時刻」を
// 新しい間隔に合わせて早める。長くなった時は今の予定のまま（待たせすぎないように）。
inline void ClampSchedule(CrackState& s, const CrackRules& r, int64_t nowMs) {
	if (s.nextSpawnMs < 0 || r.intervalMs <= 0) return;
	if (s.nextSpawnMs - nowMs > r.intervalMs) s.nextSpawnMs = nowMs + r.intervalMs;
}

// 亀裂を消す（入った・削除した）。見つかったら true
inline bool Remove(CrackState& s, uint32_t id) {
	for (Crack& c : s.slots)   if (c.active && c.id == id) { c = Crack{}; return true; }
	for (Crack& c : s.reserve) if (c.active && c.id == id) { c = Crack{}; return true; }
	return false;
}

// 取り置きにある亀裂か
inline bool IsReserved(const CrackState& s, uint32_t id) {
	for (const Crack& c : s.reserve) if (c.active && c.id == id) return true;
	return false;
}

// 取り置きの空きの数
inline int ReserveFree(const CrackState& s) {
	int n = 0;
	for (const Crack& c : s.reserve) if (!c.active) ++n;
	return n;
}

// 通常の枠の亀裂を取り置きへ移す。空いた通常の枠には、時間でまた生まれる。
// 取り置きが満杯・通常の枠に無い（既に取り置き・無い番号）なら何もせず false
inline bool MoveToReserve(CrackState& s, uint32_t id) {
	Crack* from = nullptr;
	for (Crack& c : s.slots) if (c.active && c.id == id) { from = &c; break; }
	if (!from) return false;
	for (Crack& r : s.reserve) {
		if (r.active) continue;
		r = *from;
		*from = Crack{};
		return true;
	}
	return false;
}

inline const Crack* Find(const CrackState& s, uint32_t id) {
	for (const Crack& c : s.slots)   if (c.active && c.id == id) return &c;
	for (const Crack& c : s.reserve) if (c.active && c.id == id) return &c;
	return nullptr;
}

} // namespace CrackSystem
