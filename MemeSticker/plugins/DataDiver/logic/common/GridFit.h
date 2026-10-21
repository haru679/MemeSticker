//============================================================
// GridFit — セーブを読んだ後に、マス目を今の大きさ（stash.json）に合わせる
//
//   ストレージ・携帯メモリ・お店の在庫を、それぞれ今の大きさに合わせ、置き方を確かめる（はみ出し・重なり）。
//   外れた物は捨てずに、ほかの入れ物へ左上から入れ直す：
//     ストレージから外れた物・版3以前の倉庫  → ストレージ → 携帯メモリ
//     携帯メモリ・お店の在庫から外れた物      → ストレージ → 携帯メモリ（値札は外す）
//     露店の棚（版5まで）                     → お店の在庫（値札はそのまま） → ストレージ → 携帯メモリ
//   それでも入らない物だけ捨てる（捨てた数を返す。大きさを大きく縮めた時くらいしか起きない）。
//   Windows にも基盤にも触らない（テストから使う）。
//============================================================
#pragma once
#include "GameState.h"
#include "StashGrid.h"

namespace GridFit {

inline int Apply(GameState& g, const ItemCatalog& cat, const StashSizes& z) {
	std::vector<ItemStack> spill = Grid::Normalize(g.storage, cat, z.storageW, z.storageH);
	for (const ItemStack& s : Grid::Normalize(g.memory, cat, z.memoryW, z.memoryH)) Inventory::Add(spill, s.id, s.rarity, s.count);
	for (const ItemStack& s : Grid::Normalize(g.shopStock, cat, z.shopW, z.shopH)) Inventory::Add(spill, s.id, s.rarity, s.count);
	for (const ItemStack& s : g.legacyStash) Inventory::Add(spill, s.id, s.rarity, s.count);
	g.legacyStash.clear();
	for (const StallSlot& slot : g.legacyStall) {
		if (slot.Empty()) continue;
		GridItem it{ slot.id, slot.rarity };
		it.price = slot.price;
		if (Grid::FindSpot(g.shopStock, cat, it.id, it.x, it.y, it.rot) && Grid::Place(g.shopStock, cat, it) >= 0) continue;
		Inventory::Add(spill, slot.id, slot.rarity, 1);
	}
	g.legacyStall.clear();
	if (spill.empty()) return 0;
	const std::vector<ItemStack> left = Grid::AddAll(g.storage, cat, spill);
	const std::vector<ItemStack> lost = Grid::AddAll(g.memory, cat, left);
	return Inventory::Total(lost);
}

} // namespace GridFit
