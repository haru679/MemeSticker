#include "gtest/gtest.h"
#include "BinaryData.h"
#include <cfloat>
#include <climits>
#include <cmath>

// BinaryData はセーブに使う。要件は
//   ・書いた物が、型も値もそのまま戻る（JSON で足りなかった 64bit 整数・double を含めて）
//   ・新しい項目・新しい型が混ざっていても、古い側が知っている所だけ読める
//   ・壊れた・別の物・途中で切れた入力に気づき、落ちない

namespace {
	// 中身（先頭の後ろ・検査用の値の前）を手で組んで、正しい先頭と検査用の値で包む。
	// 書く側に無い形（知らない型など）を読む側に渡すために使う
	std::vector<uint8_t> Wrap(const char* magic, const std::vector<uint8_t>& body) {
		std::vector<uint8_t> out(magic, magic + 4);
		out.push_back(BinFormat::kVersion);
		out.insert(out.end(), { 1, 0, 0, 0 });
		out.insert(out.end(), body.begin(), body.end());
		const uint32_t c = BinCrc32(out.data(), out.size());
		for (int i = 0; i < 4; ++i) out.push_back((uint8_t)(c >> (8 * i)));
		return out;
	}

	// 中身の要素を1つ手で書く
	void Elem(std::vector<uint8_t>& b, uint8_t type, const std::string& key, const std::vector<uint8_t>& payload) {
		b.push_back(type);
		b.push_back((uint8_t)key.size());
		b.insert(b.end(), key.begin(), key.end());
		const uint32_t n = (uint32_t)payload.size();
		for (int i = 0; i < 4; ++i) b.push_back((uint8_t)(n >> (8 * i)));
		b.insert(b.end(), payload.begin(), payload.end());
	}
}

TEST(BinaryData, Crc32MatchesKnownValue) {
	// "123456789" の CRC32 は 0xCBF43926（ZIP・PNG と同じ方式であることの確認）
	const char* s = "123456789";
	EXPECT_EQ(BinCrc32((const uint8_t*)s, 9), 0xCBF43926u);
	// 続きから計算しても同じ
	const uint32_t half = BinCrc32((const uint8_t*)s, 4);
	EXPECT_EQ(BinCrc32((const uint8_t*)s + 4, 5, half), 0xCBF43926u);
}

TEST(BinaryData, RoundTripsScalars) {
	BinWriter w;
	w.Int("money", 123).Str("name", "回収屋").Bool("tutorial", true).Num("rate", 0.25);
	const auto bytes = w.Result("DDSV", 7);

	BinReader r;
	ASSERT_EQ(r.Parse(bytes.data(), bytes.size(), "DDSV"), BinReader::kOk);
	EXPECT_EQ(r.DataVersion(), 7u);
	EXPECT_EQ(r.GetInt("money"), 123);
	EXPECT_EQ(r.GetString("name"), "回収屋");
	EXPECT_TRUE(r.GetBool("tutorial"));
	EXPECT_DOUBLE_EQ(r.GetNum("rate"), 0.25);
}

// JSON では持てなかった値が、そのまま戻る
TEST(BinaryData, KeepsInt64AndDoubleExactly) {
	BinWriter w;
	w.Int("max", LLONG_MAX).Int("min", LLONG_MIN).Int("ms", 5000000000123LL);
	w.Num("pi", 3.141592653589793).Num("tiny", DBL_MIN).Num("neg", -0.0);
	const auto bytes = w.Result("TEST", 1);

	BinReader r;
	ASSERT_EQ(r.Parse(bytes.data(), bytes.size(), "TEST"), BinReader::kOk);
	EXPECT_EQ(r.GetInt64("max"), LLONG_MAX);
	EXPECT_EQ(r.GetInt64("min"), LLONG_MIN);
	EXPECT_EQ(r.GetInt64("ms"), 5000000000123LL);
	EXPECT_EQ(r.GetNum("pi"), 3.141592653589793);
	EXPECT_EQ(r.GetNum("tiny"), DBL_MIN);
	EXPECT_TRUE(std::signbit(r.GetNum("neg")));
	// int に入らない数は端に丸める（例外は投げない）
	EXPECT_EQ(r.GetInt("max"), INT_MAX);
	EXPECT_EQ(r.GetInt("min"), INT_MIN);
}

