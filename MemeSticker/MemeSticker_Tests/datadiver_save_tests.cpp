#include "gtest/gtest.h"
#include "logic/common/SaveCodec.h"   // plugins\DataDiver（追加のインクルードディレクトリ）

//------------------------------------------------------------
// セーブ：書いて読むと元に戻る
//------------------------------------------------------------
TEST(DDSave, RoundTrip) {
	GameState s;
	s.money = 1234;
	s.playMs = 3723456;   // 1時間2分3秒456ms
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(SaveCodec::EncodeSave(s), r));
	EXPECT_EQ(r.money, 1234);
	EXPECT_EQ(r.playMs, 3723456);   // 端数のmsも失わない
}

// ms のままなら32bitで溢れる長さ（約24.8日を超える）でも、正しく戻る
TEST(DDSave, LongPlayTimeDoesNotOverflow) {
	GameState s;
	s.playMs = 40LL * 24 * 3600 * 1000 + 789;   // 40日と789ms
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(SaveCodec::EncodeSave(s), r));
	EXPECT_EQ(r.playMs, s.playMs);
}

TEST(DDSave, NegativeValuesAreWrittenAsZero) {
	GameState s;
	s.money = -5;
	s.playMs = -100;
	GameState r;
	ASSERT_TRUE(SaveCodec::DecodeSave(SaveCodec::EncodeSave(s), r));
	EXPECT_EQ(r.money, 0);
	EXPECT_EQ(r.playMs, 0);
}

//------------------------------------------------------------
// セーブ：壊れたもの・おかしな値でも落ちない
//------------------------------------------------------------
TEST(DDSave, BrokenTextIsRejectedAndOutIsUntouched) {
	GameState r;
	r.money = 77;
	EXPECT_FALSE(SaveCodec::DecodeSave("", r));
	EXPECT_FALSE(SaveCodec::DecodeSave("{ \"version\": 1, \"money\": ", r));
	EXPECT_FALSE(SaveCodec::DecodeSave("not json", r));
	EXPECT_EQ(r.money, 77);
}

TEST(DDSave, MissingOrNewerVersionIsRejected) {
	GameState r;
	EXPECT_FALSE(SaveCodec::DecodeSave(R"({ "money": 10 })", r));
	EXPECT_FALSE(SaveCodec::DecodeSave(R"({ "version": 999, "money": 10 })", r));
}

TEST(DDSave, MissingFieldsBecomeDefaults) {
	GameState r;
	r.money = 77;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 1 })", r));
	EXPECT_EQ(r.money, 0);
	EXPECT_EQ(r.playMs, 0);
}

// 桁あふれする数・マイナス・文字でも例外を投げない（Json::GetInt は std::stoi で投げる）
TEST(DDSave, OddNumbersDoNotThrow) {
	GameState r;
	EXPECT_NO_THROW(SaveCodec::DecodeSave(
		R"({ "version": 1, "money": 99999999999999999999, "playTime": { "sec": -3, "ms": 5000 } })", r));
	EXPECT_EQ(r.money, INT_MAX);   // 上限に丸める
	EXPECT_EQ(r.playMs, 0);        // マイナスの秒は0、範囲外の端数も0
}

//------------------------------------------------------------
// 表示の設定
//------------------------------------------------------------
TEST(DDSettings, RoundTrip) {
	DisplaySettings d;
	d.desktopVisible = false;
	d.cracksVisible = true;
	const DisplaySettings r = SaveCodec::DecodeSettings(SaveCodec::EncodeSettings(d));
	EXPECT_FALSE(r.desktopVisible);
	EXPECT_TRUE(r.cracksVisible);
}

TEST(DDSettings, BrokenTextFallsBackToDefaults) {
	const DisplaySettings r = SaveCodec::DecodeSettings("broken");
	EXPECT_TRUE(r.desktopVisible);
	EXPECT_TRUE(r.cracksVisible);
}

