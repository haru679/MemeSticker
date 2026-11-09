//============================================================
// ImageDecoder
//   画像バイト列 → ピクセル(RGBA8) ＋ 幅・高さ ＋ コマ情報。stb_image を使う。
//   GPUに触れず、ファイル読み込みもしない純粋な変換。
//   （ファイル→バイト列は別層。純粋に保つとテストがファイル不要になる）
//
//   静止画は1コマ、GIFは複数コマ＋各コマの遅延(ms)を持つ。
//   全コマのピクセルは pixels に連続で並ぶ（1コマ = width*height*4 バイト）。
//============================================================
#pragma once
#include <vector>
#include <cstdint>

struct DecodedImage {
	std::vector<uint8_t> pixels;       // frameCount * width*height*4 バイト（全コマ連続）
	int width = 0;
	int height = 0;
	int frameCount = 1;                // 静止画=1、GIF=コマ数
	std::vector<int> frameDelaysMs;    // GIFのみ。各コマの表示時間(ms)。静止画は空
	bool premultiplied = false;        // 色にアルファを掛け済み（PremultiplyAlpha の後）

	bool IsValid() const { return width > 0 && height > 0 && frameCount >= 1 && !pixels.empty(); }

	// 1コマぶんのバイト数
	size_t FrameBytes() const { return (size_t)width * height * 4; }
};

// 成功時 outImage に結果を入れて true。失敗時は空のまま false。
// GIFなら複数コマ＋遅延、それ以外は1コマとしてデコードする。
bool DecodeImage(const uint8_t* data, size_t size, DecodedImage& outImage);

// 全コマの色にアルファを掛ける（描画とDWMの合成が、掛け済みの色を前提にしているため）。
// 大きい画像ほど重いので、別の作業で読む時はデコードと一緒にそちらで済ませる。
// 掛け済みの物には何もしない。
void PremultiplyAlpha(DecodedImage& image);
