//============================================================
// SpriteSheet / GIFデコード のテスト（Google Test）
// GPU不要。分割の計算とGIFの複数コマ展開を検証する。
//============================================================
#include "gtest/gtest.h"
#include "SpriteSheet.h"
#include "ImageDecoder.h"

namespace {
	// 2フレームの2x2 GIF（フレーム0=赤, 1=青, 各100ms）
	const uint8_t kGif2[] = {
		0x47,0x49,0x46,0x38,0x39,0x61,0x02,0x00,0x02,0x00,0x81,0x00,0x00,0xFF,0x00,0x00,
		0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x21,0xFF,0x0B,0x4E,0x45,0x54,0x53,
		0x43,0x41,0x50,0x45,0x32,0x2E,0x30,0x03,0x01,0x00,0x00,0x00,0x21,0xF9,0x04,0x00,
		0x0A,0x00,0x00,0x00,0x2C,0x00,0x00,0x00,0x00,0x02,0x00,0x02,0x00,0x00,0x08,0x06,
		0x00,0x01,0x08,0x04,0x10,0x10,0x00,0x21,0xF9,0x04,0x01,0x0A,0x00,0x01,0x00,0x2C,
		0x00,0x00,0x00,0x00,0x02,0x00,0x02,0x00,0x81,0x00,0x00,0xFF,0x00,0x00,0x00,0x00,
		0x00,0x00,0x00,0x00,0x00,0x08,0x06,0x00,0x01,0x08,0x04,0x10,0x10,0x00,0x3B
	};
	// 1x1 静止画PNG
	const uint8_t kPng1x1[] = {
		0x89,0x50,0x4E,0x47,0x0D,0x0A,0x1A,0x0A,0x00,0x00,0x00,0x0D,0x49,0x48,0x44,0x52,
		0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x01,0x08,0x02,0x00,0x00,0x00,0x90,0x77,0x53,
		0xDE,0x00,0x00,0x00,0x0C,0x49,0x44,0x41,0x54,0x78,0x9C,0x63,0xF8,0xCF,0xC0,0x00,
		0x00,0x03,0x01,0x01,0x00,0xC9,0xFE,0x92,0xEF,0x00,0x00,0x00,0x00,0x49,0x45,0x4E,
		0x44,0xAE,0x42,0x60,0x82
	};
}

// ============================================================
// SpriteSheet 分割
// ============================================================

// 正常な格子：4x2で8コマ、各コマのサイズと矩形が正しい
TEST(SpriteSheet, ValidGrid_FrameRects) {
	SpriteSheet ss(100, 50, 4, 2);   // 100x50を4列2行
	EXPECT_TRUE(ss.IsValid());
	EXPECT_EQ(ss.FrameCount(), 8);
	EXPECT_EQ(ss.FrameWidth(), 25);
	EXPECT_EQ(ss.FrameHeight(), 25);

	RECT r0 = ss.FrameRect(0);        // 左上
	EXPECT_EQ(r0.left, 0);   EXPECT_EQ(r0.top, 0);
	EXPECT_EQ(r0.right, 25); EXPECT_EQ(r0.bottom, 25);
}

// 行をまたぐコマ：index4は2行目の先頭（x=0, y=25）
TEST(SpriteSheet, FrameRect_WrapsToNextRow) {
	SpriteSheet ss(100, 50, 4, 2);
	RECT r4 = ss.FrameRect(4);
	EXPECT_EQ(r4.left, 0);  EXPECT_EQ(r4.top, 25);
	RECT r5 = ss.FrameRect(5);
	EXPECT_EQ(r5.left, 25); EXPECT_EQ(r5.top, 25);
}

// 範囲外index → 空矩形、クラッシュしない
TEST(SpriteSheet, OutOfRangeIndex_ReturnsEmpty) {
	SpriteSheet ss(100, 50, 4, 2);
	RECT r = ss.FrameRect(99);
	EXPECT_EQ(r.left, 0);  EXPECT_EQ(r.right, 0);
}

// 負のindex → 空矩形
TEST(SpriteSheet, NegativeIndex_ReturnsEmpty) {
	SpriteSheet ss(100, 50, 4, 2);
	RECT r = ss.FrameRect(-1);
	EXPECT_EQ(r.right, 0);
}

