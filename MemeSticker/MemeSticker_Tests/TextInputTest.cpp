#include <gtest/gtest.h>
#include <string>
#include <vector>
#include "Utf8.h"
#include "TextInputCore.h"
#include "UiWidgets.h"

//============================================================
// TextInputCore（ホスト側の純粋な部分）
//============================================================

TEST(Utf8Test, Encode_ByLength)
{
	char b[8];
	EXPECT_EQ(Utf8Encode(0x41, b), 1);      EXPECT_STREQ(b, "A");
	EXPECT_EQ(Utf8Encode(0x3042, b), 3);    EXPECT_STREQ(b, "あ");
	EXPECT_EQ(Utf8Encode(0x1F600, b), 4);   // 絵文字（4バイト）
	EXPECT_EQ(Utf8Encode(0xD800, b), 0);    // サロゲート単体は文字ではない
	EXPECT_EQ(Utf8Encode(0x110000, b), 0);  // 範囲外
}

TEST(Utf8Test, NextPrevCountStepByCharacter)
{
	const std::string s = "aあb";                    // 1 + 3 + 1 バイト
	EXPECT_EQ(Utf8Count(s), 3);
	EXPECT_EQ(Utf8Next(s, 1), (size_t)4);            // 「あ」を丸ごと跨ぐ
	EXPECT_EQ(Utf8Prev(s, 4), (size_t)1);
	EXPECT_EQ(Utf8Next(s, s.size()), s.size());      // 末尾では止まる
	EXPECT_EQ(Utf8Prev(s, 0), (size_t)0);            // 先頭では止まる

	int len = 0;
	EXPECT_EQ(Utf8Decode("あ", len), 0x3042u); EXPECT_EQ(len, 3);
	EXPECT_EQ(Utf8Decode("\x80", len), 0u);  EXPECT_EQ(len, 1);   // 壊れた並びは1バイト進める
}

TEST(TextInputCoreTest, Utf16Combiner_JoinsSurrogatePair)
{
	Utf16Combiner c;
	uint32_t cp = 0;
	EXPECT_FALSE(c.Feed(0xD83D, cp));           // 前半は待つ
	EXPECT_TRUE(c.Feed(0xDE00, cp));
	EXPECT_EQ(cp, 0x1F600u);

	EXPECT_FALSE(c.Feed(0xDE00, cp));           // 前半の無い後半は捨てる
	EXPECT_FALSE(c.Feed(0xD83D, cp));
	EXPECT_TRUE(c.Feed(0x3042, cp));            // 後半が来なかった前半は捨て、次の文字は通す
	EXPECT_EQ(cp, 0x3042u);
}

TEST(TextInputCoreTest, Printable_RejectsControlChars)
{
	EXPECT_FALSE(TextIsPrintable(0x08));   // Backspace（編集キー側で拾う）
	EXPECT_FALSE(TextIsPrintable(0x0D));   // Enter
	EXPECT_FALSE(TextIsPrintable(0x16));   // Ctrl+V
	EXPECT_FALSE(TextIsPrintable(0x7F));
	EXPECT_TRUE(TextIsPrintable(' '));
	EXPECT_TRUE(TextIsPrintable(0x3042));
}

TEST(TextInputCoreTest, EditKeyFromVk_LettersNeedCtrl)
{
	EXPECT_EQ(TextEditKeyFromVk(0x08, false), MS_KEY_BACKSPACE);
	EXPECT_EQ(TextEditKeyFromVk(0x25, false), MS_KEY_LEFT);
	EXPECT_EQ(TextEditKeyFromVk('V', false), MS_KEY_NONE);   // Ctrl無しは文字として来る
	EXPECT_EQ(TextEditKeyFromVk('V', true), MS_KEY_V);
	EXPECT_EQ(TextEditKeyFromVk('Q', true), MS_KEY_NONE);    // 対象外の英字
}

TEST(TextInputCoreTest, Queue_KeepsOrderAndRejectsOverflow)
{
	TextEventQueue q;
	MsTextEvent e = {};
	for (int i = 0; i < TextEventQueue::kCapacity; ++i) { e.key = i; EXPECT_TRUE(q.Push(e)); }
	EXPECT_FALSE(q.Push(e));                                  // 溢れた分は捨てる
	MsTextEvent out = {};
	EXPECT_TRUE(q.Pop(out)); EXPECT_EQ(out.key, 0);           // 先に入れた順
	EXPECT_TRUE(q.Pop(out)); EXPECT_EQ(out.key, 1);
	q.Clear();
	EXPECT_FALSE(q.Pop(out));
}

