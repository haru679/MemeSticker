//============================================================
// AssetManager / ImageDecoder のテスト（Google Test）
// GPUはダミー関数を注入し、GPU無しで管理ロジックを検証する。
//============================================================
#include "gtest/gtest.h"
#include "AssetManager.h"
#include "ImageDecoder.h"

namespace {
	// 成功ダミー（非0を返す）
	AssetManager MakeManagerOK() {
		return AssetManager([](const DecodedImage&) { return 42; });
	}
	// 失敗ダミー（0を返す）
	AssetManager MakeManagerFailUpload() {
		return AssetManager([](const DecodedImage&) { return 0; });
	}

	// 1x1 PNG（69バイト）
	const uint8_t kPng1x1[] = {
		0x89,0x50,0x4E,0x47,0x0D,0x0A,0x1A,0x0A,0x00,0x00,0x00,0x0D,
		0x49,0x48,0x44,0x52,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x01,
		0x08,0x02,0x00,0x00,0x00,0x90,0x77,0x53,0xDE,0x00,0x00,0x00,
		0x0C,0x49,0x44,0x41,0x54,0x78,0x9C,0x63,0xF8,0xCF,0xC0,0x00,
		0x00,0x03,0x01,0x01,0x00,0xC9,0xFE,0x92,0xEF,0x00,0x00,0x00,
		0x00,0x49,0x45,0x4E,0x44,0xAE,0x42,0x60,0x82
	};
}

// ============================================================
// ImageDecoder（層1）の境界
// ============================================================

// 空入力（nullptr / size 0）→ 失敗し、結果は空
TEST(ImageDecoder, EmptyInput_ReturnsFalse) {
	DecodedImage img;
	EXPECT_FALSE(DecodeImage(nullptr, 0, img));
	EXPECT_FALSE(img.IsValid());

	const uint8_t dummy[] = { 0x00 };
	EXPECT_FALSE(DecodeImage(dummy, 0, img));   // size=0
}

// 壊れたバイト列（画像でない）→ 失敗、クラッシュしない
TEST(ImageDecoder, GarbageInput_ReturnsFalse) {
	const uint8_t garbage[] = { 'n','o','t',' ','a','n',' ','i','m','g' };
	DecodedImage img;
	EXPECT_FALSE(DecodeImage(garbage, sizeof(garbage), img));
	EXPECT_FALSE(img.IsValid());
}

// 正常な画像 → デコード成功、サイズが取れる
TEST(ImageDecoder, ValidPng_Decodes) {
	DecodedImage img;
	ASSERT_TRUE(DecodeImage(kPng1x1, sizeof(kPng1x1), img));
	EXPECT_EQ(img.width, 1);
	EXPECT_EQ(img.height, 1);
	EXPECT_EQ(img.pixels.size(), 1u * 1u * 4u);   // RGBA8
}

// ============================================================
// AssetManager（層3）の境界
// ============================================================

// 空の identity → 無効ハンドル、登録されない
TEST(AssetBoundary, EmptyIdentity_ReturnsInvalid) {
	AssetManager m = MakeManagerOK();
	int h = m.Load("", kPng1x1, sizeof(kPng1x1));
	EXPECT_EQ(h, kInvalidAsset);
	EXPECT_EQ(m.Count(), 0);
}

// 壊れたデータ → デコード失敗で無効ハンドル、登録されない
TEST(AssetBoundary, GarbageData_ReturnsInvalid) {
	AssetManager m = MakeManagerOK();
	const uint8_t garbage[] = { 1,2,3,4,5 };
	int h = m.Load("bad.png", garbage, sizeof(garbage));
	EXPECT_EQ(h, kInvalidAsset);
	EXPECT_EQ(m.Count(), 0);
}

// 正常ロード → 有効ハンドル、Count=1、GPU識別子が取れる
TEST(AssetBoundary, ValidLoad_IssuesHandle) {
	AssetManager m = MakeManagerOK();
	int h = m.Load("a.png", kPng1x1, sizeof(kPng1x1));
	EXPECT_NE(h, kInvalidAsset);
	EXPECT_TRUE(m.IsValid(h));
	EXPECT_EQ(m.Count(), 1);
	EXPECT_EQ(m.GpuIdOf(h), 42);   // ダミーが返した値
}

