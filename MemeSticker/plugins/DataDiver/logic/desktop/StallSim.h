//============================================================
// StallSim — 露店のロジック（棚・値札・客の反応・売上）
//
//   設計メモ 10章。ムーンライターと同じ仕組みの最小版：
//     ・棚に素材を並べ、値札を付ける（品出しはストレージから。値札は最初「ちょうど良い」値段）。
//     ・客が時々来て、棚の物を1つ手に取り、値札への反応を見せる。
//       反応は、本当の値段（基準の値段 × レア度の倍率。流行は後で掛ける）に対する値札の比で3段階：
//         安い（買って喜ぶ）／ちょうど良い（買う）／高い（戻す）
//     ・買われたらその場で売上になる（レジ待ちは後で足す）。
//     ・棚が空なら客は来ない。物もお金も失わない（見ていないと損する作りにはしない）。
//     ・最後の反応は値札に残す（見ていない間の反応も後で分かる）。
//   まだ無い物：レジ待ち・流行・図鑑への記録・棚の強化。
//   時刻は外から渡す（稼働時間 ms）。Windows にも基盤にも触らない（テストから使う）。
//============================================================
#pragma once
#include "../common/StallSlot.h"
#include "../common/Items.h"
#include "../common/StashGrid.h"
#include "CrackSystem.h"   // Mix
#include <cstdint>
#include <vector>

struct StallRules {
	int     slotCount = 4;                 // 棚の数（強化で増える）
	int64_t intervalMinMs = 25 * 1000;     // 客が来る間隔（この範囲から選ぶ）
	int64_t intervalMaxMs = 30 * 1000;
	int     cheapPct = 90;                 // 本当の値段に対する値札の比（%）がこれ未満なら「安い」
	int     highPct = 115;                 // これを超えたら「高い」（その間が「ちょうど良い」）
	int     priceStepPct = 10;             // 値札の ＋／－ 1回で変える割合
};

// 露店の動いている状態（セーブしない。棚は GameState にある）
struct StallRuntime {
	int64_t  nextCustomerMs = -1;   // 次の客が来る稼働時間（-1 = まだ決めていない）
	uint32_t seed = 1;
};