//------------------------------------------------------------
// 窓の置き場所（表示の設定の中）
//------------------------------------------------------------
TEST(DDSettings, PanelPositionRoundTrip) {
	DisplaySettings d;
	d.desktopPanel.custom = true;
	d.desktopPanel.anchor = 8;      // 右下
	d.desktopPanel.offX = 24;
	d.desktopPanel.offY = -10;      // 中央の軸ではマイナスもありうる
	const DisplaySettings r = SaveCodec::DecodeSettings(SaveCodec::EncodeSettings(d));
	EXPECT_TRUE(r.desktopPanel.custom);
	EXPECT_EQ(r.desktopPanel.anchor, 8);
	EXPECT_EQ(r.desktopPanel.offX, 24);
	EXPECT_EQ(r.desktopPanel.offY, -10);
}

TEST(DDSettings, DefaultPositionIsNotWritten) {
	const std::string text = SaveCodec::EncodeSettings(DisplaySettings{});
	EXPECT_EQ(text.find("desktopPanel"), std::string::npos);
	EXPECT_FALSE(SaveCodec::DecodeSettings(text).desktopPanel.custom);
}

TEST(DDSettings, BrokenAnchorFallsBackToDefault) {
	const DisplaySettings r = SaveCodec::DecodeSettings(
		R"({ "version": 1, "desktopPanel": { "anchor": 42, "x": 1, "y": 2 } })");
	EXPECT_FALSE(r.desktopPanel.custom);
}

TEST(DDSettings, HugeOffsetsAreClamped) {
	const DisplaySettings r = SaveCodec::DecodeSettings(
		R"({ "version": 1, "desktopPanel": { "anchor": 0, "x": 99999999999999, "y": -99999999999999 } })");
	EXPECT_TRUE(r.desktopPanel.custom);
	EXPECT_EQ(r.desktopPanel.offX, INT_MAX);
	EXPECT_EQ(r.desktopPanel.offY, INT_MIN);
}

//------------------------------------------------------------
// 亀裂もセーブに入る
//------------------------------------------------------------
TEST(DDSave, CracksRoundTrip) {
	GameState s;
	s.cracks.seed = 0xDEADBEEFU;   // 32bitの符号なしでも溢れない
	s.cracks.nextId = 9;
	s.cracks.nextSpawnMs = 50LL * 24 * 3600 * 1000 + 5;   // 50日後
	Crack c; c.active = true; c.id = 7; c.spawnIndex = 3; c.depth = 4; c.bornMs = 1234567;
	s.cracks.slots = { c, Crack{} };
	Crack r; r.active = true; r.id = 2; r.spawnIndex = 1; r.depth = 6; r.bornMs = 10;
	s.cracks.reserve = { r };

	GameState out;
	ASSERT_TRUE(SaveCodec::DecodeSave(SaveCodec::EncodeSave(s), out));
	EXPECT_EQ(out.cracks.seed, 0xDEADBEEFU);
	EXPECT_EQ(out.cracks.nextId, 9u);
	EXPECT_EQ(out.cracks.nextSpawnMs, s.cracks.nextSpawnMs);
	ASSERT_EQ(out.cracks.slots.size(), 1u);   // 空の枠は書かない（枠の数はルールが戻す）
	EXPECT_EQ(out.cracks.slots[0].id, 7u);
	EXPECT_EQ(out.cracks.slots[0].spawnIndex, 3);
	EXPECT_EQ(out.cracks.slots[0].depth, 4);
	EXPECT_EQ(out.cracks.slots[0].bornMs, 1234567);
	ASSERT_EQ(out.cracks.reserve.size(), 1u);
	EXPECT_EQ(out.cracks.reserve[0].id, 2u);
}

// 段1のセーブ（亀裂が無い）は、新しいゲームと同じ亀裂の状態で読める
TEST(DDSave, OldSaveWithoutCracksLoads) {
	GameState out;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 1, "money": 5, "playTime": { "sec": 3, "ms": 0 } })", out));
	EXPECT_EQ(out.money, 5);
	EXPECT_EQ(out.cracks.nextSpawnMs, -1);
	EXPECT_TRUE(out.cracks.slots.empty());
}

// 番号が nextId 以上の亀裂があっても、番号が重ならないように直す
TEST(DDSave, NextIdIsFixedAboveExistingCracks) {
	GameState out;
	ASSERT_TRUE(SaveCodec::DecodeSave(R"({ "version": 1, "cracks": { "nextId": "2",
		"slots": [ { "id": "10", "point": 0, "depth": 3, "born": { "sec": 0, "ms": 0 } } ] } })", out));
	EXPECT_EQ(out.cracks.nextId, 11u);
}
