//============================================================
// StallSim — 客の来る時刻と、値札への反応（お店で使う。設計メモ 10章）
//
//   最初の露店の最小版から、お店（ShopSim.h）が使う所だけを残した物：
//     ・客は決まった間隔（data\stall.json の範囲から選ぶ）で1人ずつ来る。
//     ・反応は、本当の値段（基準の値段 × レア度の倍率。流行は後で掛ける）に対する値札の比で3段階：
//         安い（買って喜ぶ）／ちょうど良い（いいね。買う）／高い（戻す）
//   棚と品出しはお店の在庫（マス目）に替えたので、ここには無い。
//   時刻は外から渡す（稼働時間 ms）。Windows にも基盤にも触らない（テストから使う）。
//============================================================
#pragma once
#include "../common/Items.h"
#include "../common/StashGrid.h"
#include "CrackSystem.h"   // Mix
#include <cstdint>
#include <vector>

struct StallRules {
	int64_t intervalMinMs = 25 * 1000;     // 客が来る間隔（この範囲から選ぶ）
	int64_t intervalMaxMs = 30 * 1000;
	int     cheapPct = 90;                 // 本当の値段に対する値札の比（%）がこれ未満なら「安い」
	int     highPct = 115;                 // これを超えたら「高い」（その間が「ちょうど良い」）
};

// 客の来る時刻の状態（セーブしない。お店を出すたびに数え直す）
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

// 次の客の時刻を決める
inline void Schedule(StallRuntime& rt, const StallRules& r, int64_t nowMs) {
	rt.seed = CrackSystem::Mix(rt.seed + 0x9E3779B9u);
	const int64_t span = r.intervalMaxMs > r.intervalMinMs ? r.intervalMaxMs - r.intervalMinMs : 0;
	rt.nextCustomerMs = nowMs + r.intervalMinMs + (span > 0 ? (int64_t)(rt.seed % (uint32_t)(span + 1)) : 0);
}

} // namespace StallSim

namespace StallConfig {

// stall.json（無い・壊れている所は既定）：
// { "intervalMinSec": 25, "intervalMaxSec": 30, "cheapPct": 90, "highPct": 115 }
inline StallRules Decode(const std::string& text) {
	Json j;
	j.Parse(text);
	StallRules r;
	const int mn = SaveCodec::ReadNonNegInt(j, "intervalMinSec", (int)(r.intervalMinMs / 1000));
	const int mx = SaveCodec::ReadNonNegInt(j, "intervalMaxSec", (int)(r.intervalMaxMs / 1000));
	if (mn >= 1 && mx >= mn) { r.intervalMinMs = (int64_t)mn * 1000; r.intervalMaxMs = (int64_t)mx * 1000; }
	const int cheap = SaveCodec::ReadNonNegInt(j, "cheapPct", r.cheapPct);
	const int high = SaveCodec::ReadNonNegInt(j, "highPct", r.highPct);
	if (cheap >= 1 && high >= cheap) { r.cheapPct = cheap; r.highPct = high; }
	return r;
}

} // namespace StallConfig
