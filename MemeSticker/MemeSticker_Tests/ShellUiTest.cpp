#include "gtest/gtest.h"
#include "DesktopZ.h"

// タスクバーと一緒に前へ出るシェルの画面の exe（Win キーで開くスタート・検索など）
TEST(DesktopZShellUi, KnownShellExes) {
    EXPECT_TRUE(DesktopZ::IsShellUiExe(L"StartMenuExperienceHost.exe"));
    EXPECT_TRUE(DesktopZ::IsShellUiExe(L"SearchHost.exe"));
    EXPECT_TRUE(DesktopZ::IsShellUiExe(L"shellexperiencehost.EXE"));   // 大文字小文字は問わない
}

TEST(DesktopZShellUi, OtherExesAreNot) {
    EXPECT_FALSE(DesktopZ::IsShellUiExe(L"explorer.exe"));   // デスクトップ・フォルダの窓は別に扱う
    EXPECT_FALSE(DesktopZ::IsShellUiExe(L"MemeSticker.exe"));
    EXPECT_FALSE(DesktopZ::IsShellUiExe(L""));
    EXPECT_FALSE(DesktopZ::IsShellUiExe(nullptr));
}
