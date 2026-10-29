#include "gtest/gtest.h"
#include "Json.h"
#include "JsonWriter.h"

// JsonWriter は「Json.h で読める形を書く」のが役目なので、出力そのものより
// 「書いたものが読み戻せるか」を確かめる。配置データ（配列の中にオブジェクト）
// が壊れないことが実際の要件。

TEST(JsonWriter, RoundTripsScalars) {
    JsonWriter w;
    w.BeginObject();
    w.Str("name", "cat");
    w.Int("size", 128);
    w.Bool("draggable", true);
    w.EndObject();

    Json j;
    ASSERT_TRUE(j.Parse(w.Result()));
    EXPECT_EQ(j.GetString("name"), "cat");
    EXPECT_EQ(j.GetInt("size"), 128);
    EXPECT_TRUE(j.GetBool("draggable"));
}

// 配置データの形。配列の要素にオブジェクトが並ぶ
TEST(JsonWriter, RoundTripsArrayOfObjects) {
    JsonWriter w;
    w.BeginObject();
    w.BeginArray("placed");
    w.BeginObject(); w.Str("sticker", "cat");  w.Int("offX", 100); w.EndObject();
    w.BeginObject(); w.Str("sticker", "memo"); w.Int("offX", -40); w.EndObject();
    w.EndArray();
    w.EndObject();

    Json j;
    ASSERT_TRUE(j.Parse(w.Result()));
    ASSERT_EQ(j.ArrayCount("placed"), 2);
    EXPECT_EQ(j.GetString("placed.0.sticker"), "cat");
    EXPECT_EQ(j.GetInt("placed.0.offX"), 100);
    EXPECT_EQ(j.GetString("placed.1.sticker"), "memo");
    EXPECT_EQ(j.GetInt("placed.1.offX"), -40);
}

TEST(JsonWriter, RoundTripsNestedObject) {
    JsonWriter w;
    w.BeginObject();
    w.BeginObject("defaults");
    w.Bool("autoStart", false);
    w.EndObject();
    w.EndObject();

    Json j;
    ASSERT_TRUE(j.Parse(w.Result()));
    EXPECT_FALSE(j.GetBool("defaults.autoStart", true));
}

// 引用符・改行・バックスラッシュを含む文字列。エスケープ漏れがあると
// 読み戻せなくなる（手組みで一番壊れる箇所）。
TEST(JsonWriter, EscapesSpecialCharacters) {
    const std::string raw = "a\"b\\c\nd\te";
    JsonWriter w;
    w.BeginObject();
    w.Str("text", raw);
    w.EndObject();

    Json j;
    ASSERT_TRUE(j.Parse(w.Result()));
    EXPECT_EQ(j.GetString("text"), raw);
}

// UTF-8のマルチバイトはそのまま通す（日本語の説明文など）
// 文字列は /utf-8 でUTF-8になる（C++20 の u8"" は char8_t になり std::string に入らないので付けない）
TEST(JsonWriter, PassesUtf8Through) {
    JsonWriter w;
    w.BeginObject();
    w.Str("desc", "\u306D\u3053");
    w.EndObject();

    Json j;
    ASSERT_TRUE(j.Parse(w.Result()));
    EXPECT_EQ(j.GetString("desc"), "\u306D\u3053");
}

TEST(JsonWriter, HandlesNegativeAndZero) {
    JsonWriter w;
    w.BeginObject();
    w.Int("zero", 0);
    w.Int("neg", -1234);
    w.EndObject();

    Json j;
    ASSERT_TRUE(j.Parse(w.Result()));
    EXPECT_EQ(j.GetInt("zero", 99), 0);
    EXPECT_EQ(j.GetInt("neg"), -1234);
}

// 空配列でも壊れない（1枚も貼っていない状態の保存）
TEST(JsonWriter, EmptyArrayIsValid) {
    JsonWriter w;
    w.BeginObject();
    w.BeginArray("placed");
    w.EndArray();
    w.EndObject();

    Json j;
    ASSERT_TRUE(j.Parse(w.Result()));
    EXPECT_EQ(j.ArrayCount("placed"), 0);
}

// 開いた階層が閉じているか。保存前に確かめれば壊れたファイルを書かずに済む。
TEST(JsonWriter, TracksBalance) {
    JsonWriter w;
    EXPECT_TRUE(w.IsBalanced());
    w.BeginObject();
    EXPECT_FALSE(w.IsBalanced());
    w.BeginArray("a");
    w.EndArray();
    EXPECT_FALSE(w.IsBalanced());
    w.EndObject();
    EXPECT_TRUE(w.IsBalanced());
}
