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
