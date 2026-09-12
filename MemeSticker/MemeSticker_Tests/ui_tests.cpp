#include "gtest/gtest.h"
#include "UiWidgets.h"

// --- ボタン ---------------------------------------------------------
// 「押して離した瞬間に確定」。押し下げただけでは発火しない。

TEST(UiButton, ClickFiresOnRelease) {
    UiButton b; b.rect = RECT{ 10, 10, 110, 40 };
    EXPECT_FALSE(b.Update(50, 20, true, true, false));   // 押した瞬間
    EXPECT_TRUE(b.pressed);
    EXPECT_TRUE(b.Update(50, 20, false, false, true));   // 離した瞬間に確定
    EXPECT_FALSE(b.pressed);
}

// 外で押し始めた場合は、中で離しても発火しない
TEST(UiButton, PressOutsideDoesNotFire) {
    UiButton b; b.rect = RECT{ 10, 10, 110, 40 };
    b.Update(200, 200, true, true, false);
    EXPECT_FALSE(b.pressed);
    EXPECT_FALSE(b.Update(50, 20, false, false, true));
}

// 押した後に外へ逃がせばキャンセルできる（一般的なボタンの挙動）
TEST(UiButton, DragOutCancels) {
    UiButton b; b.rect = RECT{ 10, 10, 110, 40 };
    b.Update(50, 20, true, true, false);
    EXPECT_TRUE(b.pressed);
    EXPECT_FALSE(b.Update(200, 200, false, false, true));
}

TEST(UiButton, HoverFollowsCursor) {
    UiButton b; b.rect = RECT{ 10, 10, 110, 40 };
    b.Update(50, 20, false, false, false);
    EXPECT_TRUE(b.hovered);
    b.Update(0, 0, false, false, false);
    EXPECT_FALSE(b.hovered);
}

// --- リスト ---------------------------------------------------------

TEST(UiList, RowAtMapsCoordinate) {
    UiList l; l.rect = RECT{ 0, 0, 200, 300 }; l.rowHeight = 30; l.count = 5;
    EXPECT_EQ(l.RowAt(10, 5), 0);
    EXPECT_EQ(l.RowAt(10, 35), 1);
    EXPECT_EQ(l.RowAt(10, 145), 4);
}

// 項目数を超えた位置と枠の外は選択されない
TEST(UiList, RowAtOutOfRange) {
    UiList l; l.rect = RECT{ 0, 0, 200, 300 }; l.rowHeight = 30; l.count = 5;
    EXPECT_EQ(l.RowAt(10, 200), -1);   // 行はあるが項目が無い
    EXPECT_EQ(l.RowAt(300, 10), -1);   // 枠の外
}

TEST(UiList, SelectOnPress) {
    UiList l; l.rect = RECT{ 0, 0, 200, 300 }; l.rowHeight = 30; l.count = 5;
    EXPECT_EQ(l.Update(10, 35, true), 1);
    EXPECT_EQ(l.selected, 1);
}

// 押していないフレームでは確定しないが、選択は保持される
TEST(UiList, SelectionPersists) {
    UiList l; l.rect = RECT{ 0, 0, 200, 300 }; l.rowHeight = 30; l.count = 5;
    l.Update(10, 35, true);
    EXPECT_EQ(l.Update(10, 35, false), -1);
    EXPECT_EQ(l.selected, 1);
}

TEST(UiList, RowRectMatchesRowHeight) {
    UiList l; l.rect = RECT{ 0, 0, 200, 300 }; l.rowHeight = 30; l.count = 5;
    RECT r = l.RowRect(2);
    EXPECT_EQ(r.top, 60);
    EXPECT_EQ(r.bottom, 90);
}

// --- リストのスクロール -----------------------------------------------
// 項目が枠に入り切らない時、表示位置をずらして見せる。
// 行の矩形と当たり判定の両方がスクロール量を見るので、見た目と操作がずれない。

TEST(UiList, VisibleRowsFromHeight) {
    UiList l; l.rect = RECT{ 0, 0, 200, 150 }; l.rowHeight = 30; l.count = 10;
    EXPECT_EQ(l.VisibleRows(), 5);
    EXPECT_EQ(l.MaxScroll(), 5);
}

TEST(UiList, ScrollShiftsVisibleRange) {
    UiList l; l.rect = RECT{ 0, 0, 200, 150 }; l.rowHeight = 30; l.count = 10;
    EXPECT_TRUE(l.RowVisible(0));
    EXPECT_FALSE(l.RowVisible(5));

    l.ScrollBy(2);
    EXPECT_FALSE(l.RowVisible(1));
    EXPECT_TRUE(l.RowVisible(2));
    EXPECT_TRUE(l.RowVisible(6));
}

