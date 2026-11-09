#include "gtest/gtest.h"
#include "Plugin.h"
#include "AppVersion.h"

// SDK の版の照合（MsSdkIsCompatible）：大きい版が同じで、DLLの小さい版が基盤以下なら読む
namespace {
	constexpr unsigned int V(unsigned int major, unsigned int minor) { return (major << 16) | minor; }
}

TEST(SdkVersionTest, SameVersionIsCompatible)
{
	EXPECT_TRUE(MsSdkIsCompatible(V(1, 0), V(1, 0)));
	EXPECT_TRUE(MsSdkIsCompatible(MEMESTICKER_SDK_VERSION));
}

TEST(SdkVersionTest, OlderMinorDllStillLoads)
{
	// 基盤が表の後ろに関数を足しても、前の SDK で作ったDLLはそのまま動く
	EXPECT_TRUE(MsSdkIsCompatible(V(1, 0), V(1, 3)));
}

TEST(SdkVersionTest, NewerMinorDllIsRejected)
{
	// DLLが基盤に無い関数を呼ぶかもしれないので読まない
	EXPECT_FALSE(MsSdkIsCompatible(V(1, 4), V(1, 3)));
}

TEST(SdkVersionTest, DifferentMajorIsRejected)
{
	EXPECT_FALSE(MsSdkIsCompatible(V(2, 0), V(1, 9)));
	EXPECT_FALSE(MsSdkIsCompatible(V(1, 0), V(2, 0)));
}

TEST(SdkVersionTest, PartsAreSplitBack)
{
	EXPECT_EQ(MsSdkMajor(V(1, 7)), 1u);
	EXPECT_EQ(MsSdkMinor(V(1, 7)), 7u);
}

// 版の文字：SDK は「大.小」、基盤は「MemeSticker 大.小.修正（SDK 大.小）」
TEST(SdkVersionTest, VersionText)
{
	EXPECT_EQ(SdkVersionText(V(1, 1)), "1.1");
	EXPECT_EQ(SdkVersionText(V(2, 10)), "2.10");
	const std::string app = AppVersionText();
	EXPECT_EQ(app.rfind("MemeSticker ", 0), 0u);
	EXPECT_NE(app.find("（SDK " + SdkVersionText(MEMESTICKER_SDK_VERSION) + "）"), std::string::npos);
}
