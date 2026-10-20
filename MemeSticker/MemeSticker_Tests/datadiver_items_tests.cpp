#include "gtest/gtest.h"
#include "logic/common/Items.h"      // plugins\DataDiver（追加のインクルードディレクトリ）
#include "logic/common/SaveCodec.h"
#include "logic/dive/Loot.h"
#include "logic/desktop/CrackSystem.h"

//------------------------------------------------------------
// 素材の定義（items.json）
//------------------------------------------------------------
TEST(DDItems, DecodeReadsAndClamps) {
	const ItemCatalog c = ItemConfig::Decode(R"({ "items": [
		{ "id": "txt", "name": "テキスト", "value": 8, "rarity": 1 },
		{ "id": "exe", "name": "実行ファイル", "value": 0, "rarity": 9 },
		{ "id": "txt", "name": "2つ目", "value": 99, "rarity": 2 },
		{ "name": "名前だけ" } ] })");
	ASSERT_EQ((int)c.defs.size(), 2);
	EXPECT_EQ(c.Find("txt")->value, 8);
	EXPECT_EQ(c.Find("exe")->value, 1);    // 値段は1以上
	EXPECT_EQ(c.Find("exe")->rarity, 5);   // レア度は1〜5
	EXPECT_EQ(c.IndexOf("exe"), 1);
	EXPECT_EQ(c.IndexOf("zip"), -1);
}

TEST(DDItems, BrokenOrEmptyIsDefault) {
	EXPECT_EQ(ItemConfig::Decode("{ broken").defs.size(), ItemConfig::Default().defs.size());
	EXPECT_EQ(ItemConfig::Decode(R"({ "items": [] })").defs.size(), ItemConfig::Default().defs.size());
}

//------------------------------------------------------------
// 倉庫（種類ごとの個数）
//------------------------------------------------------------
TEST(DDInventory, AddMergesAndTakeRemovesEmptyRow) {
	std::vector<ItemStack> s;
	Inventory::Add(s, "png", 2);
	Inventory::Add(s, "txt", 1);
	Inventory::Add(s, "png", 3);
	EXPECT_EQ((int)s.size(), 2);
	EXPECT_EQ(Inventory::Count(s, "png"), 5);
	EXPECT_EQ(Inventory::Total(s), 6);
	EXPECT_FALSE(Inventory::Take(s, "txt", 2));   // 足りない
	EXPECT_TRUE(Inventory::Take(s, "txt", 1));
	EXPECT_EQ((int)s.size(), 1);                  // 0個の行は消える
	EXPECT_FALSE(Inventory::Take(s, "zip", 1));
}

TEST(DDInventory, AddIgnoresBadInput) {
	std::vector<ItemStack> s;
	Inventory::Add(s, "", 3);
	Inventory::Add(s, "png", 0);
	Inventory::Add(s, "png", -2);
	EXPECT_TRUE(s.empty());
}

TEST(DDInventory, WorthUsesCatalogValues) {
	const ItemCatalog c = ItemConfig::Default();
	std::vector<ItemStack> s;
	Inventory::Add(s, "txt", 2);      // 8 × 2
	Inventory::Add(s, "sav", 1);      // 150
	Inventory::Add(s, "unknown", 5);  // 数えない
	EXPECT_EQ(Inventory::Worth(s, c), 166);
}

//------------------------------------------------------------
// 倉庫のセーブ
//------------------------------------------------------------
TEST(DDSave, StashRoundTrip) {
	GameState g;
	Inventory::Add(g.stash, "png", 4);
	Inventory::Add(g.stash, "exe", 1);
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(SaveCodec::EncodeSave(g), r));
	EXPECT_EQ(Inventory::Count(r.stash, "png"), 4);
	EXPECT_EQ(Inventory::Count(r.stash, "exe"), 1);
}

TEST(DDSave, Version1HasEmptyStash) {
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 1, "money": 5 })", r));
	EXPECT_TRUE(r.stash.empty());
	EXPECT_EQ(r.money, 5);
}

TEST(DDSave, StashDropsBadRowsAndMergesDuplicates) {
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 2, "stash": [
		{ "id": "png", "n": 2 }, { "id": "", "n": 3 }, { "id": "txt", "n": 0 }, { "id": "png", "n": 1 } ] })", r));
	EXPECT_EQ((int)r.stash.size(), 1);
	EXPECT_EQ(Inventory::Count(r.stash, "png"), 3);
}

