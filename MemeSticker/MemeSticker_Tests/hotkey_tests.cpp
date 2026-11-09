#include "gtest/gtest.h"
#include "HotkeyManager.h"
#include <set>

// --- キー文字列の変換 -------------------------------------------------
// 設定ファイルには "Ctrl+Alt+Q" のような文字列で書き、読み込み時に
// 1度だけコードへ直す。UI にもこの文字列をそのまま出す。

TEST(Hotkey, ParseAndFormatRoundTrip) {
    for (const char* s : { "Ctrl+Alt+Q", "Ctrl+Alt+Shift+H", "F5", "Alt+Space", "Ctrl+Left" }) {
        const HotkeyCombo a = HotkeyParse(s);
        EXPECT_EQ(HotkeyToString(a), s);
        EXPECT_EQ(HotkeyParse(HotkeyToString(a)), a);
    }
}

// 大文字小文字・空白・修飾キーの順序が違っても同じものとして扱う
TEST(Hotkey, ParseIsTolerant) {
    const HotkeyCombo base = HotkeyParse("Ctrl+Alt+Q");
    EXPECT_EQ(HotkeyParse("ctrl+alt+q"), base);
    EXPECT_EQ(HotkeyParse("Ctrl + Alt + Q"), base);
    EXPECT_EQ(HotkeyParse("Alt+Ctrl+Q"), base);
    EXPECT_EQ(HotkeyParse("CONTROL+Alt+Q"), base);
}

// 空文字は「割り当て無し」。設定で割り当てを消した状態を表す。
TEST(Hotkey, EmptyMeansUnassigned) {
    EXPECT_FALSE(HotkeyParse("").IsAssigned());
    EXPECT_EQ(HotkeyToString(HotkeyCombo{}), "");
}

// 修飾キーだけ、読めない名前は割り当てとみなさない（設定の書き間違いで落とさない）
TEST(Hotkey, InvalidIsUnassigned) {
    EXPECT_FALSE(HotkeyParse("Ctrl+Alt").IsAssigned());
    EXPECT_FALSE(HotkeyParse("Ctrl+Nonsense").IsAssigned());
}

// --- 記号キー ---------------------------------------------------------
// 刻印は配列（日本語/英語）で変わるので、設定には物理キーの名前で書く。
// UIに出す時だけ今の配列での文字に直すので、設定を持ち歩いても壊れない。

TEST(Hotkey, SymbolKeysRoundTrip) {
    for (const char* s : { "Ctrl+Alt+OEM1", "Ctrl+OEMPlus", "Alt+OEMComma",
                           "OEM102", "Ctrl+Shift+OEM7", "Alt+OEM3" }) {
        const HotkeyCombo a = HotkeyParse(s);
        EXPECT_TRUE(a.IsAssigned());
        EXPECT_EQ(HotkeyToString(a), s);
    }
}

// 似た名前を取り違えない（前方一致で誤認しないこと）
TEST(Hotkey, SymbolNamesAreDistinct) {
    EXPECT_NE(HotkeyParse("OEM1").vk, HotkeyParse("OEMPlus").vk);
    EXPECT_NE(HotkeyParse("OEM1").vk, HotkeyParse("OEM102").vk);
    EXPECT_EQ(HotkeyParse("OEM102").vk, 0xE2);
}

// "!" は独立したキーではなく Shift+1 の結果なので、設定では Shift+1 と書く。
// キーボードから来るのは常に「1のキー」のコードで、修飾キーの有無で区別する。
TEST(Hotkey, ShiftedDigitIsNotASeparateKey) {
    const HotkeyCombo s1 = HotkeyParse("Shift+1");
    EXPECT_EQ(s1.vk, '1');
    EXPECT_TRUE(s1.mods & kHotkeyModShift);
    EXPECT_EQ(HotkeyToString(s1), "Shift+1");
    EXPECT_FALSE(HotkeyParse("!").IsAssigned());
}

// --- 一覧の管理と判定 -------------------------------------------------

namespace {
    HotkeyEntry MakeEntry(int owner, const char* id, const char* key,
        bool whileStopped = false) {
        HotkeyEntry e;
        e.owner = owner;
        e.id = id;
        e.name = id;
        e.defaultCombo = HotkeyParse(key);
        e.combo = e.defaultCombo;
        e.whileStopped = whileStopped;
        return e;
    }
}

