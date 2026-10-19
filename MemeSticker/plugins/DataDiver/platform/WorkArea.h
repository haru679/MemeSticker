//============================================================
// WorkArea — 作業領域（画面からタスクバーを除いた範囲）
//
//   亀裂がタスクバーに重ならないように、出現場所を決める時に避け、置く時にも内側へ寄せる。
//   座標はオーバーレイと同じ（メインのモニターの左上が 0,0）。
//============================================================
#pragma once
#include <windows.h>

namespace WorkArea {

// 作業領域（ピクセル）。取れなければ画面全体
inline RECT Get(int screenW, int screenH) {
	RECT rc{ 0, 0, screenW, screenH };
	RECT wa{};
	if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0) && wa.right > wa.left && wa.bottom > wa.top)
		rc = wa;
	return rc;
}

// 矩形 r を作業領域の内側へ寄せる（はみ出した分だけずらす）
inline void Clamp(RECT& r, const RECT& wa) {
	const LONG w = r.right - r.left, h = r.bottom - r.top;
	if (r.left < wa.left)     { r.left = wa.left;     r.right = r.left + w; }
	if (r.right > wa.right)   { r.right = wa.right;   r.left = r.right - w; }
	if (r.top < wa.top)       { r.top = wa.top;       r.bottom = r.top + h; }
	if (r.bottom > wa.bottom) { r.bottom = wa.bottom; r.top = r.bottom - h; }
}

} // namespace WorkArea