// 同じ identity を二重ロード → 同じハンドルが返り、二重登録されない
TEST(AssetBoundary, DuplicateLoad_ReturnsSameHandle) {
	AssetManager m = MakeManagerOK();
	int h1 = m.Load("same.png", kPng1x1, sizeof(kPng1x1));
	int h2 = m.Load("same.png", kPng1x1, sizeof(kPng1x1));
	EXPECT_EQ(h1, h2);
	EXPECT_EQ(m.Count(), 1);       // 1枚のまま
}

// 違う identity は別ハンドル
TEST(AssetBoundary, DifferentIdentity_DifferentHandle) {
	AssetManager m = MakeManagerOK();
	int h1 = m.Load("a.png", kPng1x1, sizeof(kPng1x1));
	int h2 = m.Load("b.png", kPng1x1, sizeof(kPng1x1));
	EXPECT_NE(h1, h2);
	EXPECT_EQ(m.Count(), 2);
}

// アップロード失敗 → 無効ハンドル、登録されない
TEST(AssetBoundary, UploadFails_ReturnsInvalid) {
	AssetManager m = MakeManagerFailUpload();
	int h = m.Load("a.png", kPng1x1, sizeof(kPng1x1));
	EXPECT_EQ(h, kInvalidAsset);
	EXPECT_EQ(m.Count(), 0);
}

// 存在しないハンドルをUnload → 何も起きない、Count不変
TEST(AssetBoundary, UnloadNonexistent_DoesNothing) {
	AssetManager m = MakeManagerOK();
	m.Load("a.png", kPng1x1, sizeof(kPng1x1));
	EXPECT_EQ(m.Count(), 1);
	m.Unload(99999);
	EXPECT_EQ(m.Count(), 1);
}

// 正常なUnload → 消える、以後そのハンドルは無効
TEST(AssetBoundary, ValidUnload_Removes) {
	AssetManager m = MakeManagerOK();
	int h = m.Load("a.png", kPng1x1, sizeof(kPng1x1));
	EXPECT_TRUE(m.IsValid(h));
	m.Unload(h);
	EXPECT_FALSE(m.IsValid(h));
	EXPECT_EQ(m.Count(), 0);
	EXPECT_EQ(m.GpuIdOf(h), 0);   // 解放後は0
}

// 空の台帳でUnload → 落ちない
TEST(AssetBoundary, UnloadOnEmpty_DoesNotCrash) {
	AssetManager m = MakeManagerOK();
	m.Unload(1);
	EXPECT_EQ(m.Count(), 0);
}

// 無効ハンドルへの問い合わせ → 落ちず、無効/0を返す
TEST(AssetBoundary, QueryInvalidHandle_SafeDefaults) {
	AssetManager m = MakeManagerOK();
	EXPECT_FALSE(m.IsValid(12345));
	EXPECT_EQ(m.GpuIdOf(12345), 0);
	EXPECT_FALSE(m.IsValid(kInvalidAsset));
	EXPECT_EQ(m.GpuIdOf(kInvalidAsset), 0);
}

// ============================================================
// アニメ情報の保持（frameCount / delays）
// ============================================================

// 静止画をロード → frameCount=1, delays空（デフォルト）
TEST(AssetAnim, StaticImage_DefaultsFrameInfo) {
	AssetManager m = MakeManagerOK();
	int h = m.Load("static.png", kPng1x1, sizeof(kPng1x1));
	ASSERT_NE(h, kInvalidAsset);
	EXPECT_EQ(m.FrameCountOf(h), 1);
	EXPECT_TRUE(m.DelaysOf(h).empty());
}

// 無効ハンドルの問い合わせ → 安全なデフォルト（frameCount=1, 空）
TEST(AssetAnim, InvalidHandle_SafeDefaults) {
	AssetManager m = MakeManagerOK();
	EXPECT_EQ(m.FrameCountOf(99999), 1);
	EXPECT_TRUE(m.DelaysOf(99999).empty());
}

// スプライト読み込みの引数検証（無効な分割数は弾く）
TEST(AssetAnim, SpriteSheet_InvalidCols_ReturnsInvalid) {
	AssetManager m = MakeManagerOK();
	// 実ファイルは無くても、cols/rows<=0 は読み込み前に弾かれる
	EXPECT_EQ(m.LoadSpriteSheetW(L"nonexistent.png", 0, 0), kInvalidAsset);
	EXPECT_EQ(m.LoadSpriteSheetW(L"nonexistent.png", -1, 5), kInvalidAsset);
}