// 発動は積まれ、取り出すと空になる（フックが積み、メインループが処理する）
TEST(HotkeyManager, FiresAndTakes) {
    HotkeyManager m;
    m.Add(MakeEntry(1, "quit", "Ctrl+Alt+Q"));
    const std::set<int> running{ 1 };
    auto isRunning = [&](int o) { return running.count(o) > 0; };

    const HotkeyCombo q = HotkeyParse("Ctrl+Alt+Q");
    EXPECT_TRUE(m.OnKeyDown(q.mods, q.vk, isRunning));

    const auto fired = m.TakeFired();
    ASSERT_EQ(fired.size(), 1u);
    EXPECT_EQ(fired[0].owner, 1);
    EXPECT_EQ(fired[0].id, "quit");
    EXPECT_TRUE(m.TakeFired().empty());
}

// 停止中のプラグインのキーは奪わない。
// 押しても何も起きないのに他アプリでも使えない、という状態を作らないため。
TEST(HotkeyManager, DoesNotStealWhileStopped) {
    HotkeyManager m;
    m.Add(MakeEntry(5, "show", "Ctrl+Alt+1"));
    auto stopped = [](int) { return false; };

    const HotkeyCombo k = HotkeyParse("Ctrl+Alt+1");
    EXPECT_FALSE(m.OnKeyDown(k.mods, k.vk, stopped));
    EXPECT_TRUE(m.TakeFired().empty());
}

// 起動用のホットキーが欲しい場合だけ、停止中でも受け取れる
TEST(HotkeyManager, WhileStoppedReceivesWhenStopped) {
    HotkeyManager m;
    m.Add(MakeEntry(6, "wake", "Ctrl+Alt+2", true));
    auto stopped = [](int) { return false; };

    const HotkeyCombo k = HotkeyParse("Ctrl+Alt+2");
    EXPECT_TRUE(m.OnKeyDown(k.mods, k.vk, stopped));
    EXPECT_EQ(m.TakeFired().size(), 1u);
}

// 該当しないキーは消費しない（通常の入力を邪魔しない）
TEST(HotkeyManager, PassesThroughUnrelatedKeys) {
    HotkeyManager m;
    m.Add(MakeEntry(1, "quit", "Ctrl+Alt+Q"));
    auto running = [](int) { return true; };

    const HotkeyCombo other = HotkeyParse("Ctrl+Alt+Z");
    EXPECT_FALSE(m.OnKeyDown(other.mods, other.vk, running));

    const HotkeyCombo sameKeyDifferentMods = HotkeyParse("Ctrl+Q");
    EXPECT_FALSE(m.OnKeyDown(sameKeyDifferentMods.mods, sameKeyDifferentMods.vk, running));
}

// 同じ組み合わせを使っている項目があれば衝突として扱う（UIの警告に使う）
TEST(HotkeyManager, DetectsConflict) {
    HotkeyManager m;
    m.Add(MakeEntry(1, "quit", "Ctrl+Alt+Q"));
    m.Add(MakeEntry(1, "launcher", "Ctrl+Alt+L"));
    EXPECT_FALSE(m.IsConflicting(1, "quit"));

    m.SetCombo(1, "launcher", HotkeyParse("Ctrl+Alt+Q"));
    EXPECT_TRUE(m.IsConflicting(1, "quit"));
    EXPECT_TRUE(m.IsConflicting(1, "launcher"));
}

// 割り当てを消せば衝突しない（無効同士は衝突と見なさない）
TEST(HotkeyManager, UnassignedDoesNotConflict) {
    HotkeyManager m;
    m.Add(MakeEntry(1, "a", "Ctrl+Alt+Q"));
    m.Add(MakeEntry(1, "b", "Ctrl+Alt+Q"));
    m.SetCombo(1, "b", HotkeyCombo{});
    EXPECT_FALSE(m.IsConflicting(1, "a"));
}

// 既定に戻せる（設定を消した時の挙動）
TEST(HotkeyManager, ResetsToDefault) {
    HotkeyManager m;
    m.Add(MakeEntry(1, "launcher", "Ctrl+Alt+L"));
    m.SetCombo(1, "launcher", HotkeyParse("F9"));
    m.ResetCombo(1, "launcher");
    EXPECT_EQ(HotkeyToString(m.Entries()[0].combo), "Ctrl+Alt+L");
}

