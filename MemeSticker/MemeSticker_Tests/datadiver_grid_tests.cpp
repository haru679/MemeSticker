#include "gtest/gtest.h"
#include "logic/common/StashGrid.h"   // plugins\DataDiver（追加のインクルードディレクトリ）
#include "logic/common/SaveCodec.h"

namespace {
	// 形の分かりやすい種類だけの目録
	ItemCatalog Shapes() {
		ItemCatalog c;
		ItemDef one;  one.id = "one";  one.value = 10; one.shape = { "X" };
		ItemDef bar;  bar.id = "bar";  bar.value = 20; bar.shape = { "XXX" };
		ItemDef ell;  ell.id = "ell";  ell.value = 30; ell.shape = { "X.", "XX" };
		ItemDef box;  box.id = "box";  box.value = 40; box.shape = { "XX", "XX" };
		c.defs = { one, bar, ell, box };
		return c;
	}
	StashGrid MakeGrid(int w, int h) { StashGrid g; g.w = w; g.h = h; return g; }
}

//------------------------------------------------------------
// 形：右回りに回す・items.json の形を確かめる
//------------------------------------------------------------
TEST(DDGrid, RotateClockwise) {
	// X.        XX       XX       .X
	// XX  →1回  X.  →2回 .X  →3回 XX
	const std::vector<std::string> l{ "X.", "XX" };
	const Grid::Cells r1 = Grid::CellsOf(l, 1);
	EXPECT_TRUE(r1.At(0, 0)); EXPECT_TRUE(r1.At(1, 0)); EXPECT_TRUE(r1.At(0, 1)); EXPECT_FALSE(r1.At(1, 1));
	const Grid::Cells r2 = Grid::CellsOf(l, 2);
	EXPECT_TRUE(r2.At(0, 0)); EXPECT_TRUE(r2.At(1, 0)); EXPECT_FALSE(r2.At(0, 1)); EXPECT_TRUE(r2.At(1, 1));
	// 横長の棒は縦になる
	const Grid::Cells b = Grid::CellsOf(std::vector<std::string>{ "XXX" }, 1);
	EXPECT_EQ(b.w, 1);
	EXPECT_EQ(b.h, 3);
	// 4回で元に戻る
	const Grid::Cells r4 = Grid::CellsOf(l, 4), r0 = Grid::CellsOf(l, 0);
	EXPECT_EQ(r4.on, r0.on);
}

TEST(DDGrid, ShapeRowsValidateAndTrim) {
	EXPECT_EQ(ItemConfig::ShapeRows({ "..", ".X", ".X" }), (std::vector<std::string>{ "X", "X" }));   // 外側の空きは詰める
	EXPECT_EQ(ItemConfig::ShapeRows({ "XX", "X" }), (std::vector<std::string>{ "X" }));               // 行の長さがそろっていない
	EXPECT_EQ(ItemConfig::ShapeRows({ "XO" }), (std::vector<std::string>{ "X" }));                    // 知らない文字
	EXPECT_EQ(ItemConfig::ShapeRows({ "..." }), (std::vector<std::string>{ "X" }));                   // X が無い
	EXPECT_EQ(ItemConfig::ShapeRows({ "XXXXX" }), (std::vector<std::string>{ "X" }));                 // 大きすぎる
	EXPECT_EQ(ItemConfig::ShapeRows({}), (std::vector<std::string>{ "X" }));
}

TEST(DDGrid, ItemsJsonReadsShape) {
	const ItemCatalog c = ItemConfig::Decode(R"({ "items": [
		{ "id": "a", "shape": ["X.", "XX"] },
		{ "id": "b" },
		{ "id": "c", "shape": ["XX", "X"] } ] })");
	ASSERT_EQ((int)c.defs.size(), 3);
	EXPECT_EQ(c.Find("a")->shape, (std::vector<std::string>{ "X.", "XX" }));
	EXPECT_EQ(c.Find("b")->shape, (std::vector<std::string>{ "X" }));   // 無ければ1マス
	EXPECT_EQ(c.Find("c")->shape, (std::vector<std::string>{ "X" }));   // おかしければ1マス
	// 既定の目録は、どの種類も正しい形を持つ
	for (const ItemDef& d : ItemConfig::Default().defs) EXPECT_EQ(ItemConfig::ShapeRows(d.shape), d.shape);
}

