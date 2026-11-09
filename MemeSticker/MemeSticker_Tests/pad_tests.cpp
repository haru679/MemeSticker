#include "gtest/gtest.h"
#include "PadCore.h"
#include <cmath>

// PadCore は XInput と DirectInput の値を同じ形（MsPadState）にそろえる。
// DLL から見て「どのパッドでも、同じ向きに倒せば同じ値」になることを確かめる。

namespace {
	float Len(float x, float y) { return std::sqrt(x * x + y * y); }
}

TEST(PadCore, StickDeadZoneIsRound) {
	float x = 1, y = 1;
	PadCore::Stick(0.1f, 0.1f, 0.24f, x, y);    // 遊びの内側（斜め）
	EXPECT_EQ(x, 0.0f);
	EXPECT_EQ(y, 0.0f);
	// 遊びのすぐ外は小さく、端は1。軸ごとに除く時のように、斜めで片方だけ 0 にならない
	PadCore::Stick(0.3f, 0.3f, 0.24f, x, y);
	EXPECT_GT(x, 0.0f);
	EXPECT_GT(y, 0.0f);
	EXPECT_NEAR(x, y, 1e-6f);
	PadCore::Stick(1.0f, 0.0f, 0.24f, x, y);
	EXPECT_NEAR(x, 1.0f, 1e-6f);
	// 斜めの端（四角いゲートで 1,1 まで出る機種）でも長さ1を超えない
	PadCore::Stick(1.0f, 1.0f, 0.24f, x, y);
	EXPECT_NEAR(Len(x, y), 1.0f, 1e-5f);
}

// XInput は上が正、MsPadState は下が正（画面と同じ）
TEST(PadCore, XInputUpBecomesNegativeY) {
	const MsPadState s = PadCore::FromXInput(0, 0, 0, 0, 32767, 0, 0);
	EXPECT_EQ(s.kind, MS_PAD_XINPUT);
	EXPECT_EQ(s.size, sizeof(MsPadState));
	EXPECT_NEAR(s.lx, 0.0f, 1e-6f);
	EXPECT_NEAR(s.ly, -1.0f, 1e-5f);
	const MsPadState d = PadCore::FromXInput(0, 0, 0, 0, -32768, 0, 0);
	EXPECT_NEAR(d.ly, 1.0f, 1e-5f);
}

TEST(PadCore, XInputButtonsAndTriggers) {
	// 十字キー上・A・START・LB
	const MsPadState s = PadCore::FromXInput(0x0001 | 0x1000 | 0x0010 | 0x0100, 255, 10, 0, 0, 0, 0);
	EXPECT_EQ(s.buttons, (unsigned)(MS_PAD_UP | MS_PAD_A | MS_PAD_START | MS_PAD_LB));
	EXPECT_NEAR(s.lt, 1.0f, 1e-6f);
	EXPECT_EQ(s.rt, 0.0f);   // 遊びの内側
}

// DirectInput の十字キーは角度（0.01度）。8方向に分け、斜めは2つのビット
TEST(PadCore, PovToButtons) {
	EXPECT_EQ(PadCore::PovButtons(0xFFFFFFFFul), 0u);   // 離している
	EXPECT_EQ(PadCore::PovButtons(0), (unsigned)MS_PAD_UP);
	EXPECT_EQ(PadCore::PovButtons(9000), (unsigned)MS_PAD_RIGHT);
	EXPECT_EQ(PadCore::PovButtons(18000), (unsigned)MS_PAD_DOWN);
	EXPECT_EQ(PadCore::PovButtons(27000), (unsigned)MS_PAD_LEFT);
	EXPECT_EQ(PadCore::PovButtons(4500), (unsigned)(MS_PAD_UP | MS_PAD_RIGHT));
	EXPECT_EQ(PadCore::PovButtons(31500), (unsigned)(MS_PAD_LEFT | MS_PAD_UP));
	EXPECT_EQ(PadCore::PovButtons(35999), (unsigned)MS_PAD_UP);   // 一周の手前は上に戻る
}

// DirectInput は下が正のまま。軸は -1000〜1000 にそろえてある
TEST(PadCore, DirectInputAxesAndButtons) {
	unsigned char b[128] = {};
	b[0] = 0x80;   // 1番目 → A
	b[7] = 0x80;   // 8番目 → START
	const MsPadState s = PadCore::FromDirectInput(0, 1000, -1000, 0, 0xFFFFFFFFul, b, 128);
	EXPECT_EQ(s.kind, MS_PAD_DIRECTINPUT);
	EXPECT_NEAR(s.ly, 1.0f, 1e-5f);    // 下
	EXPECT_NEAR(s.rx, -1.0f, 1e-5f);   // 右スティックは Z
	EXPECT_EQ(s.buttons, (unsigned)(MS_PAD_A | MS_PAD_START));
	// 範囲の外の値が来ても1を超えない
	const MsPadState o = PadCore::FromDirectInput(5000, 0, 0, 0, 0xFFFFFFFFul, b, 0);
	EXPECT_LE(o.lx, 1.0f);
	EXPECT_EQ(o.buttons, 0u);
}

TEST(PadCore, MergeTakesAnyButtonAndStrongestStick) {
	MsPadState a = PadCore::FromXInput(0x1000, 0, 0, 16000, 0, 0, 0);    // A・右へ少し
	MsPadState b = PadCore::FromXInput(0x0002, 0, 200, -32768, 0, 0, 0); // 下・左へいっぱい
	const MsPadState pads[2] = { a, b };
	const MsPadState m = PadCore::Merge(pads, 2);
	EXPECT_EQ(m.buttons, (unsigned)(MS_PAD_A | MS_PAD_DOWN));
	EXPECT_NEAR(m.lx, b.lx, 1e-6f);
	EXPECT_NEAR(m.rt, b.rt, 1e-6f);
	EXPECT_EQ(m.kind, MS_PAD_XINPUT);
	const MsPadState none = PadCore::Merge(nullptr, 0);
	EXPECT_EQ(none.buttons, 0u);
	EXPECT_EQ(none.kind, MS_PAD_NONE);
}