// スクロール後は、枠の先頭に来るのがその行になる
TEST(UiList, ScrollMovesRowRectAndHit) {
    UiList l; l.rect = RECT{ 0, 0, 200, 150 }; l.rowHeight = 30; l.count = 10;
    l.ScrollBy(2);
    EXPECT_EQ(l.RowAt(10, 5), 2);
    EXPECT_EQ(l.RowRect(2).top, 0);
}

// 端を越えるスクロールは丸める
TEST(UiList, ScrollClampsAtEnds) {
    UiList l; l.rect = RECT{ 0, 0, 200, 150 }; l.rowHeight = 30; l.count = 10;
    l.ScrollBy(99);
    EXPECT_EQ(l.scroll, 5);
    l.ScrollBy(-99);
    EXPECT_EQ(l.scroll, 0);
}

// 項目が減ったら、行き過ぎたスクロールを戻す
TEST(UiList, ScrollClampsWhenCountShrinks) {
    UiList l; l.rect = RECT{ 0, 0, 200, 150 }; l.rowHeight = 30; l.count = 10;
    l.ScrollBy(5);
    l.count = 3;
    l.ScrollBy(0);
    EXPECT_EQ(l.scroll, 0);
}

// --- 画像を枠に収める -------------------------------------------------

// 1:1 の画像はサイズに関係なく枠ぴったりに収まる
TEST(UiFit, SquareFillsBox) {
    const RECT box{ 0, 0, 48, 48 };
    for (int s : { 16, 64, 256 }) {
        RECT r = UiFitRect(box, s, s);
        EXPECT_EQ(r.left, 0);
        EXPECT_EQ(r.right, 48);
        EXPECT_EQ(r.bottom - r.top, 48);
    }
}

// 横長は幅を基準に縮め、上下に均等な余白ができる
TEST(UiFit, WideImageKeepsAspect) {
    RECT r = UiFitRect(RECT{ 0, 0, 48, 48 }, 128, 64);
    EXPECT_EQ(r.right - r.left, 48);
    EXPECT_EQ(r.bottom - r.top, 24);
    EXPECT_EQ(r.top, 12);
}

// 縦長は高さを基準に縮め、左右に均等な余白ができる
TEST(UiFit, TallImageKeepsAspect) {
    RECT r = UiFitRect(RECT{ 0, 0, 48, 48 }, 64, 128);
    EXPECT_EQ(r.bottom - r.top, 48);
    EXPECT_EQ(r.right - r.left, 24);
    EXPECT_EQ(r.left, 12);
}

TEST(UiFit, InvalidSizeDoesNotCrash) {
    EXPECT_NO_THROW(UiFitRect(RECT{ 0, 0, 48, 48 }, 0, 0));
    EXPECT_NO_THROW(UiFitRect(RECT{ 0, 0, 48, 48 }, -5, 10));
}

// --- スクロールバー ---------------------------------------------------
// 「スクロールできること」を見せるための表示。操作はホイールで行う。

namespace {
    // FillRect の呼び出しを拾って、描かれた矩形を確かめる
    std::vector<RECT> g_barRects;
    void BarFillRect(void*, RECT r, float, float, float, float) { g_barRects.push_back(r); }
    DrawContext MakeBarContext() {
        DrawContext dc{};
        dc.FillRect = BarFillRect;
        return dc;
    }
}

// 全部見えているならバーを出さない（出しっぱなしにしない）
TEST(UiScrollbar, HiddenWhenAllVisible) {
    g_barRects.clear();
    DrawContext dc = MakeBarContext();
    UiStyle st;
    UiDrawScrollbar(&dc, RECT{ 0, 0, 200, 150 }, 8, 0, 5, 5, st);
    EXPECT_TRUE(g_barRects.empty());
}

// はみ出している時は、溝とつまみの2つを右端に描く
TEST(UiScrollbar, DrawsTrackAndThumbAtRight) {
    g_barRects.clear();
    DrawContext dc = MakeBarContext();
    UiStyle st;
    UiDrawScrollbar(&dc, RECT{ 0, 0, 200, 150 }, 8, 0, 5, 10, st);
    ASSERT_EQ(g_barRects.size(), 2u);
    EXPECT_EQ(g_barRects[0].left, 192);
    EXPECT_EQ(g_barRects[0].right, 200);
    EXPECT_EQ(g_barRects[1].top, 0);      // 先頭ではつまみも上端
}

// 末尾までスクロールしたら、つまみは下端に着く
TEST(UiScrollbar, ThumbReachesBottomAtMaxScroll) {
    g_barRects.clear();
    DrawContext dc = MakeBarContext();
    UiStyle st;
    UiDrawScrollbar(&dc, RECT{ 0, 0, 200, 150 }, 8, 5, 5, 10, st);
    ASSERT_EQ(g_barRects.size(), 2u);
    EXPECT_EQ(g_barRects[1].bottom, 150);
}
