#include "gtest/gtest.h"
#include "../plugins/TutorialPlugin/TutorialText.h"

// チュートリアルの pages.json の読み込みと、キーの差し込み。要件は
//   ・空のページは飛ばし、壊れていても読めた分だけ返す
//   ・"action" はボタンの種類。知らない物はボタンを出さない
//   ・{持ち主:id} は今の割り当てに置き換え、無ければ「（割り当て無し）」、書き方が崩れていればそのまま
//   ・見返した時は reference の最初のページ（無ければ先頭）

TEST(TutorialText, ParsesPagesAndAction) {
	const std::vector<TutorialPage> pages = TutorialParsePages(
		"{ \"pages\": ["
		"  { \"title\": \"ようこそ\", \"summary\": \"a\", \"image\": \"assets/welcome.png\" },"
		"  { },"
		"  { \"title\": \"早見表\", \"detail\": \"b\", \"reference\": true },"
		"  { \"title\": \"おわりに\", \"action\": \"autostart\" },"
		"  { \"title\": \"未来\", \"action\": \"somethingNew\" }"
		"] }");
	ASSERT_EQ(pages.size(), 4u);   // 空のページは飛ばす
	EXPECT_EQ(pages[0].image, "assets/welcome.png");
	EXPECT_EQ(TutorialActionOf(pages[0]), TutorialAction::kNone);
	EXPECT_EQ(TutorialActionOf(pages[2]), TutorialAction::kAutoStart);
	EXPECT_EQ(TutorialActionOf(pages[3]), TutorialAction::kNone);   // 知らないボタンは出さない
	EXPECT_EQ(TutorialReferencePage(pages), 1);
}

TEST(TutorialText, BrokenJsonGivesNoPages) {
	(void)TutorialParsePages("{ \"pages\": [ { \"title\": ");   // 途中で切れていても落ちない
	EXPECT_TRUE(TutorialParsePages("").empty());
	EXPECT_EQ(TutorialReferencePage({}), 0);
}

TEST(TutorialText, ExpandsKeys) {
	const TutorialKeyLookup lookup = [](const std::string& owner, const std::string& id, std::string& out) {
		if (owner == "_host" && id == "launcher") { out = "Ctrl+Alt+A"; return true; }
		return false;
	};
	EXPECT_EQ(TutorialExpandKeys("{_host:launcher} で出す", lookup), "Ctrl+Alt+A で出す");
	EXPECT_EQ(TutorialExpandKeys("{_host:reload}", lookup), "（割り当て無し）");
	EXPECT_EQ(TutorialExpandKeys("{abc} と {", lookup), "{abc} と {");   // 置き換えの書き方ではない
}