//------------------------------------------------------------
// 置く・動かす・取り出す
//------------------------------------------------------------
TEST(DDGrid, PlaceRejectsOverlapAndOutside) {
	const ItemCatalog cat = Shapes();
	StashGrid g = MakeGrid(4, 3);
	EXPECT_EQ(Grid::Place(g, cat, GridItem{ "box", 1, 0, 0 }), 0);
	EXPECT_EQ(Grid::Place(g, cat, GridItem{ "one", 1, 1, 1 }), -1);   // 箱と重なる
	EXPECT_EQ(Grid::Place(g, cat, GridItem{ "bar", 1, 2, 0 }), -1);   // 右へはみ出す
	EXPECT_EQ(Grid::Place(g, cat, GridItem{ "bar", 1, 2, 0, 1 }), 1);  // 縦にすれば入る（2,0〜2,2）
	EXPECT_EQ(Grid::ItemAt(g, cat, 2, 2), 1);
	EXPECT_EQ(Grid::ItemAt(g, cat, 3, 2), -1);
	// L字の欠けた所には、別の物を置ける
	StashGrid h = MakeGrid(2, 2);
	EXPECT_EQ(Grid::Place(h, cat, GridItem{ "ell", 1, 0, 0 }), 0);
	EXPECT_EQ(Grid::Place(h, cat, GridItem{ "one", 1, 1, 0 }), 1);
}

TEST(DDGrid, MoveIsAllOrNothing) {
	const ItemCatalog cat = Shapes();
	StashGrid g = MakeGrid(4, 3);
	Grid::Place(g, cat, GridItem{ "bar", 1, 0, 0 });
	Grid::Place(g, cat, GridItem{ "one", 1, 3, 2 });
	EXPECT_TRUE(Grid::Move(g, cat, 0, 1, 0, 0));      // 自分のいた所に重なっても良い
	EXPECT_FALSE(Grid::Move(g, cat, 1, 1, 0, 0));     // 棒の上には置けない
	EXPECT_EQ(g.items[1].x, 3);                       // 失敗したら動かない
	EXPECT_EQ(g.items[1].y, 2);
	EXPECT_TRUE(Grid::Move(g, cat, 0, 0, 0, 1));      // その場で縦にする
	EXPECT_EQ(g.items[0].rot, 1);
	GridItem out;
	EXPECT_TRUE(Grid::Remove(g, 0, &out));
	EXPECT_EQ(out.id, std::string("bar"));
	EXPECT_EQ(Grid::Total(g), 1);
	EXPECT_FALSE(Grid::Remove(g, 5));
}

//------------------------------------------------------------
// 自動で入れる：左上から、大きい物から。入らない分は返す
//------------------------------------------------------------
TEST(DDGrid, AddAllFromTopLeftAndReturnsLeftover) {
	const ItemCatalog cat = Shapes();
	StashGrid g = MakeGrid(4, 2);
	std::vector<ItemStack> in;
	Inventory::Add(in, "one", 1, 2);
	Inventory::Add(in, "box", 2, 1);
	Inventory::Add(in, "bar", 1, 2);
	const std::vector<ItemStack> left = Grid::AddAll(g, cat, in);
	// 箱（4マス）→ 棒（3マス）→ 1マス の順。箱は左上。棒は残りの 2×2 に横でも縦でも入らない。1マスは箱の右へ
	ASSERT_EQ(Grid::Total(g), 3);
	EXPECT_EQ(g.items[0].id, std::string("box"));
	EXPECT_EQ(g.items[0].x, 0);
	EXPECT_EQ(g.items[0].y, 0);
	EXPECT_EQ(g.items[1].id, std::string("one"));
	EXPECT_EQ(g.items[1].x, 2);
	EXPECT_EQ(g.items[1].y, 0);
	EXPECT_EQ(g.items[2].x, 3);
	EXPECT_EQ(Inventory::Count(left, "bar", 1), 2);
	EXPECT_EQ(Grid::FreeCells(g, cat), 2);
}

TEST(DDGrid, FindSpotTriesRotationOnlyWhenNeeded) {
	const ItemCatalog cat = Shapes();
	StashGrid g = MakeGrid(3, 3);
	Grid::Place(g, cat, GridItem{ "one", 1, 0, 0 });
	int x = -1, y = -1, rot = -1;
	ASSERT_TRUE(Grid::FindSpot(g, cat, "bar", x, y, rot));
	EXPECT_EQ(rot, 0);   // 横のまま、次の行へ
	EXPECT_EQ(x, 0);
	EXPECT_EQ(y, 1);
	StashGrid t = MakeGrid(1, 3);
	ASSERT_TRUE(Grid::FindSpot(t, cat, "bar", x, y, rot));
	EXPECT_EQ(rot, 1);   // 横では入らないので縦
}

