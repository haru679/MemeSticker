//============================================================
// StallSlot — 露店の棚の1枠（何を・いくらで並べているか）
//   セーブする状態（GameState）と露店のロジック（StallSim.h）の両方から使うので、ここだけ分けてある。
//============================================================
#pragma once
#include <string>

struct StallSlot {
	std::string id;          // 素材の種類（空 = 何も並べていない）
	int         rarity = 1;  // 1〜5
	int         price = 0;   // 値札（1以上）
	int         reaction = 0;   // 最後に客が見せた反応（0 = まだ無い / StallSim::Reaction の番号）。見ていない間の反応を値札に残す

	bool Empty() const { return id.empty(); }
};