// アンロードしたプラグインのホットキーは残さない
TEST(HotkeyManager, RemoveByOwner) {
    HotkeyManager m;
    m.Add(MakeEntry(1, "quit", "Ctrl+Alt+Q"));
    m.Add(MakeEntry(5, "show", "Ctrl+Alt+1"));
    m.RemoveByOwner(5);

    auto running = [](int) { return true; };
    const HotkeyCombo k = HotkeyParse("Ctrl+Alt+1");
    EXPECT_FALSE(m.OnKeyDown(k.mods, k.vk, running));
    EXPECT_EQ(m.Entries().size(), 1u);
}

// 同じ owner と id で追加したら上書きする（再読み込みで重複させない）
TEST(HotkeyManager, AddReplacesSameId) {
    HotkeyManager m;
    m.Add(MakeEntry(1, "quit", "Ctrl+Alt+Q"));
    m.Add(MakeEntry(1, "quit", "F12"));
    EXPECT_EQ(m.Entries().size(), 1u);
    EXPECT_EQ(HotkeyToString(m.Entries()[0].combo), "F12");
}

// --- 設定の保存（既定と変更差分を分けて持つ）---------------------------
// hotkey.json は作者の既定で、触らない。変更したぶんだけ config に置く。
// これにより「割り当てを消す」と「既定に戻す」を区別でき、DLLを更新しても
// ユーザーの設定が残る。

TEST(HotkeyManager, SetAndResetDistinguishesEmptyFromDefault) {
    HotkeyManager m;
    m.Add(MakeEntry(1, "quit", "Ctrl+Alt+Q"));

    // 割り当てを消す（既定に戻したのではない）
    m.SetCombo(1, "quit", HotkeyCombo{});
    EXPECT_FALSE(m.Entries()[0].combo.IsAssigned());
    EXPECT_TRUE(m.Entries()[0].defaultCombo.IsAssigned());   // 既定は残っている

    // 既定に戻す
    m.ResetCombo(1, "quit");
    EXPECT_EQ(HotkeyToString(m.Entries()[0].combo), "Ctrl+Alt+Q");
}

// 消した割り当ては発動しない（消費もしない＝他アプリへ流れる）
TEST(HotkeyManager, ClearedComboDoesNotFire) {
    HotkeyManager m;
    m.Add(MakeEntry(1, "quit", "Ctrl+Alt+Q"));
    const HotkeyCombo q = HotkeyParse("Ctrl+Alt+Q");

    m.SetCombo(1, "quit", HotkeyCombo{});
    auto running = [](int) { return true; };
    EXPECT_FALSE(m.OnKeyDown(q.mods, q.vk, running));
}

// --- 同じキーの重なり ---------------------------------------------------

namespace {
    // 指定した owner / id / キー / exclusive で1件足す
    HotkeyEntry MakePtEntry(int owner, const char* id, const char* key,
        bool exclusive = false, const char* name = nullptr) {
        HotkeyEntry e;
        e.owner = owner;
        e.id = id;
        e.name = name ? name : id;
        e.defaultCombo = HotkeyParse(key);
        e.combo = e.defaultCombo;
        e.exclusive = exclusive;
        return e;
    }
    const auto kPtAllRunning = [](int) { return true; };
}

// 既定は流す。同じキーを持つ項目が全部発動する（重ねるのはユーザーの自由）。
TEST(HotkeyExclusive, SharedKeyFiresAll) {
    HotkeyManager m;
    m.Add(MakePtEntry(2, "a", "Ctrl+Alt+1"));
    m.Add(MakePtEntry(3, "b", "Ctrl+Alt+1"));

    const HotkeyCombo c = HotkeyParse("Ctrl+Alt+1");
    EXPECT_TRUE(m.OnKeyDown(c.mods, c.vk, kPtAllRunning));
    EXPECT_EQ(m.TakeFired().size(), 2u);
}

