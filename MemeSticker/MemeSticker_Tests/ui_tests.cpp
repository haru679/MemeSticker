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
