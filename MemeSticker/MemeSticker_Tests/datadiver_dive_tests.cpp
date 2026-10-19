#include "gtest/gtest.h"
#include "logic/dive/Transition.h"   // plugins\DataDiver（追加のインクルードディレクトリ）
#include "logic/dive/BonusRoom.h"
#include <cmath>

namespace {
	bool Near(float a, float b, float eps = 0.001f) { return std::fabs(a - b) <= eps; }

	TransitionTimings Simple() {
		TransitionTimings m;
		m.twitchMs = 100; m.tearMs = 400; m.rushMs = 300; m.bandsMs = 200; m.blackMs = 100; m.bootMs = 500; m.crtOnMs = 400;
		m.ejectMs = 300; m.crtOffMs = 500; m.holdMs = 100; m.revealMs = 200; m.sealMs = 300;
		return m;
	}
}

//------------------------------------------------------------
// 入る・戻る演出の時間割
//------------------------------------------------------------
TEST(DDTransition, EnterPhasesInOrder) {
	const TransitionTimings m = Simple();
	EXPECT_TRUE(Transition::EnterAt(m, 0).phase == Transition::Enter::Twitch);
	EXPECT_TRUE(Transition::EnterAt(m, 99).phase == Transition::Enter::Twitch);
	EXPECT_TRUE(Transition::EnterAt(m, 100).phase == Transition::Enter::Tear);
	EXPECT_TRUE(Transition::EnterAt(m, 500).phase == Transition::Enter::Rush);
	EXPECT_TRUE(Transition::EnterAt(m, 800).phase == Transition::Enter::Bands);
	EXPECT_TRUE(Transition::EnterAt(m, 1000).phase == Transition::Enter::Black);
	EXPECT_TRUE(Transition::EnterAt(m, 1100).phase == Transition::Enter::Boot);
	EXPECT_TRUE(Transition::EnterAt(m, 1600).phase == Transition::Enter::CrtOn);
	EXPECT_TRUE(Transition::EnterAt(m, 2000).phase == Transition::Enter::Done);
	EXPECT_EQ(Transition::EnterTotalMs(m), 2000);
}

TEST(DDTransition, ProgressWithinPhase) {
	const TransitionTimings m = Simple();
	const auto a = Transition::EnterAt(m, 300);   // 裂ける段の真ん中
	EXPECT_TRUE(a.phase == Transition::Enter::Tear);
	EXPECT_TRUE(Near(a.t, 0.5f));
	const auto b = Transition::ExitAt(m, 300 + 250);
	EXPECT_TRUE(b.phase == Transition::Exit::CrtOff);
	EXPECT_TRUE(Near(b.t, 0.5f));
}

TEST(DDTransition, ZeroLengthPhaseIsSkipped) {
	TransitionTimings m = Simple();
	m.rushMs = 0;
	m.bandsMs = 0;
	EXPECT_TRUE(Transition::EnterAt(m, 500).phase == Transition::Enter::Black);
}

TEST(DDTransition, NegativeElapsedIsStart) {
	const auto a = Transition::EnterAt(Simple(), -50);
	EXPECT_TRUE(a.phase == Transition::Enter::Twitch);
	EXPECT_TRUE(Near(a.t, 0.0f));
}

TEST(DDTransition, ExitEnds) {
	const TransitionTimings m = Simple();
	EXPECT_TRUE(Transition::ExitAt(m, 0).phase == Transition::Exit::Eject);
	EXPECT_TRUE(Transition::ExitAt(m, 850).phase == Transition::Exit::Hold);
	EXPECT_TRUE(Transition::ExitAt(m, 900).phase == Transition::Exit::Reveal);
	EXPECT_TRUE(Transition::ExitAt(m, 1100).phase == Transition::Exit::Seal);
	EXPECT_TRUE(Transition::ExitAt(m, 1400).phase == Transition::Exit::Done);
	EXPECT_EQ(Transition::ExitTotalMs(m), 1400);
}

TEST(DDTransition, DecodeReadsValuesAndKeepsDefaults) {
	const TransitionTimings d;
	const TransitionTimings m = Transition::Decode(R"({ "tearMs": 900, "bandCount": 3, "rushMs": 1500, "selectHoldMs": 20000 })");
	EXPECT_EQ(m.tearMs, 900);
	EXPECT_EQ(m.bandCount, 3);
	EXPECT_EQ(m.rushMs, 1500);
	EXPECT_EQ(m.selectHoldMs, 20000);
	EXPECT_EQ(m.twitchMs, d.twitchMs);
	EXPECT_EQ(m.crtOnMs, d.crtOnMs);
}

