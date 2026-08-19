//============================================================
// ImageDecoder
//   画像バイト列 → ピクセル(RGBA8) ＋ 幅・高さ。stb_image を使う。
//   GPUに触れず、ファイル読み込みもしない純粋な変換。
//   （ファイル→バイト列は別層。純粋に保つとテストがファイル不要になる）
//============================================================
#pragma once
#include <vector>
#include <cstdint>

struct DecodedImage {
	std::vector<uint8_t> pixels;   // width*height*4 バイト（RGBA8）
	int width = 0;
	int height = 0;

	bool IsValid() const { return width > 0 && height > 0 && !pixels.empty(); }
};

// 成功時 outImage に結果を入れて true。失敗時は空のまま false。
// 静止画1枚のみ（GIF・スプライトは後続）。
bool DecodeImage(const uint8_t* data, size_t size, DecodedImage& outImage);
