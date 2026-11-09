#include "gtest/gtest.h"
#include "Json.h"
#include <cfloat>
#include <climits>
#include <string>

// plugin.json の実物に相当する入力
static const char* kPluginJson = R"({
  "name": "WordShot",
  "displayName": "ワードショット",
  "description": "タイピング×ボスラッシュ",
  "icon": "assets/icon.png",
  "defaults": {
    "autoStart": true,
    "keepUpdating": false
  }
})";

TEST(Json, ParsesStringsAndNested) {
    Json js;
    ASSERT_TRUE(js.Parse(kPluginJson));
    EXPECT_EQ(js.GetString("name"), "WordShot");
    EXPECT_EQ(js.GetString("icon"), "assets/icon.png");
    EXPECT_TRUE(js.GetBool("defaults.autoStart"));
    EXPECT_FALSE(js.GetBool("defaults.keepUpdating"));
}

TEST(Json, HasReportsPresence) {
    Json js;
    ASSERT_TRUE(js.Parse(kPluginJson));
    EXPECT_TRUE(js.Has("name"));
    EXPECT_TRUE(js.Has("defaults.autoStart"));
    EXPECT_FALSE(js.Has("defaults.nothing"));
}

TEST(Json, MissingKeyReturnsDefault) {
    Json js;
    ASSERT_TRUE(js.Parse(kPluginJson));
    EXPECT_EQ(js.GetString("missing", "def"), "def");
    EXPECT_TRUE(js.GetBool("missing", true));
    EXPECT_EQ(js.GetInt("missing", 42), 42);
}

TEST(Json, ParsesIntegers) {
    Json js;
    ASSERT_TRUE(js.Parse(R"({"v": 7, "neg": -3, "notNum": true})"));
    EXPECT_EQ(js.GetInt("v"), 7);
    EXPECT_EQ(js.GetInt("neg"), -3);
    EXPECT_EQ(js.GetInt("notNum", 99), 99);   // 数字でなければ既定値
}

TEST(Json, EmptyObject) {
    Json js;
    EXPECT_TRUE(js.Parse("{}"));
    EXPECT_TRUE(js.Values().empty());
}

// 壊れた入力でも例外を投げず落ちないこと（不正なDLL同梱ファイル対策）
TEST(Json, MalformedInput_DoesNotCrash) {
    Json a; EXPECT_NO_THROW(a.Parse(R"({"name": "abc)"));
    Json b; EXPECT_NO_THROW(b.Parse(R"({"name" "abc"})"));
    Json c; EXPECT_NO_THROW(c.Parse(""));
    Json d; EXPECT_NO_THROW(d.Parse("not json at all"));
    Json e; EXPECT_NO_THROW(e.Parse("{"));
}

TEST(Json, EmptyStringIsNotObject) {
    Json js;
    EXPECT_FALSE(js.Parse(""));
}

// 途中で壊れていても、それまでに読めた値は使える
TEST(Json, PartialParse_KeepsReadValues) {
    Json js;
    js.Parse(R"({"name":"ok","broken)");
    EXPECT_EQ(js.GetString("name"), "ok");
}

TEST(Json, HandlesEscapes) {
    Json js;
    ASSERT_TRUE(js.Parse(R"({"s":"a\"b\\c"})"));
    EXPECT_EQ(js.GetString("s"), "a\"b\\c");
}

// 配列は非対応だが、読み飛ばして後続のキーが読めること
TEST(Json, SkipsArrays) {
    Json js;
    ASSERT_TRUE(js.Parse(R"({"list":[1,2,3],"after":"yes"})"));
    EXPECT_EQ(js.GetString("after"), "yes");
}

// --- 配列 -------------------------------------------------------------
// ホットキー設定のように「同じ形の項目が並ぶ」データを読むために使う。
// 要素はフラットなキー（hotkeys.0.id）で引き、個数は ArrayCount で取る。

static const char* kHotkeyJson = R"({
  "name": "Host",
  "hotkeys": [
    { "id": "quit",   "name": "終了",     "key": "Ctrl+Alt+Q" },
    { "id": "toggle", "name": "表示切替", "key": "Ctrl+Alt+S" },
    { "id": "reload", "name": "再読込",   "key": "" }
  ],
  "after": "yes"
})";

