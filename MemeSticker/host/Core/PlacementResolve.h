#pragma once
#include <windows.h>
#include "Placement.h"   // sdk のデータ型を使う

//============================================================
// Placement ⇔ 絶対RECT の変換（純関数）。
//   reference（基準矩形）を差し替えることで、同じ計算を
//   ・画面配置    reference=モニタ矩形
//   ・サーフェス内 reference=サーフェスの絶対矩形
//   の両方に使い回す。変換はホスト専用（DLLは型だけ渡す）。
//
//   9アンカーは「横の基準」と「縦の基準」の組み合わせで表せるので、
//   9通りを並べずに軸ごとへ分解して扱う（追加時の書き漏らしを防ぐ）。
//============================================================

// 1軸ぶんの基準：手前寄せ / 中央 / 奥寄せ
enum class AxisMode { Near, Center, Far };

constexpr AxisMode horizontalOf(Anchor a) {
	switch (a) {
	case Anchor::TopLeft:   case Anchor::MiddleLeft:   case Anchor::BottomLeft:   return AxisMode::Near;
	case Anchor::TopCenter: case Anchor::Center:       case Anchor::BottomCenter: return AxisMode::Center;
	default:                                                                      return AxisMode::Far;
	}
}
constexpr AxisMode verticalOf(Anchor a) {
	switch (a) {
	case Anchor::TopLeft:    case Anchor::TopCenter:    case Anchor::TopRight:    return AxisMode::Near;
	case Anchor::MiddleLeft: case Anchor::Center:       case Anchor::MiddleRight: return AxisMode::Center;
	default:                                                                      return AxisMode::Far;
	}
}

// 1軸ぶんの絶対座標を求める。
//   Near   … 手前の辺から offset だけ内側
//   Center … 中心から offset だけずらす（0で中央揃え）
//   Far    … 奥の辺から offset だけ内側（大きさぶん手前に置く）
constexpr LONG resolveAxis(AxisMode mode, LONG nearEdge, LONG farEdge, int offset, int size) {
	switch (mode) {
	case AxisMode::Near:   return nearEdge + offset;
	case AxisMode::Center: return nearEdge + (farEdge - nearEdge - size) / 2 + offset;
	default:               return farEdge - offset - size;
	}
}

// 純関数：Placement と「基準矩形」から絶対RECTを作る。
// reference は任意の基準矩形。モニタ矩形を渡せば画面配置、サーフェス矩形を
// 渡せばサーフェス内配置になる（同じ計算を基準違いで使い回す）。
// 中で GetSystemMetrics 等を呼ばない ＝ 基準を差し替え可能にする肝。
constexpr RECT resolveToAbsolute(const Placement& p, const RECT& reference) {
	const LONG x = resolveAxis(horizontalOf(p.anchor), reference.left, reference.right, p.offX, p.w);
	const LONG y = resolveAxis(verticalOf(p.anchor), reference.top, reference.bottom, p.offY, p.h);
	return RECT{ x, y, x + p.w, y + p.h };
}

// 1軸ぶんの逆変換：絶対座標から、そのアンカー基準のオフセットへ戻す。
constexpr int offsetFromAxis(AxisMode mode, LONG nearEdge, LONG farEdge, LONG pos, int size) {
	switch (mode) {
	case AxisMode::Near:   return (int)(pos - nearEdge);
	case AxisMode::Center: return (int)(pos - (nearEdge + (farEdge - nearEdge - size) / 2));
	default:               return (int)(farEdge - pos - size);
	}
}

// 逆変換：ドラッグで落ちた絶対RECTを、今のアンカー基準のオフセットに戻す。
// アンカーは変えず offX/offY と w/h を更新する。
constexpr Placement placementFromAbsolute(const RECT& abs, Anchor anchor, const RECT& reference) {
	Placement p{};
	p.anchor = anchor;
	p.w = abs.right - abs.left;
	p.h = abs.bottom - abs.top;
	p.offX = offsetFromAxis(horizontalOf(anchor), reference.left, reference.right, abs.left, p.w);
	p.offY = offsetFromAxis(verticalOf(anchor), reference.top, reference.bottom, abs.top, p.h);
	return p;
}

// カーソルの絶対座標をサーフェスのローカル座標へ直す。
// 戻り値は矩形の内側か（ピクセル単位は各サーフェスの OnHitTest の担当）。
constexpr bool cursorToLocal(const Placement& p, const RECT& reference,
	int cx, int cy, int& lx, int& ly) {
	const RECT abs = resolveToAbsolute(p, reference);
	lx = cx - (int)abs.left;
	ly = cy - (int)abs.top;
	return lx >= 0 && ly >= 0 && lx < p.w && ly < p.h;
}

// [コンパイル時チェック] 角・中央それぞれの計算が合っているか。違えばビルドを止める。
// 右下アンカー(80,80)・幅280 → 右端は 1920-80 = 1840
static_assert(resolveToAbsolute(Placement{ Anchor::BottomRight, 80, 80, 280, 180 },
	RECT{ 0, 0, 1920, 1080 }).right == 1840);
// 中央アンカー(0,0)・幅280 → 左端は (1920-280)/2 = 820
static_assert(resolveToAbsolute(Placement{ Anchor::Center, 0, 0, 280, 180 },
	RECT{ 0, 0, 1920, 1080 }).left == 820);
// 上辺中央(0,20)・高さ180 → 上端は 20
static_assert(resolveToAbsolute(Placement{ Anchor::TopCenter, 0, 20, 280, 180 },
	RECT{ 0, 0, 1920, 1080 }).top == 20);
