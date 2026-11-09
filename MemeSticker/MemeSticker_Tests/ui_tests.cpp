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

// --- 長押しで並べ替え -------------------------------------------------

static UiList MakeReorderList() {
    UiList l; l.rect = RECT{ 0, 0, 200, 100 }; l.rowHeight = 20; l.count = 8;
    return l;
}

// 押してすぐ離す（ふつうのクリック）では掴まない
TEST(UiListReorder, ShortPressDoesNotDrag) {
    UiList l = MakeReorderList(); UiListReorder r; int f = -1, t = -1;
    r.Update(l, 10, 10, true, true, false, 0.0, f, t);
    r.Update(l, 10, 10, true, false, false, 100.0, f, t);
    EXPECT_FALSE(r.dragging);
    EXPECT_FALSE(r.Update(l, 10, 10, false, false, true, 16.0, f, t));
}

TEST(UiListReorder, HoldThenMoveReorders) {
    UiList l = MakeReorderList(); UiListReorder r; int f = -1, t = -1;
    r.Update(l, 10, 10, true, true, false, 0.0, f, t);
    r.Update(l, 10, 10, true, false, false, 450.0, f, t);
    EXPECT_TRUE(r.dragging);
    EXPECT_EQ(r.from, 0);
    r.Update(l, 10, 65, true, false, false, 16.0, f, t);
    EXPECT_EQ(r.target, 3);
    EXPECT_TRUE(r.Update(l, 10, 65, false, false, true, 16.0, f, t));
    EXPECT_EQ(f, 0);
    EXPECT_EQ(t, 3);
    EXPECT_FALSE(r.dragging);
}

// 長押しを待つ間に動いたら取りやめ
TEST(UiListReorder, MovingBeforeHoldCancels) {
    UiList l = MakeReorderList(); UiListReorder r; int f = -1, t = -1;
    r.Update(l, 10, 10, true, true, false, 0.0, f, t);
    r.Update(l, 10, 30, true, false, false, 100.0, f, t);
    r.Update(l, 10, 30, true, false, false, 500.0, f, t);
    EXPECT_FALSE(r.dragging);
}

TEST(UiListReorder, ReleaseOnSameRowDoesNothing) {
    UiList l = MakeReorderList(); UiListReorder r; int f = -1, t = -1;
    r.Update(l, 10, 30, true, true, false, 0.0, f, t);
    r.Update(l, 10, 30, true, false, false, 450.0, f, t);
    EXPECT_FALSE(r.Update(l, 10, 30, false, false, true, 16.0, f, t));
}

// 枠の外でも、入る位置は見えている端の行に留まる
TEST(UiListReorder, TargetClampsToVisibleRows) {
    UiList l = MakeReorderList(); UiListReorder r;
    EXPECT_EQ(r.TargetAt(l, -50), 0);
    EXPECT_EQ(r.TargetAt(l, 500), 4);
    l.count = 2;
    EXPECT_EQ(r.TargetAt(l, 90), 1);
}

// 押したまま止まっていても掴めるよう、残り時間で起こしてもらう
TEST(UiListReorder, WakeAfterWhileWaitingForHold) {
    UiList l = MakeReorderList(); UiListReorder r; int f = -1, t = -1;
    EXPECT_EQ(r.WakeAfterMs(), -1);
    r.Update(l, 10, 10, true, true, false, 0.0, f, t);
    r.Update(l, 10, 10, true, false, false, 100.0, f, t);
    EXPECT_EQ(r.WakeAfterMs(), 300);
    r.Update(l, 10, 10, true, false, false, 300.0, f, t);
    EXPECT_TRUE(r.dragging);
    EXPECT_EQ(r.WakeAfterMs(), -1);
}

TEST(UiListReorder, PressOutsideRowsIgnored) {
    UiList l = MakeReorderList(); l.count = 2; UiListReorder r; int f = -1, t = -1;
    r.Update(l, 10, 90, true, true, false, 0.0, f, t);
    r.Update(l, 10, 90, true, false, false, 500.0, f, t);
    EXPECT_FALSE(r.dragging);
    EXPECT_EQ(r.WakeAfterMs(), -1);
}

TEST(UiMoveItem, MovesDownAndUp) {
    std::vector<int> v{ 0, 1, 2, 3 };
    UiMoveItem(v, 0, 2);
    EXPECT_EQ(v, (std::vector<int>{ 1, 2, 0, 3 }));
    UiMoveItem(v, 3, 0);
    EXPECT_EQ(v, (std::vector<int>{ 3, 1, 2, 0 }));
}