// exclusive を立てた項目に当たったら、そこから後ろへは流れない
TEST(HotkeyExclusive, ExclusiveStopsLaterEntries) {
    HotkeyManager m;
    m.Add(MakePtEntry(2, "a", "Ctrl+Alt+1", true));
    m.Add(MakePtEntry(3, "b", "Ctrl+Alt+1"));

    const HotkeyCombo c = HotkeyParse("Ctrl+Alt+1");
    EXPECT_TRUE(m.OnKeyDown(c.mods, c.vk, kPtAllRunning));
    const auto fired = m.TakeFired();
    ASSERT_EQ(fired.size(), 1u);
    EXPECT_EQ(fired[0].owner, 2);
}

// 止める項目が後ろにあっても、前のものは既に発動している
TEST(HotkeyExclusive, ExclusiveDoesNotStopEarlierEntries) {
    HotkeyManager m;
    m.Add(MakePtEntry(2, "a", "Ctrl+Alt+1"));
    m.Add(MakePtEntry(3, "b", "Ctrl+Alt+1", true));

    const HotkeyCombo c = HotkeyParse("Ctrl+Alt+1");
    m.OnKeyDown(c.mods, c.vk, kPtAllRunning);
    EXPECT_EQ(m.TakeFired().size(), 2u);
}

// 基盤は一覧の先頭にいるので、後から入ったDLLに止められない（逃げ道の担保）
TEST(HotkeyExclusive, HostIsNeverBlockedByPlugin) {
    HotkeyManager m;
    m.Add(MakePtEntry(1, "quit", "Ctrl+Alt+Q"));          // 基盤
    m.Add(MakePtEntry(5, "shoot", "Ctrl+Alt+Q", true));  // 後から入ったDLL

    const HotkeyCombo c = HotkeyParse("Ctrl+Alt+Q");
    m.OnKeyDown(c.mods, c.vk, kPtAllRunning);
    const auto fired = m.TakeFired();
    ASSERT_GE(fired.size(), 1u);
    EXPECT_EQ(fired[0].owner, 1);

    EXPECT_FALSE(m.Conflict(1, "quit").blocked);
}

// 停止中は既定で奪わない。止める項目が停止中なら、後ろへ流れる。
TEST(HotkeyExclusive, StoppedExclusiveDoesNotStop) {
    HotkeyManager m;
    m.Add(MakePtEntry(2, "a", "Ctrl+Alt+1", true));
    m.Add(MakePtEntry(3, "b", "Ctrl+Alt+1"));

    const HotkeyCombo c = HotkeyParse("Ctrl+Alt+1");
    m.OnKeyDown(c.mods, c.vk, [](int owner) { return owner != 2; });
    const auto fired = m.TakeFired();
    ASSERT_EQ(fired.size(), 1u);
    EXPECT_EQ(fired[0].owner, 3);
}

// --- 表示用の情報 -------------------------------------------------------

// 重なっているだけなら異常ではない。区別を付けるための shared だけが立つ。
TEST(HotkeyConflict, SharedOnlyWhenNeitherIsExclusive) {
    HotkeyManager m;
    m.Add(MakePtEntry(2, "a", "Ctrl+Alt+1"));
    m.Add(MakePtEntry(3, "b", "Ctrl+Alt+1"));

    const auto r = m.Conflict(2, "a");
    EXPECT_TRUE(r.shared);
    EXPECT_FALSE(r.blocking);
    EXPECT_FALSE(r.blocked);
}

// 止める側と、止められて発動しない側を区別する
TEST(HotkeyConflict, IdentifiesBlockerAndBlocked) {
    HotkeyManager m;
    m.Add(MakePtEntry(2, "a", "Ctrl+Alt+1", true, "撃つ"));
    m.Add(MakePtEntry(3, "b", "Ctrl+Alt+1"));

    const auto blocker = m.Conflict(2, "a");
    EXPECT_TRUE(blocker.blocking);
    EXPECT_FALSE(blocker.blocked);

    const auto victim = m.Conflict(3, "b");
    EXPECT_TRUE(victim.blocked);
    EXPECT_EQ(victim.blockedBy, "撃つ");
}

// 重なっていなければ、exclusive を立てても止める側にはならない
TEST(HotkeyConflict, LoneExclusiveIsNotBlocking) {
    HotkeyManager m;
    m.Add(MakePtEntry(2, "a", "Ctrl+Alt+1", true));

    const auto r = m.Conflict(2, "a");
    EXPECT_FALSE(r.shared);
    EXPECT_FALSE(r.blocking);
}