//------------------------------------------------------------
// 整える：鍵の付いた物は動かさない。全部入らなければ元のまま
//------------------------------------------------------------
TEST(DDGrid, TidyKeepsLockedItems) {
	const ItemCatalog cat = Shapes();
	StashGrid g = MakeGrid(4, 3);
	Grid::Place(g, cat, GridItem{ "one", 1, 3, 2 });
	Grid::Place(g, cat, GridItem{ "box", 1, 2, 0 });
	Grid::ToggleLock(g, 1);   // 箱は右上に置いたまま
	ASSERT_TRUE(Grid::Tidy(g, cat));
	int boxAt = -1, oneAt = -1;
	for (int i = 0; i < (int)g.items.size(); ++i) (g.items[i].id == "box" ? boxAt : oneAt) = i;
	EXPECT_EQ(g.items[boxAt].x, 2);
	EXPECT_EQ(g.items[boxAt].y, 0);
	EXPECT_TRUE(g.items[boxAt].locked);
	EXPECT_EQ(g.items[oneAt].x, 0);   // 鍵の無い物は左上へ
	EXPECT_EQ(g.items[oneAt].y, 0);
}

TEST(DDGrid, TidyRestoresWhenItCannotFit) {
	const ItemCatalog cat = Shapes();
	// 手で L字2つを組み合わせて 3×2 を隙間なく埋めた状態。左上から詰め直すと2つ目が入らない
	StashGrid g = MakeGrid(3, 2);
	ASSERT_EQ(Grid::Place(g, cat, GridItem{ "ell", 1, 0, 0, 0 }), 0);   // X. / XX
	ASSERT_EQ(Grid::Place(g, cat, GridItem{ "ell", 1, 1, 0, 2 }), 1);   // XX / .X
	EXPECT_EQ(Grid::FreeCells(g, cat), 0);
	EXPECT_FALSE(Grid::Tidy(g, cat));
	ASSERT_EQ(Grid::Total(g), 2);   // 物は減らず、元の場所のまま
	EXPECT_EQ(g.items[1].x, 1);
	EXPECT_EQ(g.items[1].rot, 2);
}

//------------------------------------------------------------
// 数える・大きさの設定
//------------------------------------------------------------
TEST(DDGrid, CountsAndStacks) {
	const ItemCatalog cat = Shapes();
	StashGrid g = MakeGrid(5, 5);
	Grid::Place(g, cat, GridItem{ "one", 2, 0, 0 });
	Grid::Place(g, cat, GridItem{ "one", 2, 1, 0 });
	Grid::Place(g, cat, GridItem{ "one", 3, 2, 0 });
	EXPECT_EQ(Grid::Count(g, "one", 2), 2);
	const std::vector<ItemStack> s = Grid::Stacks(g);
	EXPECT_EQ(Inventory::Count(s, "one", 2), 2);
	EXPECT_EQ(Inventory::Count(s, "one", 3), 1);
	EXPECT_EQ(Grid::FreeCells(g, cat), 22);
}

TEST(DDGrid, StashSizeConfig) {
	const StashGrid a = StashConfig::DecodeSize(R"({ "w": 12, "h": 8 })");
	EXPECT_EQ(a.w, 12);
	EXPECT_EQ(a.h, 8);
	const StashGrid b = StashConfig::DecodeSize(R"({ "w": 99, "h": 1 })");   // 範囲外は既定
	EXPECT_EQ(b.w, 10);
	EXPECT_EQ(b.h, 6);
	EXPECT_EQ(StashConfig::DecodeSize("{ broken").w, 10);
}

//------------------------------------------------------------
// 回収物：入りきらなければ下へ伸ばす。まとめてストレージへ移す
//------------------------------------------------------------
TEST(DDGrid, AddGrowingExtendsDown) {
	const ItemCatalog cat = Shapes();
	StashGrid haul;
	haul.items.clear();
	std::vector<ItemStack> in;
	Inventory::Add(in, "box", 1, 5);   // 4マス × 5 = 20マス。2×2 で始めて、下へ伸ばす
	const std::vector<ItemStack> left = Grid::AddGrowing(haul, cat, in, 2, 16);
	EXPECT_TRUE(left.empty());
	EXPECT_EQ(haul.w, 2);
	EXPECT_EQ(haul.h, 10);
	EXPECT_EQ(Grid::Total(haul), 5);
	// 上限まで伸ばしても入らない分は返す
	StashGrid small;
	small.items.clear();
	EXPECT_EQ(Inventory::Total(Grid::AddGrowing(small, cat, in, 2, 4)), 3);
}

