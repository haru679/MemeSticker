//============================================================
// AnimationPlayer（FrameAt）のテスト（Google Test）
// 経過時間→コマ番号の計算。ループ・非ループ・速度・境界を検証。
//============================================================
#include "gtest/gtest.h"
#include "AnimationPlayer.h"

namespace {
	// 3コマ、各100ms、総300ms
	const std::vector<int> kDelays = { 100, 100, 100 };
}

// ループ：時間経過でコマが進む
TEST(FrameAt, Loop_Advances) {
	EXPECT_EQ(FrameAt(0,   kDelays, 1.0, true), 0);
	EXPECT_EQ(FrameAt(50,  kDelays, 1.0, true), 0);
	EXPECT_EQ(FrameAt(100, kDelays, 1.0, true), 1);
	EXPECT_EQ(FrameAt(250, kDelays, 1.0, true), 2);
}

// ループ：総時間で先頭に折り返す
TEST(FrameAt, Loop_WrapsAround) {
	EXPECT_EQ(FrameAt(300, kDelays, 1.0, true), 0);
	EXPECT_EQ(FrameAt(350, kDelays, 1.0, true), 0);
	EXPECT_EQ(FrameAt(450, kDelays, 1.0, true), 1);
}

// 非ループ：総時間を超えたら最終コマで停止
TEST(FrameAt, NoLoop_StopsAtLast) {
	EXPECT_EQ(FrameAt(100,  kDelays, 1.0, false), 1);
	EXPECT_EQ(FrameAt(300,  kDelays, 1.0, false), 2);
	EXPECT_EQ(FrameAt(9999, kDelays, 1.0, false), 2);
}

// 速度倍率：2倍速は半分の時間で同じコマに到達
TEST(FrameAt, Speed_Doubles) {
	EXPECT_EQ(FrameAt(50,  kDelays, 2.0, true), 1);   // 50*2=100
	EXPECT_EQ(FrameAt(125, kDelays, 2.0, true), 2);   // 125*2=250
}

// 空の遅延配列 → 常にコマ0（0除算しない）
TEST(FrameAt, EmptyDelays_ReturnsZero) {
	std::vector<int> empty;
	EXPECT_EQ(FrameAt(100, empty, 1.0, true), 0);
}

// 全コマ遅延0（総和0）→ コマ0（進めようがない）
TEST(FrameAt, ZeroTotalDelay_ReturnsZero) {
	std::vector<int> zeros = { 0, 0, 0 };
	EXPECT_EQ(FrameAt(100, zeros, 1.0, true), 0);
}

// 速度0以下 → 等速(1.0)扱い
TEST(FrameAt, NonPositiveSpeed_TreatedAsNormal) {
	EXPECT_EQ(FrameAt(100, kDelays, 0.0,  true), 1);
	EXPECT_EQ(FrameAt(100, kDelays, -5.0, true), 1);
}