TEST(UiMoveItem, OutOfRangeDoesNothing) {
    std::vector<int> v{ 0, 1, 2 };
    UiMoveItem(v, -1, 1);
    UiMoveItem(v, 0, 3);
    UiMoveItem(v, 1, 1);
    EXPECT_EQ(v, (std::vector<int>{ 0, 1, 2 }));
}

// --- プルダウン -------------------------------------------------------

static UiDropdown MakeDropdown() {
    UiDropdown d; d.rect = RECT{ 10, 10, 110, 36 }; d.rowHeight = 20; d.count = 3; d.selected = 0;
    return d;
}

TEST(UiDropdown, PressOnBoxOpens) {
    UiDropdown d = MakeDropdown();
    EXPECT_EQ(d.Update(50, 20, true), -1);
    EXPECT_TRUE(d.open);
    EXPECT_TRUE(d.consumed);
}

// 一覧は箱の真下に開く。項目を押すと選んで閉じ、その押下は下の部品へ渡さない
TEST(UiDropdown, PressOnRowSelectsAndCloses) {
    UiDropdown d = MakeDropdown();
    d.Update(50, 20, true);
    const RECT r2 = d.RowRect(2);
    EXPECT_EQ(r2.top, 76);
    EXPECT_EQ(d.Update(50, (int)r2.top + 5, true), 2);
    EXPECT_EQ(d.selected, 2);
    EXPECT_FALSE(d.open);
    EXPECT_TRUE(d.consumed);
}

TEST(UiDropdown, PressOutsideClosesWithoutSelecting) {
    UiDropdown d = MakeDropdown();
    d.Update(50, 20, true);
    EXPECT_EQ(d.Update(300, 300, true), -1);
    EXPECT_FALSE(d.open);
    EXPECT_EQ(d.selected, 0);
    EXPECT_TRUE(d.consumed);
}

TEST(UiDropdown, SameRowReturnsNone) {
    UiDropdown d = MakeDropdown();
    d.Update(50, 20, true);
    EXPECT_EQ(d.Update(50, (int)d.RowRect(0).top + 5, true), -1);
    EXPECT_FALSE(d.open);
}

TEST(UiDropdown, ClosedIgnoresOutsidePress) {
    UiDropdown d = MakeDropdown();
    d.Update(300, 300, true);
    EXPECT_FALSE(d.open);
    EXPECT_FALSE(d.consumed);
}