// 無効な分割数（0）→ 無効状態、コマ数0、落ちない
TEST(SpriteSheet, ZeroDivision_Invalid) {
	SpriteSheet bad(100, 50, 0, 0);
	EXPECT_FALSE(bad.IsValid());
	EXPECT_EQ(bad.FrameCount(), 0);
	RECT r = bad.FrameRect(0);
	EXPECT_EQ(r.right, 0);
}

// 2x2格子を切り出すと、各セルが正しいコマ順で連続バッファになる
TEST(SpriteSheet, ExtractFrames_SplitsCells) {
	// 4x4画像を2x2格子（各コマ2x2）。セルごとにR値を変える。
	const int W = 4, H = 4;
	std::vector<uint8_t> src((size_t)W * H * 4, 0);
	auto setpx = [&](int x, int y, uint8_t v) {
		size_t i = ((size_t)y * W + x) * 4;
		src[i] = v; src[i + 1] = v; src[i + 2] = v; src[i + 3] = 255;
	};
	for (int y = 0; y < 2; y++) for (int x = 0; x < 2; x++) setpx(x, y, 10); // コマ0
	for (int y = 0; y < 2; y++) for (int x = 2; x < 4; x++) setpx(x, y, 20); // コマ1
	for (int y = 2; y < 4; y++) for (int x = 0; x < 2; x++) setpx(x, y, 30); // コマ2
	for (int y = 2; y < 4; y++) for (int x = 2; x < 4; x++) setpx(x, y, 40); // コマ3

	SpriteSheet ss(W, H, 2, 2);
	std::vector<uint8_t> frames = ss.ExtractFrames(src);

	// 4コマ × 2x2 × 4バイト = 64
	ASSERT_EQ(frames.size(), 64u);
	// 各コマの先頭ピクセルのR値が、期待するコマ順で並ぶ
	EXPECT_EQ(frames[0 * 16], 10);
	EXPECT_EQ(frames[1 * 16], 20);
	EXPECT_EQ(frames[2 * 16], 30);
	EXPECT_EQ(frames[3 * 16], 40);
}

// サイズ不一致・無効格子 → 空を返す（クラッシュしない）
TEST(SpriteSheet, ExtractFrames_BadInput_ReturnsEmpty) {
	SpriteSheet ss(4, 4, 2, 2);
	std::vector<uint8_t> wrong(10, 0);           // サイズ不一致
	EXPECT_TRUE(ss.ExtractFrames(wrong).empty());

	SpriteSheet bad(4, 4, 0, 0);                 // 無効格子
	std::vector<uint8_t> src((size_t)4 * 4 * 4, 0);
	EXPECT_TRUE(bad.ExtractFrames(src).empty());
}

// ============================================================
// GIFデコード（複数コマ）
// ============================================================

// GIF → 複数コマ＋各コマ遅延、全コマ分のピクセル
TEST(GifDecode, MultiFrame_WithDelays) {
	DecodedImage img;
	ASSERT_TRUE(DecodeImage(kGif2, sizeof(kGif2), img));
	EXPECT_EQ(img.width, 2);
	EXPECT_EQ(img.height, 2);
	EXPECT_EQ(img.frameCount, 2);
	EXPECT_EQ(img.frameDelaysMs.size(), 2u);
	EXPECT_EQ(img.pixels.size(), (size_t)2 * 2 * 4 * 2);   // 2x2 RGBA × 2コマ
}

// 静止画 → 1コマ、遅延情報なし
TEST(GifDecode, StillImage_SingleFrameNoDelays) {
	DecodedImage img;
	ASSERT_TRUE(DecodeImage(kPng1x1, sizeof(kPng1x1), img));
	EXPECT_EQ(img.frameCount, 1);
	EXPECT_TRUE(img.frameDelaysMs.empty());
}

// 1コマぶんのバイト数が取れる
TEST(GifDecode, FrameBytes) {
	DecodedImage img;
	ASSERT_TRUE(DecodeImage(kGif2, sizeof(kGif2), img));
	EXPECT_EQ(img.FrameBytes(), (size_t)2 * 2 * 4);
}
