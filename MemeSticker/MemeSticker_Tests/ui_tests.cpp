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