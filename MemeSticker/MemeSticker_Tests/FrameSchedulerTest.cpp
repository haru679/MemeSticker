#include <gtest/gtest.h>
#include <vector>
#include "FrameScheduler.h"
#include "AnimationPlayer.h"

//============================================================
// 段階の読み取り
//============================================================

TEST(FrameSchedulerTest, ParsePolicyFallsBackToAlways)
{
	EXPECT_EQ(ParseUpdatePolicy("onEvent"), UpdatePolicy::OnEvent);
	EXPECT_EQ(ParseUpdatePolicy("manual"), UpdatePolicy::Manual);
	EXPECT_EQ(ParseUpdatePolicy(""), UpdatePolicy::Always);          // 書いてない
	EXPECT_EQ(ParseUpdatePolicy("OnEvent"), UpdatePolicy::Always);   // 書き間違いは安全側（毎フレーム）へ
}

//============================================================
// 起こす時刻の申請
//============================================================

TEST(FrameSchedulerTest, WakeTimerKeepsEarliestAndIsConsumed)
{
	WakeTimer w;
	EXPECT_FALSE(w.IsSet());
	w.RequestAfter(1000, 50);
	w.RequestAfter(1000, 20);                 // 早い方が残る
	w.RequestAfter(1000, 80);
	EXPECT_EQ(w.at, 1020);
	EXPECT_FALSE(w.Due(1019));
	EXPECT_TRUE(w.Due(1020));
	w.Clear();                                // 1回で消費
	EXPECT_FALSE(w.Due(5000));
}

//============================================================
// 誰を更新し、描くか
//============================================================

namespace {
	PluginFrameState State(UpdatePolicy p, bool visible = true) {
		PluginFrameState s; s.policy = p; s.visible = visible; return s;
	}
}

TEST(FrameSchedulerTest, Stage0RunsEveryFrameWhileVisible)
{
	const PluginFrameDecision d = DecidePluginFrame(State(UpdatePolicy::Always), false);
	EXPECT_TRUE(d.update);
	EXPECT_TRUE(d.redraw);
}

TEST(FrameSchedulerTest, Stage1RunsOnlyWhenWokenAndThenDraws)
{
	PluginFrameState s = State(UpdatePolicy::OnEvent);
	PluginFrameDecision d = DecidePluginFrame(s, false);
	EXPECT_FALSE(d.update);                   // 何も無ければ回さない
	EXPECT_FALSE(d.redraw);

	s.woken = true;
	d = DecidePluginFrame(s, false);
	EXPECT_TRUE(d.update);
	EXPECT_TRUE(d.redraw);                    // 回したら描く

	s.woken = false; s.timerDue = true;       // 申請した時刻が来た
	EXPECT_TRUE(DecidePluginFrame(s, false).update);
}

TEST(FrameSchedulerTest, Stage2DrawsOnlyWhenRequested)
{
	PluginFrameState s = State(UpdatePolicy::Manual);
	s.woken = true;
	PluginFrameDecision d = DecidePluginFrame(s, false);
	EXPECT_TRUE(d.update);
	EXPECT_FALSE(d.redraw);                   // 回しても、頼まれなければ描かない

	s.redrawRequested = true;
	EXPECT_TRUE(DecidePluginFrame(s, false).redraw);
}

TEST(FrameSchedulerTest, HiddenNeverDrawsAndUpdatesOnlyIfKeepUpdating)
{
	PluginFrameState s = State(UpdatePolicy::Always, false);   // 段階0でも
	PluginFrameDecision d = DecidePluginFrame(s, false);
	EXPECT_FALSE(d.update);                   // 既定は止まる（3DSを閉じた時）
	EXPECT_FALSE(d.redraw);

	s.keepUpdating = true;
	d = DecidePluginFrame(s, false);
	EXPECT_TRUE(d.update);                    // 動き続ける
	EXPECT_FALSE(d.redraw);                   // 描画はどちらでも止まる
	EXPECT_TRUE(NeedsPacedUpdate(s));
}

TEST(FrameSchedulerTest, ContinuousAndForceBehaveLikeStage0)
{
	PluginFrameState s = State(UpdatePolicy::Manual);
	s.continuous = true;                      // SetContinuous(1)
	EXPECT_TRUE(DecidePluginFrame(s, false).redraw);
	EXPECT_TRUE(NeedsEveryFrame(s, false));

	PluginFrameState t = State(UpdatePolicy::OnEvent);
	EXPECT_FALSE(NeedsEveryFrame(t, false));
	EXPECT_TRUE(NeedsEveryFrame(t, true));    // 検証用の常時描画
}

//============================================================
// ループの待ち時間
//============================================================