// 割り当てが無い項目は何とも重ならない
TEST(HotkeyConflict, UnassignedNeverConflicts) {
    HotkeyManager m;
    m.Add(MakePtEntry(2, "a", ""));
    m.Add(MakePtEntry(3, "b", ""));

    EXPECT_FALSE(m.Conflict(2, "a").shared);
    EXPECT_FALSE(m.IsConflicting(2, "a"));
}

// アンロードで持ち主ぶんが消えれば、重なりも解消する
TEST(HotkeyConflict, ClearsAfterOwnerRemoved) {
    HotkeyManager m;
    m.Add(MakePtEntry(2, "a", "Ctrl+Alt+1"));
    m.Add(MakePtEntry(3, "b", "Ctrl+Alt+1"));
    ASSERT_TRUE(m.Conflict(2, "a").shared);

    m.RemoveByOwner(3);
    EXPECT_FALSE(m.Conflict(2, "a").shared);
}

//------------------------------------------------------------
// 開発用のホットキー（"debug": true）
//------------------------------------------------------------
static const char* kDebugHotkeyJson = R"({
  "hotkeys": [
    { "id": "normal", "name": "普通",   "key": "Ctrl+Alt+F8" },
    { "id": "dbg",    "name": "開発用", "key": "Ctrl+Alt+F9", "debug": true }
  ]
})";

TEST(HotkeyDebug, SkippedOutsideDevMode) {
	HotkeyManager m;
	EXPECT_EQ(m.LoadFromText(kDebugHotkeyJson, 2), 1);
	ASSERT_EQ(m.Entries().size(), 1u);
	EXPECT_EQ(m.Entries()[0].id, "normal");
}

TEST(HotkeyDebug, LoadedInDevMode) {
	HotkeyManager m;
	m.SetDevMode(true);
	EXPECT_EQ(m.LoadFromText(kDebugHotkeyJson, 2), 2);
	ASSERT_EQ(m.Entries().size(), 2u);
	EXPECT_FALSE(m.Entries()[0].debug);
	EXPECT_TRUE(m.Entries()[1].debug);
}

TEST(HotkeyDebug, SkippedKeyDoesNotFireOrConsume) {
	HotkeyManager m;
	m.LoadFromText(kDebugHotkeyJson, 2);
	const HotkeyCombo c = HotkeyParse("Ctrl+Alt+F9");
	// 読み込まれていないので、押しても発動せず、キーも他のアプリへ流れる
	EXPECT_FALSE(m.OnKeyDown(c.mods, c.vk, [](int) { return true; }));
	EXPECT_TRUE(m.TakeFired().empty());
}

// --- 説明（desc）---------------------------------------------------------
// キー設定の詳細欄に出す。省略できる（無ければ空）

TEST(HotkeyDesc, ReadsDescription) {
    HotkeyManager m;
    m.LoadFromText(R"({ "hotkeys": [
        { "id": "a", "name": "端末", "key": "Ctrl+Alt+T", "desc": "端末を開く／閉じる" },
        { "id": "b", "name": "お店", "key": "Ctrl+Alt+M" } ] })", 2);
    ASSERT_EQ(m.Entries().size(), 2u);
    EXPECT_EQ(m.Entries()[0].desc, "端末を開く／閉じる");
    EXPECT_TRUE(m.Entries()[1].desc.empty());
}

// --- 実行中に足すホットキー（AddDynamic / RemoveDynamic）-------------------

// 足すと一覧に並び、押せば発動する
TEST(HotkeyDynamic, AddedEntryFires) {
    HotkeyManager m;
    EXPECT_TRUE(m.AddDynamic(MakeEntry(3, "preset.1", "Ctrl+Alt+1")));
    auto isRunning = [](int) { return true; };
    const HotkeyCombo k = HotkeyParse("Ctrl+Alt+1");
    EXPECT_TRUE(m.OnKeyDown(k.mods, k.vk, isRunning));
    const auto fired = m.TakeFired();
    ASSERT_EQ(fired.size(), 1u);
    EXPECT_EQ(fired[0].id, "preset.1");
}

