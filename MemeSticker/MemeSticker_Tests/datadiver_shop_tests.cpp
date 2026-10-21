#include "gtest/gtest.h"
#include "logic/desktop/ShopSim.h"     // plugins\DataDiver（追加のインクルードディレクトリ）
#include "logic/common/GridFit.h"
#include "logic/common/SaveCodec.h"
#include "logic/dive/BonusRoom.h"

namespace {
	ItemCatalog Catalog() { return ItemConfig::Default(); }   // txt=100 / png=440 / exe=1200 …（★1 の値段。1マスあたりから作る）
	StashGrid Stock() { StashGrid g; g.w = 4; g.h = 3; return g; }
	StallRules EveryHalfSecond() { StallRules r; r.intervalMinMs = r.intervalMaxMs = 500; return r; }
}

//------------------------------------------------------------
// 値札：0 は値札なし。6桁まで。同じ種類 × レア度は前の値札を引き継ぐ
//------------------------------------------------------------
TEST(DDShop, SetPriceClampsAndRemembers) {
	StashGrid stock = Stock();
	stock.items.push_back(GridItem{ "png", 2 });
	std::vector<PriceMemo> memo;
	EXPECT_TRUE(ShopSim::SetPrice(stock, 0, 1234567, memo));
	EXPECT_EQ(stock.items[0].price, 999999);
	EXPECT_EQ(ShopSim::MemoPrice(memo, "png", 2), 999999);
	EXPECT_TRUE(ShopSim::SetPrice(stock, 0, 40, memo));
	EXPECT_EQ(ShopSim::MemoPrice(memo, "png", 2), 40);
	EXPECT_EQ(ShopSim::MemoPrice(memo, "png", 3), 0);   // レア度が違えば別
	EXPECT_TRUE(ShopSim::SetPrice(stock, 0, 0, memo));   // 値札を外しても、引き継ぎの値段は残す
	EXPECT_EQ(ShopSim::MemoPrice(memo, "png", 2), 40);
	EXPECT_FALSE(ShopSim::SetPrice(stock, 5, 10, memo));
}

TEST(DDShop, PrepareForStockUsesMemo) {
	std::vector<PriceMemo> memo;
	ShopSim::RememberPrice(memo, "exe", 3, 260);
	GridItem a{ "exe", 3 }; a.locked = true; a.reaction = 3;
	ShopSim::PrepareForStock(a, memo);
	EXPECT_EQ(a.price, 260);
	EXPECT_FALSE(a.locked);
	EXPECT_EQ(a.reaction, 0);
	GridItem b{ "exe", 4 };
	ShopSim::PrepareForStock(b, memo);
	EXPECT_EQ(b.price, 0);   // 初めての物は値札なし（0 から当たりをつける）
	ShopSim::ClearTag(a);
	EXPECT_EQ(a.price, 0);
}

//------------------------------------------------------------
// 客：値札の付いた物から手に取る。売れたら記録、高ければ値札に反応
//------------------------------------------------------------
TEST(DDShop, NoCustomerForUntaggedStock) {
	const ItemCatalog cat = Catalog();
	const StallRules r = EveryHalfSecond();
	StashGrid stock = Stock();
	stock.items.push_back(GridItem{ "png", 1 });   // 値札なし
	StallRuntime rt;
	int money = 0;
	std::vector<PriceRecord> recs;
	std::vector<VisitRecord> visits;
	ShopSim::Advance(stock, rt, r, cat, 0, money, recs, visits);
	EXPECT_FALSE(ShopSim::Advance(stock, rt, r, cat, 500, money, recs, visits).happened);
	EXPECT_EQ(Grid::Total(stock), 1);
	EXPECT_EQ(rt.nextCustomerMs, 1000);   // 時刻だけ先へ送る
}