TEST(DDGrid, TransferAllMovesWhatFits) {
	const ItemCatalog cat = Shapes();
	StashGrid storage = MakeGrid(3, 2);
	StashGrid haul = MakeGrid(4, 4);
	Grid::Place(haul, cat, GridItem{ "one", 1, 0, 0 });
	Grid::Place(haul, cat, GridItem{ "box", 2, 1, 0 });
	Grid::Place(haul, cat, GridItem{ "bar", 3, 0, 2 });
	// 3×2 には 箱（左上）と 1マス×2 まで。棒（3マス）は残りの 1×2 に入らない
	EXPECT_EQ(Grid::TransferAll(haul, storage, cat), 2);
	ASSERT_EQ(Grid::Total(haul), 1);
	EXPECT_EQ(haul.items[0].id, std::string("bar"));
	EXPECT_EQ(haul.items[0].y, 2);   // 残った物は元の場所のまま
	EXPECT_EQ(storage.items[0].id, std::string("box"));
	EXPECT_EQ(storage.items[0].x, 0);
}

//------------------------------------------------------------
// 大きさを合わせる・セーブ
//------------------------------------------------------------
TEST(DDGrid, NormalizeEvictsWhatNoLongerFits) {
	const ItemCatalog cat = Shapes();
	StashGrid g = MakeGrid(6, 4);
	Grid::Place(g, cat, GridItem{ "box", 1, 0, 0 });
	Grid::Place(g, cat, GridItem{ "box", 2, 4, 2 });   // 小さくすると外に出る
	g.items.push_back(GridItem{ "one", 1, 0, 0 });      // 壊れたセーブ：箱と重なっている
	const std::vector<ItemStack> out = Grid::Normalize(g, cat, 4, 3);
	EXPECT_EQ(g.w, 4);
	EXPECT_EQ(g.h, 3);
	EXPECT_EQ(Grid::Total(g), 1);
	EXPECT_EQ(Inventory::Count(out, "box", 2), 1);
	EXPECT_EQ(Inventory::Count(out, "one", 1), 1);
}

TEST(DDGrid, SaveRoundTripKeepsPlacement) {
	GameState g;
	g.storage.w = 8; g.storage.h = 5;
	g.storage.items.push_back(GridItem{ "png", 3, 2, 1, 1, true });
	g.storage.items.push_back(GridItem{ "txt", 1, 0, 0, 0, false });
	g.haul.w = 6; g.haul.h = 7;
	g.haul.items.push_back(GridItem{ "exe", 5, 1, 4, 3, false });
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(SaveCodec::EncodeSave(g), r));
	EXPECT_EQ(r.storage.w, 8);
	EXPECT_EQ(r.storage.h, 5);
	ASSERT_EQ((int)r.storage.items.size(), 2);
	const GridItem& a = r.storage.items[0];
	EXPECT_EQ(a.id, std::string("png"));
	EXPECT_EQ(a.rarity, 3);
	EXPECT_EQ(a.x, 2);
	EXPECT_EQ(a.y, 1);
	EXPECT_EQ(a.rot, 1);
	EXPECT_TRUE(a.locked);
	EXPECT_FALSE(r.storage.items[1].locked);
	ASSERT_EQ((int)r.haul.items.size(), 1);
	EXPECT_EQ(r.haul.h, 7);
	EXPECT_EQ(r.haul.items[0].rot, 3);
}

TEST(DDGrid, SaveReadsBrokenRowsSafely) {
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 4, "storage": { "w": 99, "h": 0, "items": [
		{ "id": "png", "r": 9, "x": 1, "y": 1, "o": 6 }, { "id": "", "x": 0 }, { "id": "txt", "x": -3 } ] } })", r));
	EXPECT_EQ(r.storage.w, StashGrid{}.w);   // 範囲外の大きさは既定のまま（起動時に stash.json の大きさへ合わせる）
	ASSERT_EQ((int)r.storage.items.size(), 2);
	EXPECT_EQ(r.storage.items[0].rarity, 5);
	EXPECT_EQ(r.storage.items[0].rot, 2);
	EXPECT_EQ(r.storage.items[1].x, 0);      // マイナスは 0
	EXPECT_TRUE(r.haul.items.empty());
}