namespace StallSim {

enum class Reaction { None = 0, Cheap = 1, Fair = 2, High = 3 };

// 本当の値段（今は流行なし）
inline long long TrueValue(const ItemCatalog& cat, const std::string& id, int rarity) {
	return cat.ValueOf(id, rarity);
}

inline Reaction ReactionOf(int price, long long trueValue, const StallRules& r) {
	if (trueValue <= 0) return Reaction::High;
	const long long pct = (long long)price * 100 / trueValue;
	if (pct < r.cheapPct) return Reaction::Cheap;
	if (pct <= r.highPct) return Reaction::Fair;
	return Reaction::High;
}

inline void EnsureSlots(std::vector<StallSlot>& slots, const StallRules& r) {
	if ((int)slots.size() < r.slotCount) slots.resize((size_t)r.slotCount);
}

// 品出し：空いている棚に、ストレージから1つずつ並べる。値段の高い物から（鍵の付いた物は出さない）。
// 値札は本当の値段（ちょうど良い）。並べた数を返す
inline int Stock(std::vector<StallSlot>& slots, StashGrid& storage, const ItemCatalog& cat, const StallRules& r) {
	EnsureSlots(slots, r);
	int placed = 0;
	for (StallSlot& s : slots) {
		if (!s.Empty()) continue;
		int best = -1;
		long long bestValue = -1;
		for (int i = 0; i < (int)storage.items.size(); ++i) {
			const GridItem& it = storage.items[(size_t)i];
			if (it.locked) continue;
			const long long v = TrueValue(cat, it.id, it.rarity);
			if (v > bestValue) { best = i; bestValue = v; }
		}
		if (best < 0) break;
		GridItem it;
		Grid::Remove(storage, best, &it);
		s.id = it.id;
		s.rarity = it.rarity;
		s.price = (int)(bestValue < 1 ? 1 : (bestValue > 1000000000LL ? 1000000000LL : bestValue));
		s.reaction = 0;
		++placed;
	}
	return placed;
}

// 棚からストレージへ戻す（左上から最初に空いている所へ）。空きが無ければ戻さずに false
inline bool Withdraw(std::vector<StallSlot>& slots, int index, StashGrid& storage, const ItemCatalog& cat) {
	if (index < 0 || index >= (int)slots.size() || slots[(size_t)index].Empty()) return false;
	StallSlot& s = slots[(size_t)index];
	GridItem it{ s.id, s.rarity };
	if (!Grid::FindSpot(storage, cat, it.id, it.x, it.y, it.rot)) return false;
	if (Grid::Place(storage, cat, it) < 0) return false;
	s = StallSlot{};
	return true;
}

// 値札を ＋／－（dir = +1 / -1）。最低でも1ずつ動かす。1未満にはしない。動かしたら前の反応は消す
inline bool AdjustPrice(std::vector<StallSlot>& slots, int index, int dir, const StallRules& r) {
	if (index < 0 || index >= (int)slots.size() || slots[(size_t)index].Empty() || dir == 0) return false;
	StallSlot& s = slots[(size_t)index];
	long long step = (long long)s.price * r.priceStepPct / 100;
	if (step < 1) step = 1;
	long long p = s.price + (dir > 0 ? step : -step);
	if (p < 1) p = 1;
	if (p > 1000000000LL) p = 1000000000LL;
	if (p == s.price) return false;
	s.price = (int)p;
	s.reaction = 0;
	return true;
}

// 客の1回の来店の結果
struct Visit {
	bool     happened = false;
	int      slot = -1;
	Reaction reaction = Reaction::None;
	bool     sold = false;
	int      price = 0;
	std::string id;
	int      rarity = 1;
};

// 次の客の時刻を決める
inline void Schedule(StallRuntime& rt, const StallRules& r, int64_t nowMs) {
	rt.seed = CrackSystem::Mix(rt.seed + 0x9E3779B9u);
	const int64_t span = r.intervalMaxMs > r.intervalMinMs ? r.intervalMaxMs - r.intervalMinMs : 0;
	rt.nextCustomerMs = nowMs + r.intervalMinMs + (span > 0 ? (int64_t)(rt.seed % (uint32_t)(span + 1)) : 0);
}

// 時間を進める。客が来る時刻なら1人来る（1回の呼び出しで1人まで。次の客は今から数え直す）。
// 棚が空なら客は来ない（時刻だけ先へ送る）。売れたらお金に足す
inline Visit Advance(std::vector<StallSlot>& slots, StallRuntime& rt, const StallRules& r,
                     const ItemCatalog& cat, int64_t nowMs, int& money) {
	Visit v;
	if (rt.nextCustomerMs < 0) { Schedule(rt, r, nowMs); return v; }
	if (nowMs < rt.nextCustomerMs) return v;
	Schedule(rt, r, nowMs);

	std::vector<int> filled;
	for (size_t i = 0; i < slots.size(); ++i) if (!slots[i].Empty()) filled.push_back((int)i);
	if (filled.empty()) return v;

	rt.seed = CrackSystem::Mix(rt.seed + 17u);
	const int idx = filled[rt.seed % (uint32_t)filled.size()];
	StallSlot& s = slots[(size_t)idx];
	v.happened = true;
	v.slot = idx;
	v.price = s.price;
	v.id = s.id;
	v.rarity = s.rarity;
	v.reaction = ReactionOf(s.price, TrueValue(cat, s.id, s.rarity), r);
	if (v.reaction == Reaction::High) {
		s.reaction = (int)v.reaction;   // 戻す。反応は値札に残す
		return v;
	}
	v.sold = true;
	const long long m = (long long)money + s.price;
	money = m > 2000000000LL ? 2000000000 : (int)m;
	s = StallSlot{};
	return v;
}

} // namespace StallSim

namespace StallConfig {

// stall.json（無い・壊れている所は既定）：
// { "slots": 4, "intervalMinSec": 25, "intervalMaxSec": 30, "cheapPct": 90, "highPct": 115, "priceStepPct": 10 }
inline StallRules Decode(const std::string& text) {
	Json j;
	j.Parse(text);
	StallRules r;
	const int slots = SaveCodec::ReadNonNegInt(j, "slots", r.slotCount);
	if (slots >= 1 && slots <= 12) r.slotCount = slots;
	const int mn = SaveCodec::ReadNonNegInt(j, "intervalMinSec", (int)(r.intervalMinMs / 1000));
	const int mx = SaveCodec::ReadNonNegInt(j, "intervalMaxSec", (int)(r.intervalMaxMs / 1000));
	if (mn >= 1 && mx >= mn) { r.intervalMinMs = (int64_t)mn * 1000; r.intervalMaxMs = (int64_t)mx * 1000; }
	const int cheap = SaveCodec::ReadNonNegInt(j, "cheapPct", r.cheapPct);
	const int high = SaveCodec::ReadNonNegInt(j, "highPct", r.highPct);
	if (cheap >= 1 && high >= cheap) { r.cheapPct = cheap; r.highPct = high; }
	const int step = SaveCodec::ReadNonNegInt(j, "priceStepPct", r.priceStepPct);
	if (step >= 1 && step <= 100) r.priceStepPct = step;
	return r;
}

} // namespace StallConfig