TEST(DDShop, SellsAndRecords) {
	const ItemCatalog cat = Catalog();
	const StallRules r = EveryHalfSecond();
	StashGrid stock = Stock();
	GridItem it{ "exe", 1 }; it.price = (int)cat.ValueOf("exe", 1);   // ちょうど良い
	stock.items.push_back(it);
	StallRuntime rt;
	int money = 5;
	std::vector<PriceRecord> recs;
	std::vector<VisitRecord> visits;
	ShopSim::Advance(stock, rt, r, cat, 0, money, recs, visits);
	const ShopSim::Visit v = ShopSim::Advance(stock, rt, r, cat, 500, money, recs, visits);
	ASSERT_TRUE(v.happened);
	EXPECT_TRUE(v.sold);
	EXPECT_EQ(v.item.id, std::string("exe"));
	EXPECT_EQ(money, 5 + 1200);
	EXPECT_EQ(Grid::Total(stock), 0);
	ASSERT_EQ((int)visits.size(), 1);
	EXPECT_EQ(visits[0].price, 1200);
	EXPECT_EQ(visits[0].reaction, (int)StallSim::Reaction::Fair);
	EXPECT_TRUE(visits[0].Sold());
	ASSERT_EQ((int)recs.size(), 1);
	EXPECT_EQ(recs[0].okMax, 1200);
	EXPECT_EQ(recs[0].highMin, 0);
}

TEST(DDShop, HighPriceStaysWithReaction) {
	const ItemCatalog cat = Catalog();
	const StallRules r = EveryHalfSecond();
	StashGrid stock = Stock();
	GridItem it{ "txt", 1 }; it.price = 500;
	stock.items.push_back(it);
	StallRuntime rt;
	int money = 0;
	std::vector<PriceRecord> recs;
	std::vector<VisitRecord> visits;
	ShopSim::Advance(stock, rt, r, cat, 0, money, recs, visits);
	const ShopSim::Visit v = ShopSim::Advance(stock, rt, r, cat, 500, money, recs, visits);
	ASSERT_TRUE(v.happened);
	EXPECT_FALSE(v.sold);
	EXPECT_EQ(stock.items[0].reaction, (int)StallSim::Reaction::High);
	ASSERT_EQ((int)visits.size(), 1);                 // 売れなくても客の反応は残る
	EXPECT_FALSE(visits[0].Sold());
	EXPECT_EQ(visits[0].price, 500);
	EXPECT_EQ(visits[0].reaction, (int)StallSim::Reaction::High);
	EXPECT_EQ(money, 0);
	ASSERT_EQ((int)recs.size(), 1);
	EXPECT_EQ(recs[0].highMin, 500);
	// もっと安い値札で「高い」と言われたら、境目が下がる
	ShopSim::Record(recs, "txt", 1, 300, StallSim::Reaction::High);
	EXPECT_EQ(recs[0].highMin, 300);
	ShopSim::Record(recs, "txt", 1, 400, StallSim::Reaction::High);
	EXPECT_EQ(recs[0].highMin, 300);
}

TEST(DDShop, RecordKeepsBoundsPerReaction) {
	std::vector<PriceRecord> recs;
	ShopSim::Record(recs, "png", 2, 300, StallSim::Reaction::Cheap);
	ShopSim::Record(recs, "png", 2, 250, StallSim::Reaction::Cheap);   // 安いの境目は一番高い値段のまま
	ShopSim::Record(recs, "png", 2, 500, StallSim::Reaction::Fair);
	ShopSim::Record(recs, "png", 2, 420, StallSim::Reaction::Fair);
	ShopSim::Record(recs, "png", 2, 700, StallSim::Reaction::High);
	ShopSim::Record(recs, "png", 2, 900, StallSim::Reaction::High);    // 高いの境目は一番安い値段のまま
	ASSERT_EQ((int)recs.size(), 1);
	EXPECT_EQ(recs[0].cheapMax, 300);
	EXPECT_EQ(recs[0].fairMin, 420);
	EXPECT_EQ(recs[0].fairMax, 500);
	EXPECT_EQ(recs[0].highMin, 700);
	EXPECT_EQ(recs[0].okMax, 500);
	ShopSim::Record(recs, "png", 3, 100, StallSim::Reaction::Fair);    // ★が違えば別の記録
	EXPECT_EQ((int)recs.size(), 2);
}

