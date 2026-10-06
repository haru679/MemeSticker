#include <gtest/gtest.h>
#include "SurfaceManager.h"
#include "AnchorSnap.h"

//============================================================
// 台帳の鎖（層4：基盤専用の台帳を、通常の台帳の上にくっつける）
//============================================================

namespace {
	int AlwaysHit(const HitTestContext*) { return 1; }
	int NeverHit(const HitTestContext*)  { return 0; }
}

TEST(SystemLayerTest, AboveLedgerHidesNormalLedgerWhereItHits)
{
	const RECT mon{ 0, 0, 1920, 1080 };
	SurfaceManager normal, system;
	normal.SetMonitorRect(mon);
	system.SetMonitorRect(mon);
	normal.SetAbove(&system);

	// 通常の台帳：DLL(id=5) のサーフェス
	const int dll = normal.CreateOwned(Placement{ Anchor::TopLeft, 100, 100, 200, 200 },
	                                   nullptr, 0, (const void*)0x1, 5);
	// システム台帳：重なる所に、クリックを拾うものと拾わないもの
	system.CreateHostDraw(Placement{ Anchor::TopLeft, 150, 150, 20, 20 }, nullptr, AlwaysHit);
	system.CreateHostDraw(Placement{ Anchor::TopLeft, 250, 250, 20, 20 }, nullptr, NeverHit);

	// 上が拾う所：通常の台帳は「何も無い」、持ち主は基盤
	EXPECT_EQ(normal.TopmostIdAt(160, 160), 0);
	EXPECT_EQ(normal.TopmostPluginIdAt(160, 160), MEMESTICKER_HOST_PLUGINID);

	// 上が拾わない所（素通しの通知の文など）：通常の台帳がそのまま答える
	EXPECT_EQ(normal.TopmostIdAt(260, 260), dll);
	EXPECT_EQ(normal.TopmostPluginIdAt(260, 260), 5);

	// 上を触ったら、キー入力の宛先は基盤
	normal.UpdateFocus(160, 160);
	EXPECT_EQ(normal.FocusedPluginId(), MEMESTICKER_HOST_PLUGINID);
	normal.UpdateFocus(120, 120);
	EXPECT_EQ(normal.FocusedPluginId(), 5);

	// 上が拾う所では、通常の台帳のものは掴めない
	EXPECT_FALSE(normal.BeginDrag(160, 160));
}

// 通常の台帳でどれだけ手前に出しても、上の台帳より手前には来ない
TEST(SystemLayerTest, BringToFrontStaysBelowAboveLedger)
{
	const RECT mon{ 0, 0, 1920, 1080 };
	SurfaceManager normal, system;
	normal.SetMonitorRect(mon);
	system.SetMonitorRect(mon);
	normal.SetAbove(&system);

	const int dll = normal.CreateOwned(Placement{ Anchor::TopLeft, 0, 0, 100, 100 },
	                                   nullptr, 0, (const void*)0x1, 5);
	system.CreateHostDraw(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, nullptr, AlwaysHit);
	EXPECT_TRUE(normal.BringToFront(dll, 5));
	EXPECT_EQ(normal.TopmostIdAt(50, 50), 0);   // まだ上の台帳の下
}

//============================================================
// 置き場所（9方向の基準を、パネルの中心から選ぶ）
//============================================================

TEST(SystemLayerTest, NearestAnchorByThirds)
{
	const RECT mon{ 0, 0, 1920, 1080 };
	EXPECT_EQ(NearestAnchor(RECT{ 10, 10, 110, 60 }, mon), Anchor::TopLeft);
	EXPECT_EQ(NearestAnchor(RECT{ 1800, 10, 1900, 60 }, mon), Anchor::TopRight);
	EXPECT_EQ(NearestAnchor(RECT{ 900, 1000, 1000, 1060 }, mon), Anchor::BottomCenter);
	EXPECT_EQ(NearestAnchor(RECT{ 900, 500, 1000, 560 }, mon), Anchor::Center);
	EXPECT_EQ(NearestAnchor(RECT{ 1800, 1000, 1900, 1060 }, mon), Anchor::BottomRight);
}

// 基準を付け替えても、見た目の位置（画面上の矩形）は変わらない
TEST(SystemLayerTest, ReanchorKeepsVisualPosition)
{
	const RECT mon{ 0, 0, 1920, 1080 };
	const Placement p{ Anchor::TopLeft, 1700, 950, 120, 60 };   // 右下の区画にある
	const Placement q = ReanchorPlacement(p, mon);
	EXPECT_EQ(q.anchor, Anchor::BottomRight);
	const RECT a = resolveToAbsolute(p, mon), b = resolveToAbsolute(q, mon);
	EXPECT_EQ(a.left, b.left);
	EXPECT_EQ(a.top, b.top);
	EXPECT_EQ(a.right, b.right);
	EXPECT_EQ(a.bottom, b.bottom);
}
