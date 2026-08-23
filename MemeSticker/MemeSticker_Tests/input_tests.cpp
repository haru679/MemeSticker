#include "gtest/gtest.h"
#include "InputState.h"

namespace {
	const int A = 65, B = 66, SP = 32;
}

// 押した瞬間：前フレームで押されておらず、今押された
TEST(InputState, Pressed_OnlyAtMoment) {
	InputState in;
	in.Update(16);
	in.OnKey(A, true);
	EXPECT_TRUE(in.IsDown(A));
	EXPECT_TRUE(in.IsPressed(A));
	EXPECT_FALSE(in.IsReleased(A));
}

// 押しっぱなし：次フレームでは「押してる間」だが「押した瞬間」ではない
TEST(InputState, Held_NotPressedAfterFirstFrame) {
	InputState in;
	in.Update(16);
	in.OnKey(A, true);
	in.Update(16);
	EXPECT_TRUE(in.IsDown(A));
	EXPECT_FALSE(in.IsPressed(A));
}

// 離した瞬間
TEST(InputState, Released_OnlyAtMoment) {
	InputState in;
	in.Update(16);
	in.OnKey(A, true);
	in.Update(16);
	in.OnKey(A, false);
	EXPECT_FALSE(in.IsDown(A));
	EXPECT_TRUE(in.IsReleased(A));
	in.Update(16);
	EXPECT_FALSE(in.IsReleased(A));
}

// 同時押し：各キー独立。片方を離しても他に影響しない
TEST(InputState, SimultaneousKeys_Independent) {
	InputState in;
	in.Update(16);
	in.OnKey(A, true);
	in.OnKey(B, true);
	in.OnKey(SP, true);
	EXPECT_TRUE(in.IsPressed(A));
	EXPECT_TRUE(in.IsPressed(B));
	EXPECT_TRUE(in.IsPressed(SP));

	in.Update(16);
	in.OnKey(B, false);
	EXPECT_TRUE(in.IsReleased(B));
	EXPECT_TRUE(in.IsDown(A));
	EXPECT_TRUE(in.IsDown(SP));
	EXPECT_FALSE(in.IsReleased(A));
}

// 範囲外の仮想キーコードは無視（落ちない）
TEST(InputState, OutOfRange_Safe) {
	InputState in;
	in.OnKey(-1, true);
	in.OnKey(9999, true);
	EXPECT_FALSE(in.IsDown(-1));
	EXPECT_FALSE(in.IsDown(9999));
}

// Clear：全キーを離した扱いにする（フォーカス喪失時の押しっぱなし防止）
TEST(InputState, Clear_ResetsAll) {
	InputState in;
	in.OnKey(A, true);
	in.OnKey(SP, true);
	in.Clear();
	EXPECT_FALSE(in.IsDown(A));
	EXPECT_FALSE(in.IsDown(SP));
}

// リピート：押した瞬間に初回、firstDelayまでは追加発火なし
TEST(InputState, Repeat_FirstThenWaitsDelay) {
	InputState in;
	in.Update(16);
	in.OnKey(A, true);
	EXPECT_TRUE(in.IsRepeat(A, 400, 100));   // 初回

	int fires = 0;
	for (int f = 0; f < 20; ++f) {            // ~320ms（firstDelay前）
		in.Update(16);
		if (in.IsRepeat(A, 400, 100)) ++fires;
	}
	EXPECT_EQ(fires, 0);                       // まだリピートしない
}

// リピート：firstDelayを超えるとinterval間隔で発火する
TEST(InputState, Repeat_FiresAfterDelay) {
	InputState in;
	in.Update(16);
	in.OnKey(A, true);
	in.IsRepeat(A, 400, 100);                  // 初回消費

	int fires = 0;
	for (int f = 0; f < 52; ++f) {            // ~832ms
		in.Update(16);
		if (in.IsRepeat(A, 400, 100)) ++fires;
	}
	// 400ms超えてから約432ms、100msごと → 4〜5回
	EXPECT_GE(fires, 4);
	EXPECT_LE(fires, 5);
}

// リピート：離すとリセットされ、再押下で初回から
TEST(InputState, Repeat_ResetsOnRelease) {
	InputState in;
	in.Update(16);
	in.OnKey(A, true);
	in.IsRepeat(A, 400, 100);
	in.Update(16);
	in.OnKey(A, false);
	in.Update(16);
	EXPECT_FALSE(in.IsRepeat(A, 400, 100));
	in.OnKey(A, true);
	EXPECT_TRUE(in.IsRepeat(A, 400, 100));     // 再押下で初回
}
