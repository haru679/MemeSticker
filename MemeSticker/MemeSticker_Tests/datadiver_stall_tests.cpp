#include "gtest/gtest.h"
#include "logic/desktop/StallSim.h"   // plugins\DataDiver（追加のインクルードディレクトリ）
#include "logic/common/GridFit.h"
#include "logic/common/SaveCodec.h"

//------------------------------------------------------------
// 反応：本当の値段に対する値札の比で3段階（お店の客の反応の決まり）
//------------------------------------------------------------
TEST(DDStall, ReactionByRatio) {
	const StallRules r;   // 安い < 90% ≦ ちょうど良い ≦ 115% < 高い
	EXPECT_EQ(StallSim::ReactionOf(89, 100, r), StallSim::Reaction::Cheap);
	EXPECT_EQ(StallSim::ReactionOf(90, 100, r), StallSim::Reaction::Fair);
	EXPECT_EQ(StallSim::ReactionOf(115, 100, r), StallSim::Reaction::Fair);
	EXPECT_EQ(StallSim::ReactionOf(116, 100, r), StallSim::Reaction::High);
	EXPECT_EQ(StallSim::ReactionOf(10, 0, r), StallSim::Reaction::High);   // 知らない物は買わない
}

TEST(DDStall, ScheduleWithinInterval) {
	StallRules r;
	r.intervalMinMs = 1000; r.intervalMaxMs = 2000;
	StallRuntime rt;
	for (int i = 0; i < 50; ++i) {
		StallSim::Schedule(rt, r, 5000);
		EXPECT_GE(rt.nextCustomerMs, 6000);
		EXPECT_LE(rt.nextCustomerMs, 7000);
	}
}

//------------------------------------------------------------
// 設定
//------------------------------------------------------------
TEST(DDStall, ConfigDecodeAndClamp) {
	const StallRules r = StallConfig::Decode(R"({ "intervalMinSec": 5, "intervalMaxSec": 3, "cheapPct": 80, "highPct": 120 })");
	EXPECT_EQ(r.intervalMinMs, StallRules{}.intervalMinMs);   // 最小 > 最大は既定のまま
	EXPECT_EQ(r.cheapPct, 80);
	EXPECT_EQ(r.highPct, 120);
	const StallRules d = StallConfig::Decode("{ broken");
	EXPECT_EQ(d.highPct, 115);
}

//------------------------------------------------------------
// 露店の棚（版5まで）は、起動時にお店の在庫へ移る（値札はそのまま）
//------------------------------------------------------------
TEST(DDStall, OldShelfMovesIntoShopStock) {
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 5, "stall": [
		{ "id": "png", "r": 3, "p": 47, "e": 3 }, {}, { "id": "sav", "r": 5, "p": 1050 } ] })", r));
	ASSERT_EQ((int)r.legacyStall.size(), 3);
	EXPECT_EQ(GridFit::Apply(r, ItemConfig::Default(), StashSizes{}), 0);
	EXPECT_TRUE(r.legacyStall.empty());
	ASSERT_EQ(Grid::Total(r.shopStock), 2);
	int png = -1, sav = -1;
	for (int i = 0; i < 2; ++i) (r.shopStock.items[(size_t)i].id == "png" ? png : sav) = i;
	EXPECT_EQ(r.shopStock.items[(size_t)png].price, 47);
	EXPECT_EQ(r.shopStock.items[(size_t)sav].price, 1050);
	// 棚はもう書かない
	GameState again;
	ASSERT_TRUE(SaveCodec::DecodeSave(SaveCodec::EncodeSave(r), again));
	EXPECT_TRUE(again.legacyStall.empty());
}

TEST(DDStall, OldSaveHasEmptyShelf) {
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 2, "money": 3 })", r));
	EXPECT_TRUE(r.legacyStall.empty());
	EXPECT_EQ(r.money, 3);
}