TEST(BinaryData, RoundTripsNestedObjectsAndArrays) {
	BinWriter w;
	w.BeginObject("player");
	w.Int("money", 31067);
	w.BeginObject("pos"); w.Int("x", -4); w.Int("y", 9); w.EndObject();
	w.EndObject();
	w.BeginArray("items");
	w.BeginObject(); w.Str("id", "zip"); w.Int("count", 2); w.EndObject();
	w.BeginObject(); w.Str("id", "log"); w.Int("count", 5); w.EndObject();
	w.EndArray();
	w.BeginArray("depths");
	w.Int(nullptr, 3); w.Int("ignored", 4);   // 配列の中の名札は無視される
	w.EndArray();
	const auto bytes = w.Result("DDSV", 1);

	BinReader r;
	ASSERT_EQ(r.Parse(bytes.data(), bytes.size(), "DDSV"), BinReader::kOk);
	EXPECT_EQ(r.GetInt("player.money"), 31067);
	EXPECT_EQ(r.GetInt("player.pos.x"), -4);
	EXPECT_EQ(r.GetInt("player.pos.y"), 9);
	ASSERT_EQ(r.ArrayCount("items"), 2);
	EXPECT_EQ(r.GetString("items.0.id"), "zip");
	EXPECT_EQ(r.GetInt("items.1.count"), 5);
	ASSERT_EQ(r.ArrayCount("depths"), 2);
	EXPECT_EQ(r.GetInt("depths.0"), 3);
	EXPECT_EQ(r.GetInt("depths.1"), 4);
	EXPECT_TRUE(r.Has("player"));
}

TEST(BinaryData, EmptyValuesAndZeroBytes) {
	const uint8_t raw[] = { 0, 1, 0, 255 };
	BinWriter w;
	w.Str("empty", "").Bytes("raw", raw, sizeof(raw)).Str("nul", std::string("a\0b", 3));
	w.BeginArray("none"); w.EndArray();
	const auto bytes = w.Result("TEST", 1);

	BinReader r;
	ASSERT_EQ(r.Parse(bytes.data(), bytes.size(), "TEST"), BinReader::kOk);
	EXPECT_TRUE(r.Has("empty"));
	EXPECT_EQ(r.GetString("empty", "def"), "");
	EXPECT_EQ(r.GetBytes("raw"), std::vector<uint8_t>(raw, raw + 4));
	EXPECT_EQ(r.GetString("nul"), std::string("a\0b", 3));
	EXPECT_EQ(r.ArrayCount("none"), 0);
}

// 無い名札・違う型は既定の値（JSON の「足りない所は既定」と同じ）
TEST(BinaryData, MissingOrMismatchedGivesDefault) {
	BinWriter w;
	w.Str("money", "lots").Int("count", 3);
	const auto bytes = w.Result("TEST", 1);

	BinReader r;
	ASSERT_EQ(r.Parse(bytes.data(), bytes.size(), "TEST"), BinReader::kOk);
	EXPECT_EQ(r.GetInt("money", -1), -1);
	EXPECT_EQ(r.GetInt("nothing", 42), 42);
	EXPECT_EQ(r.GetString("count", "def"), "def");
	EXPECT_FALSE(r.GetBool("count"));
	EXPECT_DOUBLE_EQ(r.GetNum("count"), 3.0);   // 整数は小数としても読める
	EXPECT_EQ(r.ArrayCount("count"), 0);
}

// 名札の '.' はキーの区切りとぶつかるので '_' になる
TEST(BinaryData, DotInKeyIsReplaced) {
	BinWriter w;
	w.Int("a.b", 1);
	const auto bytes = w.Result("TEST", 1);
	BinReader r;
	ASSERT_EQ(r.Parse(bytes.data(), bytes.size(), "TEST"), BinReader::kOk);
	EXPECT_EQ(r.GetInt("a_b"), 1);
	EXPECT_FALSE(r.Has("a.b"));
}

// 新しい版で足された型が混ざっていても、知っている所は読める
TEST(BinaryData, SkipsUnknownType) {
	std::vector<uint8_t> body;
	Elem(body, 99, "future", { 1, 2, 3, 4, 5 });
	Elem(body, BinFormat::kInt, "money", { 10, 0, 0, 0, 0, 0, 0, 0 });
	const auto bytes = Wrap("TEST", body);

	BinReader r;
	ASSERT_EQ(r.Parse(bytes.data(), bytes.size(), "TEST"), BinReader::kOk);
	EXPECT_EQ(r.GetInt("money"), 10);
	EXPECT_FALSE(r.Has("future"));
}

