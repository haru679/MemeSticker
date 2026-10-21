#include "gtest/gtest.h"
#include "logic/common/Items.h"      // plugins\DataDiver（追加のインクルードディレクトリ）
#include "logic/common/SaveCodec.h"
#include "logic/dive/Loot.h"
#include "logic/desktop/CrackSystem.h"

//------------------------------------------------------------
// 素材の定義（items.json）
//------------------------------------------------------------
TEST(DDItems, DecodeReadsAndClamps) {
	const ItemCatalog c = ItemConfig::Decode(R"({ "rarityValue": [100, 200, 300, 400, 500], "items": [
		{ "id": "txt", "name": "テキスト", "category": "文書", "value": 8, "weight": 10, "rarityMin": 1, "rarityMax": 4 },
		{ "id": "exe", "name": "実行ファイル", "value": 0, "weight": 0, "rarityMin": 9, "rarityMax": 2 },
		{ "id": "txt", "name": "2つ目", "value": 99 },
		{ "name": "名前だけ" } ] })");
	ASSERT_EQ((int)c.defs.size(), 2);
	EXPECT_EQ(c.Find("txt")->value, 8);
	EXPECT_EQ(c.Find("txt")->category, std::string("文書"));
	EXPECT_EQ(c.Find("exe")->value, 1);       // 値段は1以上
	EXPECT_EQ(c.Find("exe")->weight, 1);      // 出やすさは1以上
	EXPECT_EQ(c.Find("exe")->rarityMin, 2);   // 1〜5に丸めて、最小>最大なら入れ替え
	EXPECT_EQ(c.Find("exe")->rarityMax, 5);
	EXPECT_EQ(c.rarityValuePct[1], 200);
	EXPECT_EQ(c.IndexOf("exe"), 1);
	EXPECT_EQ(c.IndexOf("zip"), -1);
}

TEST(DDItems, BrokenOrEmptyIsDefault) {
	EXPECT_EQ(ItemConfig::Decode("{ broken").defs.size(), ItemConfig::Default().defs.size());
	EXPECT_EQ(ItemConfig::Decode(R"({ "items": [] })").defs.size(), ItemConfig::Default().defs.size());
}

TEST(DDItems, ValueGrowsWithRarity) {
	const ItemCatalog c = ItemConfig::Default();   // png は 1マス110 × 4マス = 440
	EXPECT_EQ(c.ValueOf("png", 1), 440);
	EXPECT_EQ(c.ValueOf("png", 3), 440 * 260 / 100);
	EXPECT_EQ(c.ValueOf("png", 9), 440 * 700 / 100);   // 範囲外は端に丸める
	EXPECT_EQ(c.ValueOf("unknown", 1), 0);
}

//------------------------------------------------------------
// 値段は1マスあたり：マスの数 × 1マスの値段 × 形の複雑さ（外枠の空きマス1つにつき +10%）
//------------------------------------------------------------
TEST(DDItems, ValueFromCellsAndShape) {
	const ItemCatalog c = ItemConfig::Default();
	EXPECT_EQ(c.Find("txt")->value, 100);            // 1マス × 100（基準）
	EXPECT_EQ(c.Find("log")->value, 200);            // 2マス × 100（大きい物は、その分だけ高い）
	EXPECT_EQ(c.Find("mp3")->value, 396);            // L字：3マス × 120 × 1.1（外枠 2×2 に空き1）
	EXPECT_EQ(c.Find("exe")->value, 1200);           // L字：4マス × 250 × 1.2（外枠 3×2 に空き2）
	// items.json：cellValue があれば value より優先。shapeBonusPct で形の割り増しを変えられる
	const ItemCatalog j = ItemConfig::Decode(R"({ "shapeBonusPct": 50, "items": [
		{ "id": "a", "value": 99, "cellValue": 10, "shape": ["XX", "X."] },
		{ "id": "b", "value": 7 } ] })");
	EXPECT_EQ(j.Find("a")->value, 45);               // 3マス × 10 × 1.5
	EXPECT_EQ(j.Find("b")->value, 7);                // cellValue が無ければ value のまま
	// 1マスあたりで見ると、大きい物が損をしない（同じ1マスの値段なら、マス1つあたりの値段は同じかそれ以上）
	const ItemDef* png = c.Find("png");
	EXPECT_GE(png->value / 4, png->cellValue);
}

