#include "gtest/gtest.h"
#include "PlacementResolve.h"
#include "SurfaceManager.h"

// カーソル座標の窓口（GetCursorLocal）の変換部分。
// DLLのUIはこの値でホバー・押下位置を決めるので、ズレると押せない／
// 別のボタンが反応する。ランチャーが使っている経路と同じ計算を検証する。

namespace {
    const RECT kRef = RECT{ 0, 0, 1920, 1080 };
}

// 左上アンカーなら、サーフェス左上に置いたカーソルが原点になる
TEST(CursorLocal, OriginIsSurfaceTopLeft) {
    Placement p{ Anchor::TopLeft, 100, 50, 200, 150 };
    int lx = 0, ly = 0;
    EXPECT_TRUE(cursorToLocal(p, kRef, 100, 50, lx, ly));
    EXPECT_EQ(lx, 0);
    EXPECT_EQ(ly, 0);
}

// 右端・下端は含まない（幅200なら有効な最大は199）。
// ここを含めると隣のサーフェスと同時に「内側」になる。
TEST(CursorLocal, FarEdgeIsExclusive) {
    Placement p{ Anchor::TopLeft, 0, 0, 200, 150 };
    int lx = 0, ly = 0;
    EXPECT_TRUE(cursorToLocal(p, kRef, 199, 149, lx, ly));
    EXPECT_FALSE(cursorToLocal(p, kRef, 200, 149, lx, ly));
    EXPECT_FALSE(cursorToLocal(p, kRef, 199, 150, lx, ly));
}

// 外側でも座標は書き込む（負の値）。UI側が「どちらへ外れたか」を使えるように。
TEST(CursorLocal, OutsideStillWritesCoords) {
    Placement p{ Anchor::TopLeft, 100, 50, 200, 150 };
    int lx = 0, ly = 0;
    EXPECT_FALSE(cursorToLocal(p, kRef, 90, 40, lx, ly));
    EXPECT_EQ(lx, -10);
    EXPECT_EQ(ly, -10);
}

// 中央アンカーでも同じ結果になる（軸分解の計算が効いているか）
TEST(CursorLocal, WorksWithCenterAnchor) {
    Placement p{ Anchor::Center, 0, 0, 200, 150 };
    const RECT abs = resolveToAbsolute(p, kRef);
    int lx = 0, ly = 0;
    EXPECT_TRUE(cursorToLocal(p, kRef, (int)abs.left + 30, (int)abs.top + 40, lx, ly));
    EXPECT_EQ(lx, 30);
    EXPECT_EQ(ly, 40);
}

// 右下アンカーでも同じ（Far軸は計算式が別）
TEST(CursorLocal, WorksWithBottomRightAnchor) {
    Placement p{ Anchor::BottomRight, 80, 80, 280, 180 };
    const RECT abs = resolveToAbsolute(p, kRef);
    int lx = 0, ly = 0;
    EXPECT_TRUE(cursorToLocal(p, kRef, (int)abs.right - 1, (int)abs.bottom - 1, lx, ly));
    EXPECT_EQ(lx, 279);
    EXPECT_EQ(ly, 179);
}

// サーフェスを動かせばローカル座標も追従する（位置の真実は台帳だけが持つ）
TEST(CursorLocal, FollowsMovedSurface) {
    Placement a{ Anchor::TopLeft, 100, 100, 200, 150 };
    Placement b{ Anchor::TopLeft, 300, 100, 200, 150 };
    int lx = 0, ly = 0;
    EXPECT_TRUE(cursorToLocal(a, kRef, 150, 150, lx, ly));
    EXPECT_EQ(lx, 50);
    EXPECT_FALSE(cursorToLocal(b, kRef, 150, 150, lx, ly));
}

// サイズ0のサーフェスはどこを指しても内側にならない（不正値でUIを暴走させない）
TEST(CursorLocal, ZeroSizeIsNeverInside) {
    Placement p{ Anchor::TopLeft, 100, 100, 0, 0 };
    int lx = 0, ly = 0;
    EXPECT_FALSE(cursorToLocal(p, kRef, 100, 100, lx, ly));
}

// 台帳から取った Placement でも同じ結果になる。
// ＝DLLが GetCursorLocal で得る値と、ランチャーが自前で計算する値が一致する。
TEST(CursorLocal, MatchesLedgerPlacement) {
    SurfaceManager m;
    m.SetMonitorRect(kRef);
    const int id = m.Create(Placement{ Anchor::TopLeft, 100, 50, 200, 150 }, 1, 1, 1, 1);

    Placement pl{};
    ASSERT_TRUE(m.GetPlacement(id, pl));

    int lx = 0, ly = 0;
    EXPECT_TRUE(cursorToLocal(pl, m.MonitorRect(), 160, 100, lx, ly));
    EXPECT_EQ(lx, 60);
    EXPECT_EQ(ly, 50);
}

// 無効IDでは Placement が取れない＝窓口は0を返す側へ倒れる
TEST(CursorLocal, InvalidIdHasNoPlacement) {
    SurfaceManager m;
    m.SetMonitorRect(kRef);
    Placement pl{};
    EXPECT_FALSE(m.GetPlacement(9999, pl));
}

// カーソルの下の持ち主を返す（ホットキーの対象決定に使う）
TEST(SurfaceManagerTest, TopmostPluginIdAt_ReturnsOwnerOfTopmost)
{
    SurfaceManager sm;
    sm.SetMonitorRect(RECT{ 0, 0, 1920, 1080 });

    // DLL(id=5)のサーフェス。plugin無し＝矩形全体が不透明
    const void* owner = (const void*)0x1;
    sm.CreateOwned(Placement{ Anchor::TopLeft, 100, 100, 50, 50 }, nullptr, 0, owner, 5);

    EXPECT_EQ(sm.TopmostPluginIdAt(120, 120), 5);
    EXPECT_EQ(sm.TopmostPluginIdAt(10, 10), MEMESTICKER_NO_FOCUS);   // 何も無い

    // 手前に基盤のサーフェスを重ねると、重なった所は基盤が答える
    sm.Create(Placement{ Anchor::TopLeft, 110, 110, 50, 50 }, 1, 1, 1, 1);
    EXPECT_EQ(sm.TopmostPluginIdAt(120, 120), MEMESTICKER_HOST_PLUGINID);
    EXPECT_EQ(sm.TopmostPluginIdAt(105, 105), 5);                    // 重なっていない所

    // 非表示にしたDLLは対象にならない
    sm.SetVisibleByOwner(owner, false);
    EXPECT_EQ(sm.TopmostPluginIdAt(105, 105), MEMESTICKER_NO_FOCUS);
}

TEST(SurfaceManagerTest, PluginIdOf_ReturnsOwnerOrNoFocus)
{
    SurfaceManager sm;
    const int dll = sm.CreateOwned(Placement{ Anchor::TopLeft, 0, 0, 10, 10 },
        nullptr, 0, (const void*)0x1, 5);
    const int host = sm.Create(Placement{ Anchor::TopLeft, 0, 0, 10, 10 }, 1, 1, 1, 1);
    EXPECT_EQ(sm.PluginIdOf(dll), 5);
    EXPECT_EQ(sm.PluginIdOf(host), MEMESTICKER_HOST_PLUGINID);
    EXPECT_EQ(sm.PluginIdOf(9999), MEMESTICKER_NO_FOCUS);   // 無いID
}