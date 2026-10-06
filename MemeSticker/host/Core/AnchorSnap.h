//============================================================
// AnchorSnap — 置き場所の基準（9方向の Anchor）を選び直す計算（基盤側）
//
//   画面を縦横3つずつに区切り、矩形の中心がある区画の Anchor を選ぶ。
//   見た目の位置は変えずに、基準とずらし量だけを付け替える。右下に置いたものは
//   右下基準になるので、解像度が変わっても右下に残る。
//
//   画面座標への変換（PlacementResolve.h）を使うので、基盤の中だけで使う。
//   プラグインは窓口（HostApi::SnapPlacement）を通して同じ計算を頼む
//   （座標の変換は基盤の責務、という決まりを保つ）。
//   純粋な計算だけなので、単体で検証できる。
//============================================================
#pragma once
#include <windows.h>
#include "Placement.h"
#include "PlacementResolve.h"

// 絶対座標の矩形から、中心がある区画の Anchor を選ぶ（画面を縦横3つずつに区切る）
inline Anchor NearestAnchor(const RECT& abs, const RECT& monitor)
{
	const LONG w = monitor.right - monitor.left;
	const LONG h = monitor.bottom - monitor.top;
	const LONG cx = (abs.left + abs.right) / 2 - monitor.left;
	const LONG cy = (abs.top + abs.bottom) / 2 - monitor.top;
	const int col = (w > 0) ? (cx * 3 < w ? 0 : (cx * 3 < w * 2 ? 1 : 2)) : 0;
	const int row = (h > 0) ? (cy * 3 < h ? 0 : (cy * 3 < h * 2 ? 1 : 2)) : 0;
	static const Anchor table[3][3] = {
		{ Anchor::TopLeft,    Anchor::TopCenter,    Anchor::TopRight },
		{ Anchor::MiddleLeft, Anchor::Center,       Anchor::MiddleRight },
		{ Anchor::BottomLeft, Anchor::BottomCenter, Anchor::BottomRight },
	};
	return table[row][col];
}

inline const char* AnchorName(Anchor a)
{
	switch (a) {
	case Anchor::TopLeft:      return "左上";
	case Anchor::TopCenter:    return "上";
	case Anchor::TopRight:     return "右上";
	case Anchor::MiddleLeft:   return "左";
	case Anchor::Center:       return "中央";
	case Anchor::MiddleRight:  return "右";
	case Anchor::BottomLeft:   return "左下";
	case Anchor::BottomCenter: return "下";
	case Anchor::BottomRight:  return "右下";
	default:                   return "?";
	}
}

// 見た目の位置は変えずに、近い方向の基準に付け替えた置き場所を返す（大きさはそのまま）
inline Placement ReanchorPlacement(const Placement& p, const RECT& monitor)
{
	const RECT abs = resolveToAbsolute(p, monitor);
	return placementFromAbsolute(abs, NearestAnchor(abs, monitor), monitor);
}