//------------------------------------------------------------
// 倉庫（種類 × レア度ごとの個数）
//------------------------------------------------------------
TEST(DDInventory, SameKindDifferentRarityAreSeparateRows) {
	std::vector<ItemStack> s;
	Inventory::Add(s, "png", 1, 2);
	Inventory::Add(s, "png", 3, 1);
	Inventory::Add(s, "png", 1, 3);
	EXPECT_EQ((int)s.size(), 2);
	EXPECT_EQ(Inventory::Count(s, "png", 1), 5);
	EXPECT_EQ(Inventory::Count(s, "png", 3), 1);
	EXPECT_EQ(Inventory::CountKind(s, "png"), 6);
	EXPECT_EQ(Inventory::Total(s), 6);
}

TEST(DDInventory, TakeRemovesEmptyRow) {
	std::vector<ItemStack> s;
	Inventory::Add(s, "txt", 2, 1);
	EXPECT_FALSE(Inventory::Take(s, "txt", 1, 1));   // レア度が違う
	EXPECT_FALSE(Inventory::Take(s, "txt", 2, 2));   // 足りない
	EXPECT_TRUE(Inventory::Take(s, "txt", 2, 1));
	EXPECT_TRUE(s.empty());
}

TEST(DDInventory, AddIgnoresBadInputAndClampsRarity) {
	std::vector<ItemStack> s;
	Inventory::Add(s, "", 1, 3);
	Inventory::Add(s, "png", 1, 0);
	Inventory::Add(s, "png", 1, -2);
	EXPECT_TRUE(s.empty());
	Inventory::Add(s, "png", 8, 1);
	EXPECT_EQ(Inventory::Count(s, "png", 5), 1);
}

TEST(DDInventory, WorthUsesRarity) {
	const ItemCatalog c = ItemConfig::Default();
	std::vector<ItemStack> s;
	Inventory::Add(s, "txt", 1, 2);      // 100 × 2
	Inventory::Add(s, "sav", 5, 1);      // (600 × 2マス) × 7
	Inventory::Add(s, "unknown", 1, 5);  // 数えない
	EXPECT_EQ(Inventory::Worth(s, c), 200 + 8400);
}

//------------------------------------------------------------
// 前の版（3以前）の倉庫：legacyStash に読む（起動時にストレージへ詰め直す。書かない）
//------------------------------------------------------------
TEST(DDSave, Version1HasEmptyStash) {
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 1, "money": 5 })", r));
	EXPECT_TRUE(r.legacyStash.empty());
	EXPECT_TRUE(r.storage.items.empty());
	EXPECT_EQ(r.money, 5);
}

TEST(DDSave, StashDropsBadRowsAndMergesDuplicates) {
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 2, "stash": [
		{ "id": "png", "n": 2 }, { "id": "", "n": 3 }, { "id": "txt", "n": 0 },
		{ "id": "png", "r": 1, "n": 1 }, { "id": "png", "r": 9, "n": 1 } ] })", r));
	EXPECT_EQ((int)r.legacyStash.size(), 2);
	EXPECT_EQ(Inventory::Count(r.legacyStash, "png", 1), 3);   // r が無ければ ★1
	EXPECT_EQ(Inventory::Count(r.legacyStash, "png", 5), 1);   // 範囲外は丸める
}

TEST(DDSave, LegacyStashIsNotWritten) {
	GameState g;
	Inventory::Add(g.legacyStash, "png", 1, 2);
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(SaveCodec::EncodeSave(g), r));
	EXPECT_TRUE(r.legacyStash.empty());   // 版4では読まない（起動時に移し終えている）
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
		EXPECT_TRUE(a[i].x == b[i].x && a[i].y == b[i].y && a[i].item == b[i].item && a[i].rarity == b[i].rarity);
}

TEST(DDLoot, RarityWithinKindRangeAndTierCap) {
	const BonusRoom room;
	const ItemCatalog c = ItemConfig::Default();
	for (int tier = 1; tier <= 5; ++tier) {
		for (uint32_t seed = 1; seed <= 40; ++seed) {
			for (const Pickup& p : Loot::Generate(room, c, seed, tier)) {
				const ItemDef& d = c.defs[(size_t)p.item];
				EXPECT_TRUE(p.rarity >= d.rarityMin && p.rarity <= d.rarityMax);
				EXPECT_TRUE(p.rarity <= Loot::MaxRarity(tier));
				EXPECT_TRUE(p.x > 0 && p.x < room.worldW && p.y > 0 && p.y < room.worldH);
				const float dx = p.x - room.px, dy = p.y - room.py;
				EXPECT_TRUE(dx * dx + dy * dy >= 300.0f * 300.0f);
			}
		}
	}
}

TEST(DDLoot, ShallowCracksNeverDropHighOnlyKinds) {
	const BonusRoom room;
	const ItemCatalog c = ItemConfig::Default();   // .exe は ★3から、.sav は ★4から
	for (uint32_t seed = 1; seed <= 60; ++seed)
		for (const Pickup& p : Loot::Generate(room, c, seed, 1)) {   // 段1：★2まで
			EXPECT_NE(c.defs[(size_t)p.item].id, std::string("exe"));
			EXPECT_NE(c.defs[(size_t)p.item].id, std::string("sav"));
		}
}

