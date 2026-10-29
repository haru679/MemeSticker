#include "gtest/gtest.h"
#include "Plugin.h"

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
