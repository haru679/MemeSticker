#pragma once
#include <windows.h>
#include "Placement.h"   // sdk のデータ型を使う

//============================================================
// Placement ⇔ 絶対RECT の変換（純関数）。
//   reference（基準矩形）を差し替えることで、同じ計算を
//   ・画面配置    reference=モニタ矩形
//   ・サーフェス内 reference=サーフェスの絶対矩形
//   の両方に使い回す。変換はホスト専用（DLLは型だけ渡す）。
//============================================================

// 純関数：Placement と「基準矩形」から絶対RECTを作る。
// reference は任意の基準矩形。モニタ矩形を渡せば画面配置、サーフェス矩形を
// 渡せばサーフェス内配置になる（同じ計算を基準違いで使い回す）。
// 中で GetSystemMetrics 等を呼ばない ＝ 基準を差し替え可能にする肝。
constexpr RECT resolveToAbsolute(const Placement& p, const RECT& reference) {
	const LONG L = reference.left, T = reference.top;
	const LONG R = reference.right, B = reference.bottom;

	LONG x = 0, y = 0;   // 返すのは常に「左上」絶対座標
	switch (p.anchor) {
	case Anchor::TopLeft:     x = L + p.offX;        y = T + p.offY;        break;
	case Anchor::TopRight:    x = R - p.offX - p.w;  y = T + p.offY;        break;
	case Anchor::BottomLeft:  x = L + p.offX;        y = B - p.offY - p.h;  break;
	case Anchor::BottomRight: x = R - p.offX - p.w;  y = B - p.offY - p.h;  break;
	}
	return RECT{ x, y, x + p.w, y + p.h };
}

// 逆変換：ドラッグで落ちた絶対RECTを、今のアンカー基準のオフセットに戻す。
// アンカーは変えず offX/offY と w/h を更新する。
constexpr Placement placementFromAbsolute(const RECT& abs, Anchor anchor, const RECT& reference) {
	const LONG L = reference.left, T = reference.top;
	const LONG R = reference.right, B = reference.bottom;

	Placement p{};
	p.anchor = anchor;
	p.w = abs.right - abs.left;
	p.h = abs.bottom - abs.top;
	switch (anchor) {
	case Anchor::TopLeft:     p.offX = abs.left - L;    p.offY = abs.top - T;     break;
	case Anchor::TopRight:    p.offX = R - abs.right;   p.offY = abs.top - T;     break;
	case Anchor::BottomLeft:  p.offX = abs.left - L;    p.offY = B - abs.bottom;  break;
	case Anchor::BottomRight: p.offX = R - abs.right;   p.offY = B - abs.bottom;  break;
	}
	return p;
}

// [コンパイル時チェック] 右下アンカー(80,80)・幅280を、基準矩形1920x1080に
// 解決すると右端が1840になるはず。違えばビルドを止める（角の計算ミス検出）。
static_assert(resolveToAbsolute(Placement{ Anchor::BottomRight, 80, 80, 280, 180 },
	RECT{ 0, 0, 1920, 1080 }).right == 1840);