TEST(DDTransition, DecodeRejectsBadValues) {
	const TransitionTimings d;
	const TransitionTimings m = Transition::Decode(R"({ "tearMs": -5, "crtOnMs": 999999, "bandCount": "x" })");
	EXPECT_EQ(m.tearMs, d.tearMs);
	EXPECT_EQ(m.crtOnMs, d.crtOnMs);
	EXPECT_EQ(m.bandCount, d.bandCount);
}

TEST(DDTransition, DecodeBrokenTextIsDefault) {
	const TransitionTimings d;
	const TransitionTimings m = Transition::Decode("{ broken");
	EXPECT_EQ(m.tearMs, d.tearMs);
	EXPECT_EQ(Transition::EnterTotalMs(m), Transition::EnterTotalMs(d));
}

//------------------------------------------------------------
// ボーナス部屋
//------------------------------------------------------------
TEST(DDBonusRoom, MovesBySpeedPerStep) {
	BonusRoom r;
	const float x0 = r.px;
	DiveCommand c; c.moveX = 1;
	for (int i = 0; i < 60; ++i) BonusRoomSim::Step(r, c);   // 1秒分
	EXPECT_TRUE(Near(r.px - x0, r.speed, 0.5f));
}

TEST(DDBonusRoom, DiagonalIsNotFaster) {
	BonusRoom a, b;
	DiveCommand straight; straight.moveX = 1;
	DiveCommand diag; diag.moveX = 1; diag.moveY = 1;
	for (int i = 0; i < 30; ++i) { BonusRoomSim::Step(a, straight); BonusRoomSim::Step(b, diag); }
	const float da = std::hypot(a.px - 160.0f, a.py - 700.0f);
	const float db = std::hypot(b.px - 160.0f, b.py - 700.0f);
	EXPECT_TRUE(Near(da, db, 0.5f));
}

TEST(DDBonusRoom, StaysInsideWalls) {
	BonusRoom r;
	DiveCommand c; c.moveX = -1; c.moveY = -1;
	for (int i = 0; i < 600; ++i) BonusRoomSim::Step(r, c);
	EXPECT_TRUE(Near(r.px, r.half));
	EXPECT_TRUE(Near(r.py, r.half));
}

TEST(DDBonusRoom, ReachesExitAndStops) {
	BonusRoom r;
	r.py = r.exitY + r.exitH * 0.5f;   // 出口の高さに合わせて右へ
	DiveCommand c; c.moveX = 1;
	int n = 0;
	while (!r.reachedExit && n < 2000) { BonusRoomSim::Step(r, c); ++n; }
	ASSERT_TRUE(r.reachedExit);
	const float x = r.px;
	BonusRoomSim::Step(r, c);
	EXPECT_TRUE(Near(r.px, x));   // 出口に入った後は動かない
}

TEST(DDBonusRoom, SameCommandsSameResult) {
	BonusRoom a, b;
	for (int i = 0; i < 300; ++i) {
		DiveCommand c;
		c.moveX = (i / 40) % 3 - 1;
		c.moveY = (i / 25) % 3 - 1;
		BonusRoomSim::Step(a, c);
		BonusRoomSim::Step(b, c);
	}
	EXPECT_TRUE(a.px == b.px && a.py == b.py && a.steps == b.steps);
}

TEST(DDBonusRoom, CameraFollowsAndClamps) {
	BonusRoom r;
	float cx = 0, cy = 0;
	r.px = 100; r.py = 100;
	BonusRoomSim::Camera(r, 1920, 1080, cx, cy);
	EXPECT_TRUE(Near(cx, 0) && Near(cy, 0));          // 左上の端：部屋の外は映さない
	r.px = 1400; r.py = 700;
	BonusRoomSim::Camera(r, 1920, 1080, cx, cy);
	EXPECT_TRUE(Near(cx, 1400 - 960) && Near(cy, 700 - 540));   // 真ん中に追う
	r.px = r.worldW; r.py = r.worldH;
	BonusRoomSim::Camera(r, 1920, 1080, cx, cy);
	EXPECT_TRUE(Near(cx, r.worldW - 1920) && Near(cy, r.worldH - 1080));
}

TEST(DDBonusRoom, CameraCentersSmallRoom) {
	BonusRoom r;
	r.worldW = 1000; r.worldH = 500;
	float cx = 0, cy = 0;
	BonusRoomSim::Camera(r, 1920, 1080, cx, cy);
	EXPECT_TRUE(Near(cx, -460) && Near(cy, -290));
}