//============================================================
// UiTextField（DLL側の欄）
//============================================================

namespace {
	MsTextEvent Ch(const char* utf8) {
		MsTextEvent e = {}; e.type = MS_TEXT_CHAR;
		size_t n = std::string(utf8).size();
		for (size_t i = 0; i < n && i < 7; ++i) e.utf8[i] = utf8[i];
		return e;
	}
	MsTextEvent Key(int key, int mods = 0) {
		MsTextEvent e = {}; e.type = MS_TEXT_KEY; e.key = key; e.mods = mods;
		return e;
	}
}

TEST(UiTextFieldTest, JapaneseInsertAndBackspaceByChar)
{
	UiTextField f;
	f.Focus();
	f.OnTextEvent(Ch("に"));
	f.OnTextEvent(Ch("ほ"));
	f.OnTextEvent(Ch("A"));
	EXPECT_EQ(f.text, std::string("にほA"));

	f.OnTextEvent(Key(MS_KEY_LEFT));        // A の前へ
	f.OnTextEvent(Key(MS_KEY_BACKSPACE));   // 「ほ」が丸ごと消える
	EXPECT_EQ(f.text, std::string("にA"));
	f.OnTextEvent(Key(MS_KEY_DELETE));      // A を消す
	EXPECT_EQ(f.text, std::string("に"));
}

TEST(UiTextFieldTest, MaxCharsCountsCharactersNotBytes)
{
	UiTextField f;
	f.maxChars = 3;
	f.Focus();
	f.InsertText("あいうえお");
	EXPECT_EQ(f.text, std::string("あいう"));   // バイト数ではなく字数で止まる
	EXPECT_EQ(Utf8Count(f.text), 3);
}

TEST(UiTextFieldTest, AcceptFilterAndOutOfBmpAreSkipped)
{
	UiTextField f;
	f.accept = UiAcceptNumber;
	f.Focus();
	f.InsertText("1a.５2");               // 英字と全角数字は飛ばす
	EXPECT_EQ(f.text, std::string("1.2"));

	UiTextField g;
	g.Focus();
	g.InsertText("A\xF0\x9F\x98\x80" "B");   // 絵文字（U+1F600）は描けないので飛ばす
	EXPECT_EQ(g.text, std::string("AB"));
}

TEST(UiTextFieldTest, EscRestoresAndEnterCommits)
{
	UiTextField f;
	f.text = "old";
	f.Focus();
	f.OnTextEvent(Ch("x"));
	f.OnTextEvent(Key(MS_KEY_ESCAPE));
	EXPECT_FALSE(f.focused);
	EXPECT_EQ(f.text, std::string("old"));               // フォーカス時の内容に戻る
	EXPECT_EQ(f.TakeResult(), UiTextField::kCanceled);
	EXPECT_EQ(f.TakeResult(), UiTextField::kNone);       // 結果は1回だけ

	f.Focus();
	f.OnTextEvent(Ch("x"));
	f.OnTextEvent(Key(MS_KEY_ENTER));
	EXPECT_EQ(f.text, std::string("oldx"));
	EXPECT_EQ(f.TakeResult(), UiTextField::kCommitted);
}

TEST(UiTextFieldTest, ClickOutsideCommits)
{
	UiTextField f;
	f.rect = RECT{ 0, 0, 100, 20 };
	f.Update(10, 10, true, true, false);    // 欄を押す → 入る
	EXPECT_TRUE(f.focused);
	f.OnTextEvent(Ch("a"));
	f.Update(10, 50, true, true, false);    // 外を押す → 確定して出る
	EXPECT_FALSE(f.focused);
	EXPECT_EQ(f.text, std::string("a"));
	EXPECT_EQ(f.TakeResult(), UiTextField::kCommitted);
}

//============================================================
// UiTextInput（欄とホストのつなぎ）。ホストの窓口を偽物で差す
//============================================================