TEST(Json, ParsesObjectArray) {
    Json js;
    ASSERT_TRUE(js.Parse(kHotkeyJson));
    EXPECT_EQ(js.ArrayCount("hotkeys"), 3);
    EXPECT_EQ(js.GetString("hotkeys.0.id"), "quit");
    EXPECT_EQ(js.GetString("hotkeys.1.key"), "Ctrl+Alt+S");
}

// 空文字は「割り当てを消した」状態を表すので、項目が無いのとは区別する
TEST(Json, EmptyStringIsKeptAsValue) {
    Json js;
    ASSERT_TRUE(js.Parse(kHotkeyJson));
    EXPECT_TRUE(js.Has("hotkeys.2.key"));
    EXPECT_EQ(js.GetString("hotkeys.2.key"), "");
}

// 配列の後ろにあるキーも読める（読み飛ばしで終わらせない）
TEST(Json, ContinuesAfterArray) {
    Json js;
    ASSERT_TRUE(js.Parse(kHotkeyJson));
    EXPECT_EQ(js.GetString("after"), "yes");
}

TEST(Json, ParsesStringArray) {
    Json js;
    ASSERT_TRUE(js.Parse(R"({"tags":["game","tool"],"n":2})"));
    EXPECT_EQ(js.ArrayCount("tags"), 2);
    EXPECT_EQ(js.GetString("tags.0"), "game");
    EXPECT_EQ(js.GetString("tags.1"), "tool");
    EXPECT_EQ(js.GetInt("n"), 2);
}

TEST(Json, EmptyArrayCountsZero) {
    Json js;
    ASSERT_TRUE(js.Parse(R"({"x":[],"y":1})"));
    EXPECT_EQ(js.ArrayCount("x"), 0);
    EXPECT_EQ(js.GetInt("y"), 1);
}

TEST(Json, MissingArrayCountsZero) {
    Json js;
    ASSERT_TRUE(js.Parse(R"({"a":1})"));
    EXPECT_EQ(js.ArrayCount("nothing"), 0);
}

TEST(Json, MalformedArray_DoesNotCrash) {
    Json a; EXPECT_NO_THROW(a.Parse(R"({"x":[{"a":1},)"));
    Json b; EXPECT_NO_THROW(b.Parse(R"({"x":[)"));
}

// int に入らない数は端に丸め、例外を投げない（壊れた入力でも落ちない方針）
TEST(Json, IntOverflow_ClampsWithoutThrow) {
    Json js;
    ASSERT_TRUE(js.Parse(R"({"big": 99999999999999999999, "small": -99999999999999999999, "max": 2147483647, "min": -2147483648})"));
    EXPECT_NO_THROW(js.GetInt("big"));
    EXPECT_EQ(js.GetInt("big"), INT_MAX);
    EXPECT_EQ(js.GetInt("small"), INT_MIN);
    EXPECT_EQ(js.GetInt("max"), INT_MAX);
    EXPECT_EQ(js.GetInt("min"), INT_MIN);
}

// float に入らない数も端に丸め、例外を投げない
TEST(Json, FloatOverflow_ClampsWithoutThrow) {
    const std::string digits(60, '9');
    Json js;
    ASSERT_TRUE(js.Parse("{\"big\": " + digits + ", \"small\": -" + digits + ", \"v\": 1.5}"));
    EXPECT_NO_THROW(js.GetFloat("big"));
    EXPECT_EQ(js.GetFloat("big"), FLT_MAX);
    EXPECT_EQ(js.GetFloat("small"), -FLT_MAX);
    EXPECT_FLOAT_EQ(js.GetFloat("v"), 1.5f);
}