// 足し直すと名前は入れ替わり、ユーザーが付けたキーは残る
TEST(HotkeyDynamic, ReAddKeepsUserCombo) {
    HotkeyManager m;
    m.AddDynamic(MakeEntry(3, "preset.1", ""));
    m.SetCombo(3, "preset.1", HotkeyParse("Ctrl+Alt+5"));
    HotkeyEntry renamed = MakeEntry(3, "preset.1", "");
    renamed.name = "仕事";
    EXPECT_TRUE(m.AddDynamic(renamed));
    ASSERT_EQ(m.Entries().size(), 1u);
    EXPECT_EQ(m.Entries()[0].name, "仕事");
    EXPECT_EQ(m.Entries()[0].combo, HotkeyParse("Ctrl+Alt+5"));
}

// hotkey.json の項目と同じ id は足せず、消すこともできない
TEST(HotkeyDynamic, CannotTouchStaticEntries) {
    HotkeyManager m;
    m.Add(MakeEntry(3, "panel", "Ctrl+Alt+D"));
    EXPECT_FALSE(m.AddDynamic(MakeEntry(3, "panel", "Ctrl+Alt+X")));
    EXPECT_FALSE(m.RemoveDynamic(3, "panel"));
    EXPECT_EQ(m.Entries()[0].combo, HotkeyParse("Ctrl+Alt+D"));
}

// 読んだ差分は、後から足された項目にも当たる（DLL は OnInit で足すので、読むのが先になる）
TEST(HotkeyDynamic, OverrideAppliesWhenAddedLater) {
    HotkeyManager m;
    m.ApplyOverridesText(R"({ "hotkeys": [ { "id": "preset.2", "key": "Ctrl+Alt+2" } ] })", 3);
    m.AddDynamic(MakeEntry(3, "preset.2", ""));
    EXPECT_EQ(m.Entries()[0].combo, HotkeyParse("Ctrl+Alt+2"));
}

// 消しても付けたキーは覚えていて、書き出しにも残る。足し直すと戻る
TEST(HotkeyDynamic, RemovedComboIsKeptAndRestored) {
    HotkeyManager m;
    m.AddDynamic(MakeEntry(3, "preset.1", ""));
    m.SetCombo(3, "preset.1", HotkeyParse("Ctrl+Alt+7"));
    EXPECT_TRUE(m.RemoveDynamic(3, "preset.1"));
    EXPECT_TRUE(m.Entries().empty());
    EXPECT_NE(m.OverridesText(3).find("preset.1"), std::string::npos);
    m.AddDynamic(MakeEntry(3, "preset.1", ""));
    EXPECT_EQ(m.Entries()[0].combo, HotkeyParse("Ctrl+Alt+7"));
}

// 既定に戻した項目は書き出さない。差分が無ければ空
TEST(HotkeyDynamic, DefaultIsNotWritten) {
    HotkeyManager m;
    m.AddDynamic(MakeEntry(3, "preset.1", "Ctrl+Alt+1"));
    EXPECT_TRUE(m.OverridesText(3).empty());
    m.SetCombo(3, "preset.1", HotkeyParse(""));
    EXPECT_FALSE(m.OverridesText(3).empty());   // 割り当てを消したのも差分
    m.ResetCombo(3, "preset.1");
    EXPECT_TRUE(m.OverridesText(3).empty());
}

// 足した項目は、同じ持ち主の最後に入る（持ち主の順を崩さない＝後のDLLは前を止められない）
TEST(HotkeyDynamic, InsertedAfterSameOwner) {
    HotkeyManager m;
    m.Add(MakeEntry(1, "quit", "Ctrl+Alt+Q"));
    m.Add(MakeEntry(3, "panel", "Ctrl+Alt+D"));
    m.Add(MakeEntry(5, "shoot", "Ctrl+Alt+K"));
    m.AddDynamic(MakeEntry(3, "preset.1", ""));
    ASSERT_EQ(m.Entries().size(), 4u);
    EXPECT_EQ(m.Entries()[2].id, "preset.1");
    EXPECT_EQ(m.Entries()[3].owner, 5);
}

// hotkey.json の読み直しは、実行中に足した項目を消さない
TEST(HotkeyDynamic, StaticReloadKeepsDynamic) {
    HotkeyManager m;
    m.Add(MakeEntry(3, "panel", "Ctrl+Alt+D"));
    m.AddDynamic(MakeEntry(3, "preset.1", ""));
    m.RemoveStaticByOwner(3);
    ASSERT_EQ(m.Entries().size(), 1u);
    EXPECT_EQ(m.Entries()[0].id, "preset.1");
}
