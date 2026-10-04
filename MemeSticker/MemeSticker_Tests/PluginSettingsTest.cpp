#include <gtest/gtest.h>
#include <string>
#include "PluginSettings.h"

namespace {
	Json Parse(const char* text) { Json j; j.Parse(text); return j; }
}

// 値だけの書き方は「変更可」。{value, locked} は作者の固定
TEST(PluginSettingsTest, ReadDefaultBothForms)
{
	const Json meta = Parse(R"({ "defaults": {
		"autoStart": false,
		"keepUpdating": { "value": true, "locked": true } } })");

	DefaultSetting a; a.ReadDefault(meta, "autoStart", true);
	EXPECT_FALSE(a.def);
	EXPECT_FALSE(a.locked);

	DefaultSetting k; k.ReadDefault(meta, "keepUpdating", false);
	EXPECT_TRUE(k.def);
	EXPECT_TRUE(k.locked);

	DefaultSetting f; f.ReadDefault(meta, "focusOnStart", false);   // 書いてない
	EXPECT_FALSE(f.def);
	EXPECT_FALSE(f.locked);
}

// 差分があれば差分、固定なら作者の値（差分は残すが使わない）
TEST(PluginSettingsTest, EffectiveRespectsOverrideAndLock)
{
	const Json config = Parse(R"({ "defaults": { "autoStart": false, "keepUpdating": false } })");

	DefaultSetting a; a.def = true;
	a.ReadOverride(config, "autoStart");
	EXPECT_TRUE(a.hasOverride);
	EXPECT_FALSE(a.Effective());

	DefaultSetting k; k.def = true; k.locked = true;
	k.ReadOverride(config, "keepUpdating");
	EXPECT_TRUE(k.hasOverride);                // 残っている
	EXPECT_TRUE(k.Effective());                // が、固定なので作者の値

	DefaultSetting none; none.def = true;
	none.ReadOverride(config, "focusOnStart");
	EXPECT_FALSE(none.hasOverride);
	EXPECT_TRUE(none.Effective());
}

TEST(PluginSettingsTest, SetToDefaultDropsOverrideAndLockedRefuses)
{
	DefaultSetting s; s.def = true;
	EXPECT_TRUE(s.Set(false));
	EXPECT_TRUE(s.hasOverride);
	EXPECT_TRUE(s.Set(true));                  // 既定と同じ値に戻した
	EXPECT_FALSE(s.hasOverride);               // ＝差分は持たない

	DefaultSetting l; l.def = true; l.locked = true;
	EXPECT_FALSE(l.Set(false));                // 固定は変えられない
	EXPECT_FALSE(l.Reset());
	EXPECT_TRUE(l.Effective());
}

// 書いたものを読むと同じ差分が戻る。差分が無ければ空（ファイルを消す合図）
TEST(PluginSettingsTest, WriteOverridesRoundTrip)
{
	DefaultSetting s[3];
	EXPECT_TRUE(WriteDefaultOverrides(s, 3).empty());

	s[0].def = true; s[0].Set(false);          // autoStart を OFF
	s[2].def = false; s[2].locked = true; s[2].hasOverride = true; s[2].overrideValue = true;  // 固定中の差分も残す
	const std::string text = WriteDefaultOverrides(s, 3);
	ASSERT_FALSE(text.empty());

	const Json back = Parse(text.c_str());
	DefaultSetting a; a.def = true; a.ReadOverride(back, "autoStart");
	EXPECT_TRUE(a.hasOverride);
	EXPECT_FALSE(a.overrideValue);
	DefaultSetting f; f.ReadOverride(back, "focusOnStart");
	EXPECT_FALSE(f.hasOverride);
	DefaultSetting k; k.ReadOverride(back, "keepUpdating");
	EXPECT_TRUE(k.hasOverride);
	EXPECT_TRUE(k.overrideValue);
}