namespace {
	struct FakeHost {
		bool active = false;
		int  begins = 0, ends = 0;
		int  allowIme = -1;
		std::vector<MsTextEvent> events;
		std::string clipboard;
		int wakeMs = -1;
		int redraws = 0;
	};
	FakeHost g_fake;

	void FakeBegin(void*, int, int, int, int, int ime) { g_fake.active = true; ++g_fake.begins; g_fake.allowIme = ime; }
	void FakeEnd(void*) { g_fake.active = false; ++g_fake.ends; g_fake.events.clear(); }
	int  FakeIsActive(void*, int) { return g_fake.active ? 1 : 0; }
	int  FakePoll(void*, MsTextEvent* out) {
		if (g_fake.events.empty()) return 0;
		*out = g_fake.events.front();
		g_fake.events.erase(g_fake.events.begin());
		return 1;
	}

	int  FakeGetClip(void*, char* out, int size) {
		const int n = (int)g_fake.clipboard.size() < size - 1 ? (int)g_fake.clipboard.size() : size - 1;
		for (int i = 0; i < n; ++i) out[i] = g_fake.clipboard[(size_t)i];
		out[n] = '\0';
		return n;
	}
	void FakeSetClip(void*, const char* s) { g_fake.clipboard = s; }
	int  FakeBlink(void*) { return 500; }
	void FakeWake(void*, int ms) { g_fake.wakeMs = ms; }
	void FakeRedraw(void*) { ++g_fake.redraws; }

	HostApi MakeFakeApi() {
		g_fake = FakeHost();
		static const MsTextApi text = {
			.size = sizeof(MsTextApi),
			.BeginTextInput = FakeBegin,
			.EndTextInput = FakeEnd,
			.IsTextInputActive = FakeIsActive,
			.PollTextEvent = FakePoll,
			.GetClipboardText = FakeGetClip,
			.SetClipboardText = FakeSetClip,
			.GetCaretBlinkMs = FakeBlink,
		};
		static const MsTimeApi time = {
			.size = sizeof(MsTimeApi),
			.RequestUpdateAfter = FakeWake,
			.RequestRedraw = FakeRedraw,
		};
		HostApi api = {};
		api.size = sizeof(HostApi);
		api.text = &text;
		api.time = &time;
		return api;
	}
}

TEST(UiTextInputTest, TypesIntoFocusedFieldAndEndsOnEnter)
{
	HostApi api = MakeFakeApi();
	UiTextField a;
	UiTextField* fields[] = { &a };
	UiTextInput ti;

	a.Focus();
	g_fake.events = { Ch("h"), Ch("i"), Key(MS_KEY_ENTER), Ch("z") };
	ti.Pump(&api, 1, fields, 1, 16.0);

	EXPECT_EQ(a.text, std::string("hi"));   // Enter の後の文字は捨てる
	EXPECT_FALSE(a.focused);
	EXPECT_FALSE(g_fake.active);            // 欄が抜けたらホストの入力も終える
	EXPECT_EQ(a.TakeResult(), UiTextField::kCommitted);
}

TEST(UiTextInputTest, HostEndingCommitsField)
{
	HostApi api = MakeFakeApi();
	UiTextField a;
	a.text = "keep";
	UiTextField* fields[] = { &a };
	UiTextInput ti;

	a.Focus();
	g_fake.events = { Ch("x") };
	ti.Pump(&api, 1, fields, 1, 16.0);
	EXPECT_EQ(a.text, std::string("keepx"));

	g_fake.active = false;                  // ホストが終わらせた（外を押した・ホットキー等）
	ti.Pump(&api, 1, fields, 1, 16.0);
	EXPECT_FALSE(a.focused);
	EXPECT_EQ(a.text, std::string("keepx")); // 取り消しは Esc だけ。打った内容は残る
	EXPECT_EQ(a.TakeResult(), UiTextField::kCommitted);
}