TEST(DDShop, PriceRecordsSaveAndOldRecords) {
	GameState g;
	g.priceRecords.push_back(PriceRecord{ "png", 2, 500, 700, 300, 420, 500 });
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(SaveCodec::EncodeSave(g), r));
	ASSERT_EQ((int)r.priceRecords.size(), 1);
	EXPECT_EQ(r.priceRecords[0].cheapMax, 300);
	EXPECT_EQ(r.priceRecords[0].fairMin, 420);
	EXPECT_EQ(r.priceRecords[0].fairMax, 500);
	EXPECT_EQ(r.priceRecords[0].highMin, 700);
	// 記録の形の番号が無い前のセーブの記録は読まない（安い・いいねの区別が無く、値段の基準も違う）
	std::string json = SaveCodec::EncodeSave(g);
	const size_t at = json.find("\"priceRecordsV\"");
	ASSERT_NE(at, std::string::npos);
	json.replace(at, 15, "\"oldRecordsV\"");
	GameState r2;
	ASSERT_TRUE(SaveCodec::DecodeSave(json, r2));
	EXPECT_TRUE(r2.priceRecords.empty());
}

TEST(DDShop, VisitsKeepOnlyRecent) {
	const ItemCatalog cat = Catalog();
	const StallRules r = EveryHalfSecond();
	StallRuntime rt;
	int money = 0;
	std::vector<PriceRecord> recs;
	std::vector<VisitRecord> visits;
	int64_t t = 0;
	StashGrid stock = Stock();
	ShopSim::Advance(stock, rt, r, cat, t, money, recs, visits);
	for (int i = 0; i < ShopSim::kMaxVisits + 5; ++i) {
		GridItem it{ "txt", 1 }; it.price = 1 + i % 3;   // 安い
		stock.items.push_back(it);
		t += 500;
		ASSERT_TRUE(ShopSim::Advance(stock, rt, r, cat, t, money, recs, visits).sold);
	}
	EXPECT_EQ((int)visits.size(), ShopSim::kMaxVisits);
}

//------------------------------------------------------------
// 携帯メモリ：潜行中に拾った物は空きへ入る。入らなければ拾えない
//------------------------------------------------------------
TEST(DDMemory, PickupNeedsFreeSpace) {
	const ItemCatalog cat = Catalog();   // txt は1マス、png は 2×2
	BonusRoom room;
	room.catalog = &cat;
	room.memory.w = 2; room.memory.h = 2;
	room.pickups.push_back(Pickup{ 160.0f, 700.0f, cat.IndexOf("txt"), 1 });
	room.pickups.push_back(Pickup{ 170.0f, 700.0f, cat.IndexOf("png"), 2 });
	BonusRoomSim::Step(room, DiveCommand{});
	EXPECT_TRUE(room.pickups[0].taken);
	EXPECT_FALSE(room.pickups[1].taken);   // 2×2 は、1マス埋まった 2×2 に入らない
	EXPECT_EQ((int)room.bag.size(), 1);
	EXPECT_EQ(Grid::Total(room.memory), 1);
	EXPECT_EQ(room.lastFullStep, room.steps);
}