TEST(BinaryData, DetectsCorruption) {
	BinWriter w;
	w.Int("money", 123).Str("name", "abc");
	const auto good = w.Result("DDSV", 1);
	BinReader r;

	// 中身の1ビットが化けた
	auto flipped = good;
	flipped[12] ^= 0x01;
	EXPECT_EQ(r.Parse(flipped.data(), flipped.size(), "DDSV"), BinReader::kBadCrc);
	EXPECT_FALSE(r.Has("money"));   // 信用できない物は持たない

	// 途中で切れた（書いている途中で落ちた）
	EXPECT_EQ(r.Parse(good.data(), good.size() - 3, "DDSV"), BinReader::kBadCrc);
	EXPECT_EQ(r.Parse(good.data(), 5, "DDSV"), BinReader::kTooShort);
	EXPECT_EQ(r.Parse(nullptr, 0, "DDSV"), BinReader::kTooShort);

	// 別の物のファイル
	EXPECT_EQ(r.Parse(good.data(), good.size(), "XXXX"), BinReader::kBadMagic);

	// 新しい形の版で書かれた
	auto newer = good;
	newer[4] = BinFormat::kVersion + 1;
	EXPECT_EQ(r.Parse(newer.data(), newer.size(), "DDSV"), BinReader::kNewerFormat);
}

// 検査は通るが長さが嘘の並び（書く側の誤りなど）。範囲の外を読まず、読めた所まで使う
TEST(BinaryData, BrokenStructureDoesNotOverread) {
	std::vector<uint8_t> body;
	Elem(body, BinFormat::kInt, "ok", { 7, 0, 0, 0, 0, 0, 0, 0 });
	body.insert(body.end(), { BinFormat::kStr, 1, 'x', 0xFF, 0xFF, 0x00, 0x00, 'a' });   // 長さ65535に1バイトだけ
	const auto bytes = Wrap("TEST", body);

	BinReader r;
	EXPECT_EQ(r.Parse(bytes.data(), bytes.size(), "TEST"), BinReader::kBroken);
	EXPECT_EQ(r.GetInt("ok"), 7);
	EXPECT_FALSE(r.Has("x"));

	// 整数なのに長さが8でない
	std::vector<uint8_t> body2;
	Elem(body2, BinFormat::kInt, "bad", { 1, 2, 3 });
	const auto bytes2 = Wrap("TEST", body2);
	EXPECT_EQ(r.Parse(bytes2.data(), bytes2.size(), "TEST"), BinReader::kBroken);
	EXPECT_FALSE(r.Has("bad"));
}

// 入れ物を深く重ねすぎた入力で、潜り続けない
TEST(BinaryData, DeepNestingIsRejected) {
	BinWriter w;
	for (int i = 0; i < 100; ++i) w.BeginObject("o");
	w.Int("v", 1);
	const auto bytes = w.Result("TEST", 1);   // 閉じ忘れはここで閉じられる

	BinReader r;
	EXPECT_EQ(r.Parse(bytes.data(), bytes.size(), "TEST"), BinReader::kBroken);
}

// 目印が4文字より短くても、書く側と読む側で同じに扱う
TEST(BinaryData, ShortMagicIsPadded) {
	BinWriter w;
	w.Int("v", 1);
	const auto bytes = w.Result("DD", 1);
	EXPECT_EQ(bytes[2], ' ');
	BinReader r;
	EXPECT_EQ(r.Parse(bytes.data(), bytes.size(), "DD"), BinReader::kOk);
	EXPECT_EQ(r.Parse(bytes.data(), bytes.size(), "DD  "), BinReader::kOk);
}

// 鍵を混ぜた物は、同じ鍵でしか読めない。鍵を知らずに中身を書き換えて検査用の値を
// 付け直しても（鍵なしの CRC32 で作り直しても）読めない
TEST(BinaryData, KeyedChecksumRejectsRewrite) {
	BinWriter w;
	w.Int("best", 12);
	const auto bytes = w.Result("SGBS", 1, "secret");
	BinReader r;
	ASSERT_EQ(r.Parse(bytes.data(), bytes.size(), "SGBS", "secret"), BinReader::kOk);
	EXPECT_EQ(r.GetInt("best"), 12);
	EXPECT_EQ(r.Parse(bytes.data(), bytes.size(), "SGBS"), BinReader::kBadCrc);
	EXPECT_EQ(r.Parse(bytes.data(), bytes.size(), "SGBS", "other"), BinReader::kBadCrc);

	// 数字を 12 → 99 に書き換えて、鍵なしの検査用の値を付け直す
	auto forged = bytes;
	const size_t body = forged.size() - 4;
	for (size_t i = 9; i + 8 <= body; ++i) if (forged[i] == 12) { forged[i] = 99; break; }
	const uint32_t c = BinCrc32(forged.data(), body);
	for (int i = 0; i < 4; ++i) forged[body + i] = (uint8_t)(c >> (8 * i));
	EXPECT_EQ(r.Parse(forged.data(), forged.size(), "SGBS", "secret"), BinReader::kBadCrc);
	EXPECT_FALSE(r.Has("best"));
}
