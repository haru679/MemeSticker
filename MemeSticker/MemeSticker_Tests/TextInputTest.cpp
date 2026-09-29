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

	HostApi MakeFakeApi() {
		g_fake = FakeHost();
		HostApi api = {};
		api.BeginTextInput = FakeBegin;
		api.EndTextInput = FakeEnd;
		api.IsTextInputActive = FakeIsActive;
		api.PollTextEvent = FakePoll;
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
	ti.Pump(&api, 1, fields, 1);

	EXPECT_EQ(a.text, std::string("hi"));   // Enter の後の文字は捨てる
	EXPECT_FALSE(a.focused);
	EXPECT_FALSE(g_fake.active);            // 欄が抜けたらホストの入力も終える
	EXPECT_EQ(a.TakeResult(), UiTextField::kCommitted);
}

TEST(UiTextInputTest, HostEndingCancelsField)
{
	HostApi api = MakeFakeApi();
	UiTextField a;
	a.text = "keep";
	UiTextField* fields[] = { &a };
	UiTextInput ti;

	a.Focus();
	g_fake.events = { Ch("x") };
	ti.Pump(&api, 1, fields, 1);
	EXPECT_EQ(a.text, std::string("keepx"));

	g_fake.active = false;                  // ホストが終わらせた（ホットキー等）
	ti.Pump(&api, 1, fields, 1);
	EXPECT_FALSE(a.focused);
	EXPECT_EQ(a.text, std::string("keep"));  // DLLの外で起きたことは取り消し
	EXPECT_EQ(a.TakeResult(), UiTextField::kCanceled);
}

TEST(UiTextInputTest, SwitchingFieldsCommitsPreviousAndKeepsSession)
{
	HostApi api = MakeFakeApi();
	UiTextField a, b;
	b.allowIme = false;
	UiTextField* fields[] = { &a, &b };
	UiTextInput ti;

	a.Focus();
	ti.Pump(&api, 1, fields, 2);
	EXPECT_EQ(g_fake.allowIme, 1);

	b.Focus();                              // 別の欄を押した（a はまだ focused のまま）
	ti.Pump(&api, 1, fields, 2);
	EXPECT_FALSE(a.focused);                // 前の欄は確定して外れる
	EXPECT_EQ(a.TakeResult(), UiTextField::kCommitted);
	EXPECT_TRUE(b.focused);
	EXPECT_TRUE(g_fake.active);             // 入力は切れずに続く
	EXPECT_EQ(g_fake.ends, 0);
	EXPECT_EQ(g_fake.allowIme, 0);          // 欄ごとのIME設定に切り替わる
}