//------------------------------------------------------------
// 起動時に大きさを合わせる・セーブ（版5）
//------------------------------------------------------------
TEST(DDMemory, GridFitMovesSpillWithoutLoss) {
	const ItemCatalog cat = Catalog();
	GameState g;
	g.memory.w = 6; g.memory.h = 9;                      // 版4の伸びた回収物
	Grid::Place(g.memory, cat, GridItem{ "png", 1, 0, 6 }); // 6×4 に縮めると外に出る
	Inventory::Add(g.legacyStash, "txt", 1, 2);
	GridItem tagged{ "sav", 4, 3, 2 }; tagged.price = 999;
	g.shopStock.w = 6; g.shopStock.h = 6;
	g.shopStock.items.push_back(tagged);                   // 4×3 に縮めると外に出る
	StashSizes z;
	EXPECT_EQ(GridFit::Apply(g, cat, z), 0);
	EXPECT_EQ(g.memory.h, 4);
	EXPECT_EQ(g.shopStock.w, 4);
	EXPECT_TRUE(g.legacyStash.empty());
	EXPECT_EQ(Grid::Count(g.storage, "png", 1), 1);
	EXPECT_EQ(Grid::Count(g.storage, "txt", 1), 2);
	EXPECT_EQ(Grid::Count(g.storage, "sav", 4), 1);
	for (const GridItem& it : g.storage.items) EXPECT_EQ(it.price, 0);   // 値札は外れる
}

TEST(DDMemory, SaveV5RoundTrip) {
	GameState g;
	g.memory.items.push_back(GridItem{ "txt", 1, 1, 1 });
	GridItem s{ "exe", 3, 0, 0, 1 }; s.price = 480; s.reaction = 3;
	g.shopStock.items.push_back(s);
	g.priceMemo.push_back(PriceMemo{ "exe", 3, 480 });
	g.priceRecords.push_back(PriceRecord{ "exe", 3, 260, 480 });
	g.visits.push_back(VisitRecord{ "png", 2, 40, 1 });
	g.visits.push_back(VisitRecord{ "txt", 1, 900, 3 });
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(SaveCodec::EncodeSave(g), r));
	ASSERT_EQ(Grid::Total(r.memory), 1);
	EXPECT_EQ(r.memory.items[0].x, 1);
	ASSERT_EQ(Grid::Total(r.shopStock), 1);
	EXPECT_EQ(r.shopStock.items[0].price, 480);
	EXPECT_EQ(r.shopStock.items[0].reaction, 3);
	EXPECT_EQ(r.shopStock.items[0].rot, 1);
	EXPECT_EQ(ShopSim::MemoPrice(r.priceMemo, "exe", 3), 480);
	ASSERT_EQ((int)r.priceRecords.size(), 1);
	EXPECT_EQ(r.priceRecords[0].okMax, 260);
	EXPECT_EQ(r.priceRecords[0].highMin, 480);
	ASSERT_EQ((int)r.visits.size(), 2);
	EXPECT_EQ(r.visits[0].price, 40);
	EXPECT_TRUE(r.visits[0].Sold());
	EXPECT_EQ(r.visits[1].reaction, 3);
	EXPECT_FALSE(r.visits[1].Sold());
}

TEST(DDMemory, OldSalesReadAsVisits) {
	// コミット15のセーブは、売れた物だけを "sales" に書いていた
	GameState g;
	g.visits.push_back(VisitRecord{ "png", 2, 40, 1 });
	std::string json = SaveCodec::EncodeSave(g);
	const size_t at = json.find("\"visits\"");
	ASSERT_NE(at, std::string::npos);
	json.replace(at, 8, "\"sales\"");
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(json, r));
	ASSERT_EQ((int)r.visits.size(), 1);
	EXPECT_EQ(r.visits[0].id, std::string("png"));
	EXPECT_EQ(r.visits[0].price, 40);
}

TEST(DDMemory, Version4HaulBecomesMemory) {
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 4,
		"haul": { "w": 6, "h": 8, "items": [ { "id": "png", "r": 2, "x": 0, "y": 5 } ] } })", r));
	ASSERT_EQ(Grid::Total(r.memory), 1);
	EXPECT_EQ(r.memory.h, 8);   // 大きさは起動時に GridFit で合わせる
	EXPECT_TRUE(r.shopStock.items.empty());
}
