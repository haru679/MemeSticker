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

// ============================================================
// AnimationClip（範囲＋総時間再生）
// ============================================================

// 総時間をコマ数で均等割りし、合計は総時間ぴったりになる
TEST(AnimationClip, TotalTime_EvenSplit) {
	AnimationClip walk = AnimationClip::Make(0, 5, 1000, true);   // 6コマ・1000ms
	EXPECT_EQ(walk.delays.size(), 6u);
	int sum = 0;
	for (int d : walk.delays) sum += d;
	EXPECT_EQ(sum, 1000);   // 端数を配っても合計は総時間
}

// 総時間で1周する。実コマ番号は範囲内（start〜end）
TEST(AnimationClip, TotalTime_LoopsInOneCycle) {
	AnimationClip walk = AnimationClip::Make(0, 5, 1000, true);
	EXPECT_EQ(FrameOfClip(walk, 0),    0);   // 先頭
	EXPECT_EQ(FrameOfClip(walk, 999),  5);   // ほぼ末尾
	EXPECT_EQ(FrameOfClip(walk, 1000), 0);   // 1秒で1周
}

// speed（演出用の倍率）：2倍速は半分の実時間で1周
TEST(AnimationClip, Speed_Multiplier) {
	AnimationClip walk = AnimationClip::Make(0, 5, 1000, true);
	EXPECT_EQ(FrameOfClip(walk, 500, 2.0), 0);   // 500*2=1000 → 1周
}

// 範囲指定＋非ループ：範囲末尾のコマで停止
TEST(AnimationClip, Range_NoLoop_StopsAtEnd) {
	AnimationClip attack = AnimationClip::Make(2, 5, 500, false);
	EXPECT_EQ(attack.delays.size(), 4u);
	EXPECT_EQ(FrameOfClip(attack, 0),    2);
	EXPECT_EQ(FrameOfClip(attack, 9999), 5);   // 末尾で停止
}

// 無効範囲（start>end）→ 空、落ちない
TEST(AnimationClip, InvalidRange_Empty) {
	AnimationClip bad = AnimationClip::Make(5, 2, 500, true);
	EXPECT_TRUE(bad.delays.empty());
	EXPECT_EQ(FrameOfClip(bad, 100), 5);   // FrameAt0 + start(5)
}

// ============================================================
// AnimationSet / AnimatedObject（名前管理・独立再生）
// ============================================================

namespace {
	AnimationSet MakeSet() {
		AnimationSet set;
		set.Add("idle",   AnimationClip::Make(0, 3, 400, true));   // 0~3, 400ms
		set.Add("attack", AnimationClip::Make(4, 7, 400, false));  // 4~7, 非ループ
		return set;
	}
}

// 名前でClipを引ける。無い名前はnullptr
TEST(AnimationSet, FindByName) {
	AnimationSet set = MakeSet();
	EXPECT_NE(set.Find("idle"), nullptr);
	EXPECT_EQ(set.Find("nope"), nullptr);
}

// 2つの描画対象が同じセットを参照しつつ、独立した経過時間で再生される
TEST(AnimatedObject, IndependentPlayback) {
	AnimationSet set = MakeSet();
	AnimatedObject a, b;
	a.anims = &set; b.anims = &set;
	a.Play("idle"); b.Play("idle");

	a.Update(100);   // aだけ進める
	EXPECT_EQ(a.CurrentFrame(), 1);   // 100ms → コマ1
	EXPECT_EQ(b.CurrentFrame(), 0);   // bは未進行 → コマ0

	b.Update(200);
	EXPECT_EQ(b.CurrentFrame(), 2);   // 200ms → コマ2（aと独立）
}

// 名前切り替えで経過時間がリセットされ、範囲も変わる
TEST(AnimatedObject, PlaySwitchesAndResets) {
	AnimationSet set = MakeSet();
	AnimatedObject a;
	a.anims = &set;
	a.Play("idle");
	a.Update(100);
	a.Play("attack");                 // 切り替え
	EXPECT_EQ(a.elapsedMs, 0.0);      // リセット
	EXPECT_EQ(a.CurrentFrame(), 4);   // attackの先頭コマ
}

// 速度倍率が効く
TEST(AnimatedObject, SpeedMultiplier) {
	AnimationSet set = MakeSet();
	AnimatedObject c;
	c.anims = &set;
	c.Play("idle");
	c.speed = 2.0;
	c.Update(50);                     // 50*2=100
	EXPECT_EQ(c.CurrentFrame(), 1);
}

// アニメ未設定 → コマ0（落ちない）
TEST(AnimatedObject, NoAnim_ReturnsZero) {
	AnimatedObject empty;
	EXPECT_EQ(empty.CurrentFrame(), 0);
}