TEST(DDLoot, DeepCracksGiveHigherRarityOnAverage) {
	const BonusRoom room;
	const ItemCatalog c = ItemConfig::Default();
	long long sumShallow = 0, nShallow = 0, sumDeep = 0, nDeep = 0;
	for (uint32_t seed = 1; seed <= 60; ++seed) {
		for (const Pickup& p : Loot::Generate(room, c, seed, 1)) { sumShallow += p.rarity; ++nShallow; }
		for (const Pickup& p : Loot::Generate(room, c, seed, 5)) { sumDeep += p.rarity; ++nDeep; }
	}
	EXPECT_TRUE(sumDeep * nShallow > sumShallow * nDeep * 2);   // 平均で2倍以上
}

TEST(DDLoot, WalkingOverPicksUpOnce) {
	BonusRoom room;
	Pickup p;
	p.x = room.px + 100.0f;
	p.y = room.py;
	p.item = 3;
	p.rarity = 4;
	room.pickups.push_back(p);
	DiveCommand c;
	c.moveX = 1;
	for (int i = 0; i < 60; ++i) BonusRoomSim::Step(room, c);   // 480px 進む
	ASSERT_EQ((int)room.bag.size(), 1);
	EXPECT_EQ(room.bag[0].item, 3);
	EXPECT_EQ(room.bag[0].rarity, 4);
	EXPECT_TRUE(room.pickups[0].taken);
}

TEST(DDLoot, PutIntoStash) {
	const ItemCatalog c = ItemConfig::Default();
	std::vector<ItemStack> stash;
	Inventory::Add(stash, "txt", 1, 1);
	Loot::PutInto(stash, { { 0, 1 }, { 0, 1 }, { 0, 3 }, { 2, 2 }, { 99, 1 }, { -1, 1 } }, c);   // 範囲外の番号は捨てる
	EXPECT_EQ(Inventory::Count(stash, "txt", 1), 3);
	EXPECT_EQ(Inventory::Count(stash, "txt", 3), 1);
	EXPECT_EQ(Inventory::Count(stash, "png", 2), 1);
	EXPECT_EQ(Inventory::Total(stash), 5);
}

//------------------------------------------------------------
// 入っている亀裂は、時間の入れ替わりで消えない
//------------------------------------------------------------
TEST(DDCrack, ProtectedIsNotReplaced) {
	CrackRules rules;
	rules.slotCount = 2;
	CrackState s;
	s.seed = 3;
	CrackSystem::EnsureSlots(s, rules);
	CrackSystem::SpawnAt(s, rules, 0, 10);   // 1
	CrackSystem::SpawnAt(s, rules, 0, 10);   // 2
	s.protectedId = 1;                       // 一番古い 1 に入っている
	EXPECT_EQ(CrackSystem::NextToBeReplaced(s), 2u);
	EXPECT_EQ(CrackSystem::SpawnAt(s, rules, 0, 10), 2u);   // 2 が上書きされる
	EXPECT_TRUE(CrackSystem::Find(s, 1) != nullptr);
	EXPECT_EQ(CrackSystem::SpawnAt(s, rules, 0, 10), 3u);   // 次は 3（1 は守られたまま）
	EXPECT_TRUE(CrackSystem::Find(s, 1) != nullptr);
}

TEST(DDCrack, OnlySlotProtectedSpawnsNothing) {
	CrackRules rules;
	rules.slotCount = 1;
	CrackState s;
	s.seed = 3;
	CrackSystem::EnsureSlots(s, rules);
	CrackSystem::SpawnAt(s, rules, 0, 10);
	s.protectedId = 1;
	const uint32_t next = s.nextId;
	EXPECT_EQ(CrackSystem::SpawnAt(s, rules, 0, 10), 0u);
	EXPECT_EQ(s.nextId, next);                 // 生まれていない
	EXPECT_TRUE(CrackSystem::Find(s, 1) != nullptr);
}

TEST(DDCrack, IsReserved) {
	CrackRules rules;
	rules.slotCount = 2;
	rules.reserveCount = 1;
	CrackState s;
	CrackSystem::EnsureSlots(s, rules);
	CrackSystem::SpawnAt(s, rules, 0, 10);
	EXPECT_FALSE(CrackSystem::IsReserved(s, 1));
	CrackSystem::MoveToReserve(s, 1);
	EXPECT_TRUE(CrackSystem::IsReserved(s, 1));
}
