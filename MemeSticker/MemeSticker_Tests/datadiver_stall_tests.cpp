#include "gtest/gtest.h"
#include "logic/desktop/StallSim.h"   // plugins\DataDiver（追加のインクルードディレクトリ）
#include "logic/common/SaveCodec.h"

namespace {
	ItemCatalog Catalog() { return ItemConfig::Default(); }   // txt=8 / png=18 / exe=90 …（★1 の値段）
}

//------------------------------------------------------------
// 反応：本当の値段に対する値札の比で3段階
//------------------------------------------------------------
TEST(DDStall, ReactionByRatio) {
	const StallRules r;   // 安い < 90% ≦ ちょうど良い ≦ 115% < 高い
	EXPECT_EQ(StallSim::ReactionOf(89, 100, r), StallSim::Reaction::Cheap);
	EXPECT_EQ(StallSim::ReactionOf(90, 100, r), StallSim::Reaction::Fair);
	EXPECT_EQ(StallSim::ReactionOf(115, 100, r), StallSim::Reaction::Fair);
	EXPECT_EQ(StallSim::ReactionOf(116, 100, r), StallSim::Reaction::High);
	EXPECT_EQ(StallSim::ReactionOf(10, 0, r), StallSim::Reaction::High);   // 知らない物は買わない
}

//------------------------------------------------------------
// 品出し：値段の高い物から、空いている棚へ。倉庫から抜ける。値札は本当の値段
//------------------------------------------------------------
TEST(DDStall, StockTakesMostValuableFirst) {
	const ItemCatalog cat = Catalog();
	const StallRules r;
	std::vector<ItemStack> stash;
	Inventory::Add(stash, "txt", 1, 3);
	Inventory::Add(stash, "exe", 3, 1);
	std::vector<StallSlot> slots;
	EXPECT_EQ(StallSim::Stock(slots, stash, cat, r), 4);
	ASSERT_EQ((int)slots.size(), 4);
	EXPECT_EQ(slots[0].id, std::string("exe"));
	EXPECT_EQ(slots[0].price, (int)cat.ValueOf("exe", 3));
	EXPECT_EQ(slots[1].id, std::string("txt"));
	EXPECT_EQ(Inventory::Total(stash), 0);
	// 棚が埋まっていれば何もしない
	Inventory::Add(stash, "png", 1, 2);
	EXPECT_EQ(StallSim::Stock(slots, stash, cat, r), 0);
	EXPECT_EQ(Inventory::Total(stash), 2);
}

TEST(DDStall, WithdrawReturnsToStash) {
	const ItemCatalog cat = Catalog();
	const StallRules r;
	std::vector<ItemStack> stash;
	Inventory::Add(stash, "png", 2, 1);
	std::vector<StallSlot> slots;
	StallSim::Stock(slots, stash, cat, r);
	EXPECT_TRUE(StallSim::Withdraw(slots, 0, stash));
	EXPECT_TRUE(slots[0].Empty());
	EXPECT_EQ(Inventory::Count(stash, "png", 2), 1);
	EXPECT_FALSE(StallSim::Withdraw(slots, 0, stash));   // 空の棚
	EXPECT_FALSE(StallSim::Withdraw(slots, 9, stash));   // 範囲外
}

TEST(DDStall, AdjustPriceStepsAndFloor) {
	const StallRules r;   // 10% ずつ
	std::vector<StallSlot> slots(2);
	slots[0] = StallSlot{ "txt", 1, 100, 3 };
	EXPECT_TRUE(StallSim::AdjustPrice(slots, 0, +1, r));
	EXPECT_EQ(slots[0].price, 110);
	EXPECT_EQ(slots[0].reaction, 0);   // 値札を変えたら前の反応は消える
	slots[1] = StallSlot{ "txt", 1, 3, 0 };
	EXPECT_TRUE(StallSim::AdjustPrice(slots, 1, -1, r));   // 10% が1未満でも1は動く
	EXPECT_EQ(slots[1].price, 2);
	StallSim::AdjustPrice(slots, 1, -1, r);
	EXPECT_FALSE(StallSim::AdjustPrice(slots, 1, -1, r));  // 1未満にはしない
	EXPECT_EQ(slots[1].price, 1);
}

