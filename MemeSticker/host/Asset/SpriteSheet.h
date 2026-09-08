//============================================================
// SpriteSheet
//   1枚の画像を cols×rows の格子で区切り、N番目のコマ矩形を返す。
//   純粋な計算のみ（GPU・ファイル不要）。
//   コマは左上から右へ、行末で次の行へ進む順で番号付け。
//============================================================
#pragma once
#include <windows.h>   // RECT
#include <vector>
#include <cstdint>

class SpriteSheet
{
public:
	// 画像サイズと分割数から構築。cols/rowsが0以下なら無効な状態になる。
	SpriteSheet(int imageWidth, int imageHeight, int cols, int rows)
		: m_imgW(imageWidth), m_imgH(imageHeight), m_cols(cols), m_rows(rows) {}

	bool IsValid() const {
		return m_imgW > 0 && m_imgH > 0 && m_cols > 0 && m_rows > 0;
	}

	int FrameCount() const {
		return IsValid() ? m_cols * m_rows : 0;
	}

	// index番目のコマ矩形（画像内のピクセル座標）。
	// 無効なindexや無効な状態なら空矩形{0,0,0,0}を返す（クラッシュしない）。
	RECT FrameRect(int index) const {
		if (!IsValid() || index < 0 || index >= FrameCount()) {
			return RECT{ 0, 0, 0, 0 };
		}
		int fw = m_imgW / m_cols;   // 1コマの幅
		int fh = m_imgH / m_rows;   // 1コマの高さ
		int col = index % m_cols;
		int row = index / m_cols;
		int x = col * fw;
		int y = row * fh;
		return RECT{ x, y, x + fw, y + fh };
	}

	int FrameWidth()  const { return IsValid() ? m_imgW / m_cols : 0; }
	int FrameHeight() const { return IsValid() ? m_imgH / m_rows : 0; }

	// 元画像のRGBA8ピクセル(m_imgW*m_imgH*4)を、コマ順に連続させたバッファへ切り出す。
	// 各コマは FrameWidth*FrameHeight*4 バイトで、コマ0,1,2... と並ぶ。
	// テクスチャ配列(CreateTextureArray)にそのまま渡せる形。
	// 元データが期待サイズと違う・無効状態なら空を返す。
	std::vector<uint8_t> ExtractFrames(const std::vector<uint8_t>& srcRGBA) const {
		if (!IsValid()) return {};
		if (srcRGBA.size() != (size_t)m_imgW * m_imgH * 4) return {};   // サイズ不一致は空

		const int fw = FrameWidth();
		const int fh = FrameHeight();
		const int n = FrameCount();
		std::vector<uint8_t> out((size_t)fw * fh * 4 * n);

		for (int i = 0; i < n; ++i) {
			RECT r = FrameRect(i);
			// コマiの各行を、元画像の該当位置からコピー
			for (int y = 0; y < fh; ++y) {
				const uint8_t* src = &srcRGBA[((size_t)(r.top + y) * m_imgW + r.left) * 4];
				uint8_t* dst = &out[((size_t)i * fh + y) * fw * 4];
				memcpy(dst, src, (size_t)fw * 4);
			}
		}
		return out;
	}

private:
	int m_imgW, m_imgH;   // 元画像のサイズ
	int m_cols, m_rows;   // 格子の分割数
};
