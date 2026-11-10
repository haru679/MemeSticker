#include "gtest/gtest.h"
#include "PluginMeta.h"
#include "HostSettings.h"

// 中身の注意（contentTags）と作者の許可（permissions）。要件は
//   ・タグは大文字小文字を問わず、重なりを除いて読む。知らないタグも捨てない（そのまま見せる）
//   ・読み込まないタグに1つでも当たれば、その最初のタグを理由にする
//   ・許可は書いた項目だけ ○。見せるのは動画・改変だけ。permissions が無い物は何も見せない
//   ・設定には "sexual,violence" の形で残し、読み戻せる。既定は性的表現だけ読み込まない

namespace {
	Json Parse(const char* text) { Json j; j.Parse(text); return j; }
}

TEST(PluginMeta, ReadTagsLowercasesAndDedupes) {
	const Json j = Parse("{ \"contentTags\": [\"Violence\", \"violence\", \"\", \"Intense\", \"horror\"] }");
	const std::vector<std::string> tags = PluginMeta::ReadTags(j);
	ASSERT_EQ(tags.size(), 3u);
	EXPECT_EQ(tags[0], "violence");
	EXPECT_EQ(tags[1], "intense");
	EXPECT_EQ(tags[2], "horror");
	EXPECT_TRUE(PluginMeta::ReadTags(Parse("{ \"name\": \"A\" }")).empty());
}

TEST(PluginMeta, LabelsKnownAndUnknown) {
	EXPECT_EQ(PluginMeta::Label("sexual"), "性的表現");
	EXPECT_EQ(PluginMeta::Label("politics_religion"), "政治・宗教");
	EXPECT_EQ(PluginMeta::Label("horror"), "horror");
	EXPECT_EQ(PluginMeta::JoinLabels({ "violence", "intense" }), "暴力・流血　激しい演出");
}

TEST(PluginMeta, FirstBlocked) {
	EXPECT_EQ(PluginMeta::FirstBlocked({ "violence", "sexual" }, { "sexual", "violence" }), "violence");
	EXPECT_EQ(PluginMeta::FirstBlocked({ "intense" }, { "sexual" }), "");
	EXPECT_EQ(PluginMeta::FirstBlocked({}, { "sexual" }), "");
}

TEST(PluginMeta, Permissions) {
	const PluginMeta::Permissions none = PluginMeta::ReadPermissions(Parse("{ \"name\": \"A\" }"));
	EXPECT_FALSE(none.declared);
	EXPECT_EQ(PluginMeta::PermissionsText(none), "");

	const PluginMeta::Permissions p = PluginMeta::ReadPermissions(
		Parse("{ \"permissions\": { \"showcase\": true, \"bundle\": true, \"video\": true } }"));
	EXPECT_TRUE(p.declared);
	EXPECT_FALSE(p.modify);   // 書いていない項目は「させない」
	EXPECT_TRUE(p.showcase);
	EXPECT_EQ(PluginMeta::PermissionsText(p), "動画○ 改変×");   // 利用者に関係する2つだけ見せる
}

TEST(PluginMeta, TagsRoundTripAndDefault) {
	EXPECT_EQ(PluginMeta::JoinTags({ "sexual", "violence" }), "sexual,violence");
	const std::vector<std::string> back = PluginMeta::SplitTags(" Sexual ,violence,,violence");
	ASSERT_EQ(back.size(), 2u);
	EXPECT_EQ(back[0], "sexual");
	EXPECT_EQ(back[1], "violence");
	EXPECT_TRUE(PluginMeta::SplitTags("").empty());   // 全部読み込む

	const std::vector<std::string> d = PluginMeta::DefaultBlocked();
	ASSERT_EQ(d.size(), 1u);
	EXPECT_EQ(d[0], "sexual");
}

TEST(HostSettings, BlockedTagsToggleAndDefault) {
	HostSettings s;
	EXPECT_TRUE(s.IsDefault());
	EXPECT_TRUE(s.IsTagBlocked("sexual"));
	s.SetTagBlocked("violence", true);
	EXPECT_TRUE(s.IsTagBlocked("violence"));
	EXPECT_FALSE(s.IsDefault());
	s.SetTagBlocked("violence", false);
	EXPECT_TRUE(s.IsDefault());
	EXPECT_TRUE(HostSettings::SameTags({ "a", "b" }, { "b", "a" }));
	EXPECT_FALSE(HostSettings::SameTags({ "a" }, { "a", "b" }));
}