//------------------------------------------------------------
// 取り置き
//------------------------------------------------------------
TEST(DDCrack, MoveToReserve) {
	CrackRules rules;
	rules.slotCount = 3;
	rules.reserveCount = 1;
	CrackState s;
	s.seed = 7;
	CrackSystem::EnsureSlots(s, rules);
	CrackSystem::SpawnAt(s, rules, 0, 10);   // 戻り値は上書きされた亀裂。生まれた番号は 1, 2
	CrackSystem::SpawnAt(s, rules, 0, 10);
	const uint32_t a = 1, b = 2;
	EXPECT_EQ(CrackSystem::ReserveFree(s), 1);
	EXPECT_TRUE(CrackSystem::MoveToReserve(s, a));
	EXPECT_EQ(CrackSystem::ActiveCount(s), 1);          // 通常の枠からは消える
	EXPECT_EQ(CrackSystem::ReserveFree(s), 0);
	EXPECT_TRUE(CrackSystem::Find(s, a) != nullptr);     // 取り置きにある
	EXPECT_FALSE(CrackSystem::MoveToReserve(s, b));     // 満杯
	EXPECT_FALSE(CrackSystem::MoveToReserve(s, a));     // 既に取り置き
	EXPECT_FALSE(CrackSystem::MoveToReserve(s, 999));   // 無い番号
}

//------------------------------------------------------------
// 部屋の素材
//------------------------------------------------------------
TEST(DDLoot, TierFromDepth) {
	EXPECT_EQ(Loot::TierOf(2, 2, 6), 1);
	EXPECT_EQ(Loot::TierOf(4, 2, 6), 3);
	EXPECT_EQ(Loot::TierOf(6, 2, 6), 5);
	EXPECT_EQ(Loot::TierOf(99, 2, 6), 5);
	EXPECT_EQ(Loot::TierOf(0, 2, 6), 1);
}

TEST(DDLoot, CountGrowsWithTierAndSameSeedSameResult) {
	const BonusRoom room;
	const ItemCatalog c = ItemConfig::Default();
	const auto a = Loot::Generate(room, c, 123, 1);
	const auto b = Loot::Generate(room, c, 123, 1);
	const auto deep = Loot::Generate(room, c, 123, 5);
	EXPECT_EQ((int)a.size(), 5);
	EXPECT_EQ((int)deep.size(), 9);
	ASSERT_EQ(a.size(), b.size());
	for (size_t i = 0; i < a.size(); ++i)
		EXPECT_TRUE(a[i].x == b[i].x && a[i].y == b[i].y && a[i].item == b[i].item);
}

TEST(DDLoot, InsideRoomAwayFromStartAndRarityCapped) {
	const BonusRoom room;
	const ItemCatalog c = ItemConfig::Default();
	for (uint32_t seed = 1; seed <= 30; ++seed) {
		for (const Pickup& p : Loot::Generate(room, c, seed, 1)) {
			EXPECT_TRUE(p.x > 0 && p.x < room.worldW && p.y > 0 && p.y < room.worldH);
			const float dx = p.x - room.px, dy = p.y - room.py;
			EXPECT_TRUE(dx * dx + dy * dy >= 300.0f * 300.0f);
			EXPECT_TRUE(c.defs[(size_t)p.item].rarity <= 2);   // 浅い亀裂（段1）はレア度2まで
		}
	}
}

TEST(DDLoot, WalkingOverPicksUpOnce) {
	BonusRoom room;
	Pickup p;
	p.x = room.px + 100.0f;
	p.y = room.py;
	p.item = 3;
	room.pickups.push_back(p);
	DiveCommand c;
	c.moveX = 1;
	for (int i = 0; i < 60; ++i) BonusRoomSim::Step(room, c);   // 480px 進む
	ASSERT_EQ((int)room.bag.size(), 1);
	EXPECT_EQ(room.bag[0], 3);
	EXPECT_TRUE(room.pickups[0].taken);
}

TEST(DDLoot, PutIntoStash) {
	const ItemCatalog c = ItemConfig::Default();
	std::vector<ItemStack> stash;
	Inventory::Add(stash, "txt", 1);
	Loot::PutInto(stash, { 0, 0, 2, 99, -1 }, c);   // 範囲外の番号は捨てる
	EXPECT_EQ(Inventory::Count(stash, "txt"), 3);
	EXPECT_EQ(Inventory::Count(stash, "png"), 1);
	EXPECT_EQ(Inventory::Total(stash), 4);
}