TEST(FrameSchedulerTest, WaitPicksEarliestOrSleeps)
{
	EXPECT_EQ(ComputeWaitMs(1000, true, false, WakeTimer::kNone), 0);     // すぐ回す
	EXPECT_EQ(ComputeWaitMs(1000, false, false, WakeTimer::kNone), -1);   // 眠る
	EXPECT_EQ(ComputeWaitMs(1000, false, false, 1030), 30);               // 申請まで
	EXPECT_EQ(ComputeWaitMs(1000, false, false, 990), 0);                 // 過ぎていたらすぐ
	EXPECT_EQ(ComputeWaitMs(1000, false, true, WakeTimer::kNone), 16);    // 描かずに更新だけ
	EXPECT_EQ(ComputeWaitMs(1000, false, true, 1005), 5);                 // 早い方
}

//============================================================
// 次のコマまでの時間（GIFのために毎フレーム起きず、変わる時だけ起きる）
//============================================================

TEST(AnimationPlayerTest, MsUntilNextFrameWithinAndAcrossLoop)
{
	const std::vector<int> d = { 100, 50, 200 };   // 計350ms
	EXPECT_EQ(MsUntilNextFrame(0.0, d, 1.0, true), 100);
	EXPECT_EQ(MsUntilNextFrame(30.0, d, 1.0, true), 70);
	EXPECT_EQ(MsUntilNextFrame(120.0, d, 1.0, true), 30);      // 2コマ目の途中
	EXPECT_EQ(MsUntilNextFrame(340.0, d, 1.0, true), 10);      // 最終コマ→先頭へ戻る
	EXPECT_EQ(MsUntilNextFrame(350.0 + 30.0, d, 1.0, true), 70); // 1周後も同じ
	EXPECT_EQ(MsUntilNextFrame(30.0, d, 2.0, true), 20);       // 倍速：再生位置60、残り40を実時間で半分
}

TEST(AnimationPlayerTest, MsUntilNextFrameStopsForNonLoop)
{
	const std::vector<int> d = { 100, 100 };
	EXPECT_EQ(MsUntilNextFrame(50.0, d, 1.0, false), 50);
	EXPECT_EQ(MsUntilNextFrame(150.0, d, 1.0, false), -1);     // 最終コマ：もう変わらない
	EXPECT_EQ(MsUntilNextFrame(500.0, d, 1.0, false), -1);
	EXPECT_EQ(MsUntilNextFrame(0.0, std::vector<int>{}, 1.0, true), -1);   // コマ無し
}

TEST(AnimationPlayerTest, MsUntilNextFrameAgreesWithFrameAt)
{
	// 言われた時間だけ進めると、ちょうどコマが変わっている
	const std::vector<int> d = { 70, 30, 120 };
	double t = 5.0;
	for (int i = 0; i < 20; ++i) {
		const int before = FrameAt(t, d, 1.0, true);
		const int ms = MsUntilNextFrame(t, d, 1.0, true);
		EXPECT_EQ(FrameAt(t + ms - 1, d, 1.0, true), before);   // 1ms手前はまだ同じコマ
		t += ms;
		EXPECT_NE(FrameAt(t, d, 1.0, true), before);
	}
}

//============================================================
// スリープ（3段階目）
//============================================================

// 眠っている間：誰も描かない。動き続けるものだけ、頼んだ時刻に起こす
TEST(FrameSchedulerTest, AsleepOnlyKeepUpdatingWithTimer)
{
	PluginFrameState s = State(UpdatePolicy::Always);   // 段階0・表示中でも
	s.asleep = true;
	PluginFrameDecision d = DecidePluginFrame(s, true);  // 常時描画モードでも
	EXPECT_FALSE(d.update);
	EXPECT_FALSE(d.redraw);
	EXPECT_FALSE(NeedsEveryFrame(s, true));

	s.keepUpdating = true;
	EXPECT_FALSE(DecidePluginFrame(s, false).update);   // 頼んでいなければ起こさない（起きた時にまとめて）
	EXPECT_FALSE(NeedsPacedUpdate(s));                   // 一定間隔でも回さない
	s.timerDue = true;
	d = DecidePluginFrame(s, false);
	EXPECT_TRUE(d.update);                               // 頼んだ時刻には起こす（計測など）
	EXPECT_FALSE(d.redraw);
}

TEST(FrameSchedulerTest, IdleSleepThreshold)
{
	const long long last = 1000;
	EXPECT_FALSE(IdleExpired(last + 9999, last, 10));
	EXPECT_TRUE(IdleExpired(last + 10000, last, 10));     // ちょうど10秒
	EXPECT_FALSE(IdleExpired(last + 999999999, last, 0)); // 0=無効
	EXPECT_EQ(IdleCheckAt(last, 30 * 60), last + 30LL * 60 * 1000);
	EXPECT_EQ(IdleCheckAt(last, 0), WakeTimer::kNone);
}
