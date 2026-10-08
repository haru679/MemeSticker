#include "gtest/gtest.h"
#include "AutoStartRules.h"

// --- 登録するコマンド -------------------------------------------------

// 空白を含むパスでも切れないよう、引用符で囲んで引数を付ける
TEST(AutoStartRules, CommandQuotesPathAndAddsArg) {
    EXPECT_EQ(AutoStartRules::Command(L"C:\\Program Files\\Meme\\MemeSticker.exe"),
              std::wstring(L"\"C:\\Program Files\\Meme\\MemeSticker.exe\" --autostart"));
}

TEST(AutoStartRules, ExeOfReadsQuotedAndBare) {
    EXPECT_EQ(AutoStartRules::ExeOf(L"\"C:\\a b\\x.exe\" --autostart"), std::wstring(L"C:\\a b\\x.exe"));
    EXPECT_EQ(AutoStartRules::ExeOf(L"C:\\a\\x.exe --autostart"), std::wstring(L"C:\\a\\x.exe"));
    EXPECT_EQ(AutoStartRules::ExeOf(L""), std::wstring());
}

// 自分で書いたコマンドは、自分を指していると読める
TEST(AutoStartRules, CommandRoundTrips) {
    const std::wstring exe = L"D:\\work\\x64\\Release\\MemeSticker.exe";
    EXPECT_TRUE(AutoStartRules::PointsTo(AutoStartRules::Command(exe), exe));
}

// パスの大文字小文字は区別しない（Windows のパス）
TEST(AutoStartRules, PointsToIgnoresCase) {
    EXPECT_TRUE(AutoStartRules::PointsTo(L"\"C:\\WORK\\MemeSticker.exe\" --autostart", L"c:\\work\\memesticker.exe"));
}

// 別の場所の exe（Debug と Release など）は自分ではない
TEST(AutoStartRules, OtherBuildIsNotThis) {
    EXPECT_FALSE(AutoStartRules::PointsTo(L"\"D:\\w\\x64\\Debug\\MemeSticker.exe\" --autostart",
                                          L"D:\\w\\x64\\Release\\MemeSticker.exe"));
    EXPECT_FALSE(AutoStartRules::PointsTo(L"", L"D:\\w\\MemeSticker.exe"));
}

// --- タスクマネージャーでの無効 ---------------------------------------

TEST(AutoStartRules, ApprovedOddByteMeansDisabled) {
    const unsigned char enabled[12] = { 0x02 };
    const unsigned char disabled[12] = { 0x03 };
    EXPECT_FALSE(AutoStartRules::DisabledByUser(enabled, sizeof(enabled)));
    EXPECT_TRUE(AutoStartRules::DisabledByUser(disabled, sizeof(disabled)));
    EXPECT_FALSE(AutoStartRules::DisabledByUser(nullptr, 0));   // 値が無い＝有効
}

// --- 起動の見分け -----------------------------------------------------

TEST(AutoStartRules, HasArgFindsArgument) {
    EXPECT_TRUE(AutoStartRules::HasArg(L"\"C:\\a b\\MemeSticker.exe\" --autostart"));
    EXPECT_FALSE(AutoStartRules::HasArg(L"\"C:\\a b\\MemeSticker.exe\""));
    EXPECT_FALSE(AutoStartRules::HasArg(nullptr));
}

// exe のパスの中に同じ文字があっても、引数でなければ自動起動ではない
TEST(AutoStartRules, HasArgIgnoresExePath) {
    EXPECT_FALSE(AutoStartRules::HasArg(L"\"C:\\--autostart\\MemeSticker.exe\""));
    EXPECT_FALSE(AutoStartRules::HasArg(L"--autostart"));
    EXPECT_FALSE(AutoStartRules::HasArg(L"\"C:\\x.exe\" --autostartX"));
}