TEST(UiTextInputTest, SwitchingFieldsCommitsPreviousAndKeepsSession)
{
	HostApi api = MakeFakeApi();
	UiTextField a, b;
	b.allowIme = false;
	UiTextField* fields[] = { &a, &b };
	UiTextInput ti;

	a.Focus();
	ti.Pump(&api, 1, fields, 2, 16.0);
	EXPECT_EQ(g_fake.allowIme, 1);

	b.Focus();                              // 別の欄を押した（a はまだ focused のまま）
	ti.Pump(&api, 1, fields, 2, 16.0);
	EXPECT_FALSE(a.focused);                // 前の欄は確定して外れる
	EXPECT_EQ(a.TakeResult(), UiTextField::kCommitted);
	EXPECT_TRUE(b.focused);
	EXPECT_TRUE(g_fake.active);             // 入力は切れずに続く
	EXPECT_EQ(g_fake.ends, 0);
	EXPECT_EQ(g_fake.allowIme, 0);          // 欄ごとのIME設定に切り替わる
}

TEST(UiTextInputTest, CopyCutPasteThroughHost)
{
	HostApi api = MakeFakeApi();
	UiTextField a;
	a.text = "hello";
	UiTextField* fields[] = { &a };
	UiTextInput ti;

	a.Focus();
	g_fake.events = { Key(MS_KEY_A, MS_MOD_CTRL), Key(MS_KEY_X, MS_MOD_CTRL) };
	ti.Pump(&api, 1, fields, 1, 16.0);
	EXPECT_EQ(g_fake.clipboard, std::string("hello"));   // 切り取りはクリップボードへ
	EXPECT_EQ(a.text, std::string(""));

	g_fake.clipboard = "a\r\nb";                          // 複数行は1行にして貼る
	g_fake.events = { Key(MS_KEY_V, MS_MOD_CTRL) };
	ti.Pump(&api, 1, fields, 1, 16.0);
	EXPECT_EQ(a.text, std::string("a b"));
}

TEST(UiTextInputTest, CaretBlinksAndStaysOnWhileTyping)
{
	HostApi api = MakeFakeApi();                            // 点滅の半周期 500ms
	UiTextField a;
	UiTextField* fields[] = { &a };
	UiTextInput ti;

	a.Focus();
	ti.Pump(&api, 1, fields, 1, 100.0);
	EXPECT_TRUE(a.caretVisible);
	ti.Pump(&api, 1, fields, 1, 450.0);                    // 550ms：消える
	EXPECT_FALSE(a.caretVisible);
	g_fake.events = { Ch("x") };                            // 打った直後は点灯に戻る
	ti.Pump(&api, 1, fields, 1, 10.0);
	EXPECT_TRUE(a.caretVisible);
}

//============================================================
// 選択・元に戻す（UiTextField）
//============================================================

TEST(UiTextFieldTest, ShiftArrowSelectsAndTypingReplaces)
{
	UiTextField f;
	f.text = "abcd";
	f.Focus();                                          // キャレットは末尾
	f.OnTextEvent(Key(MS_KEY_LEFT, MS_MOD_SHIFT));
	f.OnTextEvent(Key(MS_KEY_LEFT, MS_MOD_SHIFT));
	EXPECT_EQ(f.SelectedText(), std::string("cd"));
	f.OnTextEvent(Ch("X"));                            // 選択を置き換える
	EXPECT_EQ(f.text, std::string("abX"));
	EXPECT_FALSE(f.HasSelection());
}

TEST(UiTextFieldTest, ArrowWithoutShiftCollapsesSelection)
{
	UiTextField f;
	f.text = "abcd";
	f.Focus();
	f.OnTextEvent(Key(MS_KEY_A, MS_MOD_CTRL));         // 全選択
	f.OnTextEvent(Key(MS_KEY_LEFT));                   // 選択の先頭へ畳む
	EXPECT_FALSE(f.HasSelection());
	EXPECT_EQ(f.caret, (size_t)0);
}

TEST(UiTextFieldTest, BackspaceDeletesSelection)
{
	UiTextField f;
	f.text = "abcd";
	f.Focus();
	f.OnTextEvent(Key(MS_KEY_HOME, MS_MOD_SHIFT));     // 末尾から先頭まで選択
	f.OnTextEvent(Key(MS_KEY_BACKSPACE));
	EXPECT_EQ(f.text, std::string(""));
}

TEST(UiTextFieldTest, RejectedCharDoesNotEraseSelection)
{
	UiTextField f;
	f.accept = UiAcceptNumber;
	f.text = "12";
	f.Focus();
	f.SelectAll();
	f.OnTextEvent(Ch("a"));                            // 受け付けない文字では選択を消さない
	EXPECT_EQ(f.text, std::string("12"));
}