//------------------------------------------------------------
// 客：時刻が来たら1人。ちょうど良い・安いなら売れる、高いなら戻して反応を残す
//------------------------------------------------------------
TEST(DDStall, CustomerBuysFairAndLeavesHigh) {
	const ItemCatalog cat = Catalog();
	StallRules r;
	r.intervalMinMs = r.intervalMaxMs = 1000;
	std::vector<StallSlot> slots(1);
	slots[0] = StallSlot{ "exe", 1, (int)cat.ValueOf("exe", 1), 0 };
	StallRuntime rt;
	int money = 10;

	// 最初の呼び出しは時刻を決めるだけ
	EXPECT_FALSE(StallSim::Advance(slots, rt, r, cat, 0, money).happened);
	EXPECT_EQ(rt.nextCustomerMs, 1000);
	EXPECT_FALSE(StallSim::Advance(slots, rt, r, cat, 999, money).happened);

	const StallSim::Visit v = StallSim::Advance(slots, rt, r, cat, 1000, money);
	ASSERT_TRUE(v.happened);
	EXPECT_TRUE(v.sold);
	EXPECT_EQ(v.reaction, StallSim::Reaction::Fair);
	EXPECT_EQ(money, 10 + 90);
	EXPECT_TRUE(slots[0].Empty());
	EXPECT_EQ(rt.nextCustomerMs, 2000);   // 次は今から数え直す

	// 高い値札：戻して、反応を値札に残す
	slots[0] = StallSlot{ "txt", 1, 100, 0 };
	const StallSim::Visit h = StallSim::Advance(slots, rt, r, cat, 2000, money);
	ASSERT_TRUE(h.happened);
	EXPECT_FALSE(h.sold);
	EXPECT_EQ(h.reaction, StallSim::Reaction::High);
	EXPECT_EQ(slots[0].reaction, (int)StallSim::Reaction::High);
	EXPECT_EQ(money, 100);
}

TEST(DDStall, NoCustomerWhenShelfEmpty) {
	const ItemCatalog cat = Catalog();
	StallRules r;
	r.intervalMinMs = r.intervalMaxMs = 1000;
	std::vector<StallSlot> slots(4);
	StallRuntime rt;
	int money = 0;
	StallSim::Advance(slots, rt, r, cat, 0, money);
	EXPECT_FALSE(StallSim::Advance(slots, rt, r, cat, 1000, money).happened);
	EXPECT_EQ(rt.nextCustomerMs, 2000);   // 時刻だけ先へ送る
	EXPECT_EQ(money, 0);
}

//------------------------------------------------------------
// 設定とセーブ
//------------------------------------------------------------
TEST(DDStall, ConfigDecodeAndClamp) {
	const StallRules r = StallConfig::Decode(R"({ "slots": 6, "intervalMinSec": 5, "intervalMaxSec": 3, "cheapPct": 80, "highPct": 120 })");
	EXPECT_EQ(r.slotCount, 6);
	EXPECT_EQ(r.intervalMinMs, StallRules{}.intervalMinMs);   // 最小 > 最大は既定のまま
	EXPECT_EQ(r.cheapPct, 80);
	EXPECT_EQ(r.highPct, 120);
	const StallRules d = StallConfig::Decode("{ broken");
	EXPECT_EQ(d.slotCount, 4);
}

TEST(DDStall, SaveRoundTripKeepsShelf) {
	GameState g;
	g.stall.resize(3);
	g.stall[0] = StallSlot{ "png", 3, 47, 3 };
	g.stall[2] = StallSlot{ "sav", 5, 1050, 0 };
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(SaveCodec::EncodeSave(g), r));
	ASSERT_EQ((int)r.stall.size(), 3);
	EXPECT_EQ(r.stall[0].id, std::string("png"));
	EXPECT_EQ(r.stall[0].rarity, 3);
	EXPECT_EQ(r.stall[0].price, 47);
	EXPECT_EQ(r.stall[0].reaction, 3);
	EXPECT_TRUE(r.stall[1].Empty());   // 空の枠も位置を保つ
	EXPECT_EQ(r.stall[2].price, 1050);
}

TEST(DDStall, OldSaveHasEmptyShelf) {
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 2, "money": 3 })", r));
	EXPECT_TRUE(r.stall.empty());
	EXPECT_EQ(r.money, 3);
}