TEST(UiDropdown, OpensUpwardWhenNoRoomBelow) {
    UiDropdown d; d.rect = RECT{ 10, 200, 110, 226 }; d.rowHeight = 20; d.count = 3;
    d.limitBottom = 240;
    const RECT l = d.ListRect();
    EXPECT_EQ(l.bottom, 200);
    EXPECT_EQ(l.top, 140);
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

// はみ出している時だけ、枠を目立たせて、下にまだあれば「▼」を出す（文字ではなく矩形で描く）
namespace {
    std::vector<std::string> g_frameTexts;
    void FrameText(void*, const char* s, int, int) { g_frameTexts.push_back(s); }
    void FrameTextColor(void*, const char* s, int, int, float, float, float, float) { g_frameTexts.push_back(s); }
    int  FrameTextH(void*) { return 18; }
    int  FrameTextW(void*, const char*) { return 40; }
}

TEST(UiScrollFrame, QuietWhenAllVisible) {
    g_barRects.clear(); g_frameTexts.clear();
    DrawContext dc = MakeBarContext();
    dc.DrawText = FrameText; dc.DrawTextColor = FrameTextColor; dc.TextHeight = FrameTextH; dc.TextWidth = FrameTextW;
    UiStyle st;
    UiDrawScrollFrame(&dc, RECT{ 0, 0, 200, 150 }, 10, 0, 5, 5, st);
    EXPECT_EQ(g_barRects.size(), 4u);        // 薄い枠だけ（上下左右）
    EXPECT_TRUE(g_frameTexts.empty());       // 「▼」は出さない
}

TEST(UiScrollFrame, ShowsRestWhileMoreBelow) {
    g_barRects.clear(); g_frameTexts.clear();
    DrawContext dc = MakeBarContext();
    dc.DrawText = FrameText; dc.DrawTextColor = FrameTextColor; dc.TextHeight = FrameTextH; dc.TextWidth = FrameTextW;
    UiStyle st;
    UiDrawScrollFrame(&dc, RECT{ 0, 0, 200, 150 }, 10, 2, 5, 10, st);
    EXPECT_TRUE(g_frameTexts.empty());       // 件数も記号の文字も出さない（まだ下にあることだけ伝える）
    ASSERT_EQ(g_barRects.size(), 4u + 2u + 5u);   // 枠4・帯と帯の上の線・▼の5段
    const RECT strip = g_barRects[4];
    EXPECT_EQ(strip.bottom - strip.top, kUiScrollMoreH);   // 文字の高さに関わらず細い帯
    EXPECT_EQ(strip.bottom, 149);
    // 帯はスクロールバーに掛けない
    for (const RECT& r : g_barRects) EXPECT_LE(r.right, 200);
    EXPECT_LE(strip.right, 200 - 10);
    // ▼は上が幅9、下が幅1
    EXPECT_EQ(g_barRects[6].right - g_barRects[6].left, 9);
    EXPECT_EQ(g_barRects[10].right - g_barRects[10].left, 1);
}

// 下にまだ行がある間だけ、帯の上までしか押せない
TEST(UiScrollFrame, HotBottomStopsAboveStrip) {
    UiList l;
    l.rect = RECT{ 0, 0, 200, 150 };
    l.rowHeight = 30;    // 5行見える
    l.count = 10;
    l.scroll = 0;
    EXPECT_EQ(UiListHotBottom(l), 149 - kUiScrollMoreH);
    l.scroll = 5;        // 一番下まで来た
    EXPECT_EQ(UiListHotBottom(l), 150);
    l.count = 5;         // 全部見えている
    l.scroll = 0;
    EXPECT_EQ(UiListHotBottom(l), 150);
}

TEST(UiScrollFrame, NoRestAtBottom) {
    g_barRects.clear(); g_frameTexts.clear();
    DrawContext dc = MakeBarContext();
    dc.DrawText = FrameText; dc.DrawTextColor = FrameTextColor; dc.TextHeight = FrameTextH; dc.TextWidth = FrameTextW;
    UiStyle st;
    UiDrawScrollFrame(&dc, RECT{ 0, 0, 200, 150 }, 10, 5, 5, 10, st);   // 一番下まで来た
    EXPECT_TRUE(g_frameTexts.empty());
    EXPECT_EQ(g_barRects.size(), 4u);        // 目立つ枠は残す（まだ上に戻れる）
}

// --- 検索の書き方（UiQuery）-------------------------------------------
// 語＝名前、@語＝持ち主、#語＝キー。空白＝かつ、|＝または、-＝除く

TEST(UiQuery, EmptyMatchesAll) {
    EXPECT_TRUE(UiQuery::Parse("").Match("端末", "DataDiver", "Ctrl+Alt+T"));
    EXPECT_TRUE(UiQuery::Parse("   ").Empty());
}

TEST(UiQuery, PlainWordIsName) {
    const UiQuery q = UiQuery::Parse("端末");
    EXPECT_TRUE(q.Match("端末", "DataDiver", "Ctrl+Alt+T"));
    EXPECT_FALSE(q.Match("お店", "端末プラグイン", "Ctrl+Alt+T"));   // 持ち主の名前には当てない
}

TEST(UiQuery, AtIsOwnerAndHashIsKey) {
    EXPECT_TRUE(UiQuery::Parse("@data").Match("端末", "DataDiver", "Ctrl+Alt+T"));
    EXPECT_FALSE(UiQuery::Parse("@data").Match("data", "基盤", "Ctrl+Alt+T"));
    EXPECT_TRUE(UiQuery::Parse("#alt+t").Match("端末", "DataDiver", "Ctrl+Alt+T"));
    EXPECT_FALSE(UiQuery::Parse("#f5").Match("端末", "DataDiver", "Ctrl+Alt+T"));
}

TEST(UiQuery, SpaceIsAndBarIsOr) {
    const UiQuery both = UiQuery::Parse("@data #m");
    EXPECT_TRUE(both.Match("お店", "DataDiver", "Ctrl+Alt+M"));
    EXPECT_FALSE(both.Match("端末", "DataDiver", "Ctrl+Alt+T"));
    const UiQuery either = UiQuery::Parse("端末 | お店");
    EXPECT_TRUE(either.Match("端末", "DataDiver", ""));
    EXPECT_TRUE(either.Match("お店 出す／しまう", "DataDiver", ""));
    EXPECT_FALSE(either.Match("亀裂を出す", "DataDiver", ""));
}

TEST(UiQuery, MinusExcludes) {
    const UiQuery q = UiQuery::Parse("@data -#f");
    EXPECT_TRUE(q.Match("端末", "DataDiver", "Ctrl+Alt+T"));
    EXPECT_FALSE(q.Match("亀裂を出す", "DataDiver", "Ctrl+Alt+F5"));
}

// 日本語入力のまま打った全角の記号・空白も同じに扱う
TEST(UiQuery, FullWidthSymbols) {
    const UiQuery q = UiQuery::Parse("＠ｄａｔａ　＃ｍ");
    EXPECT_TRUE(q.Match("お店", "DataDiver", "Ctrl+Alt+M"));
    EXPECT_TRUE(UiQuery::Parse("端末｜お店").Match("お店", "", ""));
}

// 打ちかけの記号だけの語は無視する（"@" と打った瞬間に何も出なくならないように）
TEST(UiQuery, LoneSymbolIsIgnored) {
    EXPECT_TRUE(UiQuery::Parse("@").Match("端末", "DataDiver", ""));
    EXPECT_TRUE(UiQuery::Parse("端末 #").Match("端末", "DataDiver", ""));
}

// --- テキスト入力 -----------------------------------------------------
// 文字はホストの文字入力から MsTextEvent で届く。ここでは届いた後の編集だけを見る。
// （ホストとのやり取り・選択・元に戻すは TextInputTest.cpp で見ている）

namespace {
    MsTextEvent TypeChar(const char* utf8) {
        MsTextEvent e = {}; e.type = MS_TEXT_CHAR;
        for (int i = 0; utf8[i] && i < 7; ++i) e.utf8[i] = utf8[i];
        return e;
    }
    MsTextEvent TypeKey(int key) {
        MsTextEvent e = {}; e.type = MS_TEXT_KEY; e.key = key;
        return e;
    }
}

TEST(UiTextField, ClickFocusesAndOutsideBlurs) {
    UiTextField f; f.rect = RECT{ 0, 0, 200, 30 };
    f.Update(10, 10, true, true, false);
    EXPECT_TRUE(f.focused);
    f.Update(500, 500, true, true, false);
    EXPECT_FALSE(f.focused);
}

TEST(UiTextField, TypesAndBackspaces) {
    UiTextField f; f.Focus();
    f.OnTextEvent(TypeChar("a"));
    f.OnTextEvent(TypeChar("B"));
    EXPECT_EQ(f.text, "aB");
    f.OnTextEvent(TypeKey(MS_KEY_BACKSPACE));
    EXPECT_EQ(f.text, "a");
}

// 上限を超えたら受けない（際限なく伸びない）。数えるのはバイトではなく字数
TEST(UiTextField, RespectsMaxChars) {
    UiTextField f; f.Focus(); f.maxChars = 3;
    for (int i = 0; i < 10; ++i) f.OnTextEvent(TypeChar("A"));
    EXPECT_EQ(f.text.size(), 3u);
}

// UTF-8は1文字が複数バイト。1回の削除で1文字ぶん消える
TEST(UiTextField, BackspaceDeletesWholeUtf8Char) {
    UiTextField f;
    f.text = "\u3042\u3044";
    f.caret = f.text.size();
    f.Backspace();
    EXPECT_EQ(f.text, "\u3042");
}

TEST(UiTextField, CaretMovesByCharNotByte) {
    UiTextField f; f.text = "\u3042a"; f.caret = f.text.size();
    f.MoveCaret(-1);
    EXPECT_EQ(f.caret, 3u);            // 'a' の手前＝3バイト目
    f.MoveCaret(-1);
    EXPECT_EQ(f.caret, 0u);
}

// キャレット位置に差し込まれる（末尾追記だけではない）
TEST(UiTextField, InsertsAtCaret) {
    UiTextField f; f.Focus();
    f.text = "ac"; f.caret = 1;
    f.OnTextEvent(TypeChar("b"));
    EXPECT_EQ(f.text, "abc");
    EXPECT_EQ(f.caret, 2u);
}

TEST(UiTextField, EnterConfirmsAndBlurs) {
    UiTextField f; f.Focus();
    EXPECT_TRUE(f.OnTextEvent(TypeKey(MS_KEY_ENTER)));
    EXPECT_FALSE(f.focused);
    EXPECT_EQ(f.TakeResult(), UiTextField::kCommitted);
}

// 焦点が無ければ何も起きない（他のUIへ流れる入力を横取りしない）
TEST(UiTextField, IgnoresKeysWhenUnfocused) {
    UiTextField f;
    f.OnTextEvent(TypeChar("A"));
    EXPECT_TRUE(f.text.empty());
}

// --- vk→文字 ---------------------------------------------------------

TEST(CharFromVk, LettersRespectShift) {
    EXPECT_EQ(CharFromVk('A', false), 'a');
    EXPECT_EQ(CharFromVk('A', true), 'A');
}

// Shift+数字は配列で記号が変わるので拾わない
TEST(CharFromVk, DigitsOnlyWithoutShift) {
    EXPECT_EQ(CharFromVk('1', false), '1');
    EXPECT_EQ(CharFromVk('1', true), 0);
}

TEST(CharFromVk, NonCharacterKeysReturnZero) {
    EXPECT_EQ(CharFromVk(VK_F1, false), 0);
    EXPECT_EQ(CharFromVk(VK_RETURN, false), 0);
}

// --- 折り返し ---------------------------------------------------------
// 1文字を幅10として測る偽の文字幅（英数も日本語も同じ幅）
namespace {
    int WrapFakeWidth(void*, const char* utf8) {
        int n = 0;
        for (const char* p = utf8; *p; ++p) if (((unsigned char)*p & 0xC0) != 0x80) ++n;
        return n * 10;
    }
    DrawContext MakeWrapContext() {
        DrawContext dc{};
        dc.TextWidth = WrapFakeWidth;
        return dc;
    }
}

// 日本語の文の中に空白があっても、そこまで戻らずに行の端で折り返す
TEST(UiWrap, JapaneseDoesNotBackUpToSpace) {
    DrawContext dc = MakeWrapContext();
    const auto lines = UiWrapText(&dc, "ABC あいうえおかき", 80, 10);   // 1行8文字
    ASSERT_EQ(lines.size(), 2u);
    EXPECT_EQ(lines[0], std::string("ABC あいうえ"));
    EXPECT_EQ(lines[1], std::string("おかき"));
}

// 英単語の途中では切らず、直前の空白で折り返す（空白は落とす）
TEST(UiWrap, EnglishWrapsAtSpace) {
    DrawContext dc = MakeWrapContext();
    const auto lines = UiWrapText(&dc, "hello world", 80, 10);
    ASSERT_EQ(lines.size(), 2u);
    EXPECT_EQ(lines[0], std::string("hello"));
    EXPECT_EQ(lines[1], std::string("world"));
}

// 日本語の直後に英単語が来たら、日本語の文字の後で折り返す
TEST(UiWrap, EnglishAfterJapaneseWrapsAfterJapaneseChar) {
    DrawContext dc = MakeWrapContext();
    const auto lines = UiWrapText(&dc, "あいうえおSticker", 80, 10);
    ASSERT_EQ(lines.size(), 2u);
    EXPECT_EQ(lines[0], std::string("あいうえお"));
    EXPECT_EQ(lines[1], std::string("Sticker"));
}

// --- 部分一致の検索 ---------------------------------------------------

TEST(UiTextContains, EmptyQueryMatchesAll) {
    EXPECT_TRUE(UiTextContains("neko", ""));
    EXPECT_TRUE(UiTextContains("", ""));
    EXPECT_TRUE(UiTextContains("neko", nullptr));
}

TEST(UiTextContains, PartialMatch) {
    EXPECT_TRUE(UiTextContains("dancing_cat", "cat"));
    EXPECT_TRUE(UiTextContains("dancing_cat", "ncing"));
    EXPECT_FALSE(UiTextContains("dancing_cat", "dog"));
    EXPECT_FALSE(UiTextContains("cat", "cats"));
}

TEST(UiTextContains, IgnoresAsciiCase) {
    EXPECT_TRUE(UiTextContains("NekoChan", "neko"));
    EXPECT_TRUE(UiTextContains("nekochan", "CHAN"));
}

TEST(UiTextContains, FullWidthEqualsHalfWidth) {
    EXPECT_TRUE(UiTextContains("ＡＢＣ１２３", "abc"));
    EXPECT_TRUE(UiTextContains("abc123", "１２"));
}

TEST(UiTextContains, KatakanaEqualsHiragana) {
    EXPECT_TRUE(UiTextContains("踊るネコ", "ねこ"));
    EXPECT_TRUE(UiTextContains("ねこ", "ネコ"));
    EXPECT_FALSE(UiTextContains("ねこ", "いぬ"));
}