TEST(UiTextFieldTest, UndoRedoMergesTyping)
{
	UiTextField f;
	f.Focus();
	f.OnTextEvent(Ch("a")); f.OnTextEvent(Ch("b")); f.OnTextEvent(Ch("c"));   // 1段にまとまる
	f.OnTextEvent(Key(MS_KEY_BACKSPACE));                                      // 別の段
	EXPECT_EQ(f.text, std::string("ab"));

	f.OnTextEvent(Key(MS_KEY_Z, MS_MOD_CTRL));
	EXPECT_EQ(f.text, std::string("abc"));
	f.OnTextEvent(Key(MS_KEY_Z, MS_MOD_CTRL));
	EXPECT_EQ(f.text, std::string(""));
	EXPECT_FALSE(f.Undo());                                                     // これ以上戻れない

	f.OnTextEvent(Key(MS_KEY_Y, MS_MOD_CTRL));
	EXPECT_EQ(f.text, std::string("abc"));
	f.OnTextEvent(Key(MS_KEY_Z, MS_MOD_CTRL | MS_MOD_SHIFT));                  // Ctrl+Shift+Z もやり直し
	EXPECT_EQ(f.text, std::string("ab"));
}

TEST(UiTextFieldTest, EditAfterUndoDropsRedo)
{
	UiTextField f;
	f.Focus();
	f.OnTextEvent(Ch("a"));
	f.OnTextEvent(Key(MS_KEY_LEFT)); f.OnTextEvent(Key(MS_KEY_RIGHT));        // 移動でまとまりを区切る
	f.OnTextEvent(Ch("b"));
	f.Undo();
	EXPECT_EQ(f.text, std::string("a"));
	f.OnTextEvent(Ch("c"));
	EXPECT_FALSE(f.Redo());                                                     // 新しく打ったらやり直しは消える
	EXPECT_EQ(f.text, std::string("ac"));
}

TEST(UiTextFieldTest, HistoryIsBounded)
{
	UiTextField f;
	f.Focus();
	for (int i = 0; i < 100; ++i) {                    // 1文字ずつ区切って100段積む
		f.OnTextEvent(Ch("a"));
		f.OnTextEvent(Key(MS_KEY_END));
		f.OnTextEvent(Key(MS_KEY_HOME)); f.OnTextEvent(Key(MS_KEY_END));
	}
	int undos = 0;
	while (f.Undo()) ++undos;
	EXPECT_LT(undos, 100);                             // 上限で古いものから捨てている
	EXPECT_FALSE(f.text.empty());
}

TEST(UiTextFieldTest, DoubleClickSelectsAll)
{
	UiTextField f;
	f.rect = RECT{ 0, 0, 100, 20 };
	f.text = "abc";
	f.Update(10, 10, true, true, false);               // 1回目：フォーカス
	f.Update(10, 10, false, false, true);
	f.Tick(100.0);
	f.Update(10, 10, true, true, false);               // 2回目：500ms以内
	EXPECT_TRUE(f.HasSelection());
	EXPECT_EQ(f.SelectedText(), std::string("abc"));
}

TEST(UiTextFieldTest, ControlCharsAreDroppedAndNewlinesBecomeSpace)
{
	UiTextField f;
	f.Focus();
	f.InsertText("a\tb\x01" "c\n\nd");   // \x01 の直後で区切る（c が16進として食われないように）
	EXPECT_EQ(f.text, std::string("a bc d"));          // 連続した改行は空白1つ
}

TEST(UiTextInputTest, RequestsWakeForBlinkAndRedrawOnChange)
{
	HostApi api = MakeFakeApi();                            // 点滅の半周期 500ms
	UiTextField a;
	UiTextField* fields[] = { &a };
	UiTextInput ti;

	a.Focus();
	ti.Pump(&api, 1, fields, 1, 100.0);
	EXPECT_EQ(g_fake.wakeMs, 400);                          // 次に消える時刻に起こしてもらう

	const int before = g_fake.redraws;
	g_fake.events = { Ch("x") };
	ti.Pump(&api, 1, fields, 1, 10.0);
	EXPECT_GT(g_fake.redraws, before);                      // 変わったら描き直しを頼む（段階2向け）
	EXPECT_EQ(g_fake.wakeMs, 500);                          // 打った直後から数え直す
}
