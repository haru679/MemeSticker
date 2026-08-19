//============================================================
// SpriteSheet
//   1枚の画像を cols×rows の格子で区切り、N番目のコマ矩形を返す。
//   純粋な計算のみ（GPU・ファイル不要）。
//   コマは左上から右へ、行末で次の行へ進む順で番号付け。
//============================================================
#pragma once
#include <windows.h>   // RECT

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

private:
	int m_imgW, m_imgH;   // 元画像のサイズ
	int m_cols, m_rows;   // 格子の分割数
};
