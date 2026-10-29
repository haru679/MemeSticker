//============================================================
// SurfaceDrag — デスクトップに置く物（ウィジェット・お店）を、自分で動かして置き場所を覚える
//
//   基盤のドラッグは使わない（ボタンを押してそのまま動かすと、物ごと動いてしまうため）。
//   掴んだ所からのずれだけ動かし、離した時に近い基準（9方向）へ付け替えて記録する。
//   見た目の位置は変えずに基準だけ選び直すので、解像度が変わっても同じ隅に残る。
//============================================================
#pragma once
#include "../DDState.h"

namespace SurfaceDrag {

// 基準を変えずに、見た目の位置を dx,dy だけ動かす（右・下の基準は内側へのずれなので向きが逆）
inline Placement MovedBy(Placement p, int dx, int dy) {
	const bool right = p.anchor == Anchor::TopRight || p.anchor == Anchor::MiddleRight || p.anchor == Anchor::BottomRight;
	const bool bottom = p.anchor == Anchor::BottomLeft || p.anchor == Anchor::BottomCenter || p.anchor == Anchor::BottomRight;
	p.offX += right ? -dx : dx;
	p.offY += bottom ? -dy : dy;
	return p;
}

// 掴んでいる間：カーソルに付いて動かす（OnUpdate から）
inline void Follow(const HostApi* h, int surfaceId, int grabX, int grabY) {
	int x = 0, y = 0;
	h->input->GetCursorLocal(h->host, surfaceId, &x, &y);   // 外にいても座標は返る
	Placement now{};
	if ((x != grabX || y != grabY) && h->surface->GetSurfaceRect(h->host, surfaceId, &now))
		h->surface->MoveSurface(h->host, surfaceId, MovedBy(now, x - grabX, y - grabY));
}

// 今の場所を、近い基準へ付け替えて pos に記録する。記録が変わったら true（呼び出し側で設定を保存する）
inline bool Record(const HostApi* h, int surfaceId, PanelPosition& pos, const Placement& def) {
	if (surfaceId < 0 || !h->surface->GetSurfaceRect || !h->surface->SnapPlacement) return false;
	Placement now{}, snapped{};
	if (!h->surface->GetSurfaceRect(h->host, surfaceId, &now)) return false;
	if (!h->surface->SnapPlacement(h->host, now, &snapped)) return false;
	const Placement cur = pos.custom
		? Placement{ (Anchor)pos.anchor, pos.offX, pos.offY, now.w, now.h }
		: def;
	if (snapped.anchor == cur.anchor && snapped.offX == cur.offX && snapped.offY == cur.offY) return false;
	pos.custom = true;
	pos.anchor = (int)snapped.anchor;
	pos.offX = snapped.offX;
	pos.offY = snapped.offY;
	h->surface->MoveSurface(h->host, surfaceId, snapped);   // 付け替えた基準で持ち直す（見た目は同じ）
	return true;
}

// 記録した場所（無ければ既定）
inline Placement PlacementOf(const PanelPosition& pos, Placement def) {
	if (pos.custom) { def.anchor = (Anchor)pos.anchor; def.offX = pos.offX; def.offY = pos.offY; }
	return def;
}

} // namespace SurfaceDrag
