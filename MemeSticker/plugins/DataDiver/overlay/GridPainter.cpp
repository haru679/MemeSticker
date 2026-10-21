#include "GridPainter.h"
#include "../desktop/CrackView.h"
#include <cstdio>

namespace GridPainter {

using namespace Look;

const float kHolo[3] = { 0.02f, 0.09f, 0.13f };
const float kFits[3] = { 0.3f, 1.0f, 0.55f };

void Frame(const Pen& p, const Rc& r, const float* c, float a, int t) {
	p.Fill(Rc{ r.l, r.t, r.r, r.t + t }, c, a);
	p.Fill(Rc{ r.l, r.b - t, r.r, r.b }, c, a);
	p.Fill(Rc{ r.l, r.t, r.l + t, r.b }, c, a);
	p.Fill(Rc{ r.r - t, r.t, r.r, r.b }, c, a);
}

void Window(const Pen& p, const Rc& f, int titleH, const char* title, const Rc& close) {
	const int titleB = f.t + titleH;
	p.Fill(f, kHolo, 0.90f);
	Frame(p, f, kAccent, 0.85f, 2);
	p.Fill(Rc{ f.l + 2, f.t + 2, f.r - 2, titleB }, kAccent, 0.16f);
	p.Fill(Rc{ f.l + 2, titleB, f.r - 2, titleB + 1 }, kAccent, 0.6f);
	p.Text(title, f.l + 12, f.t + (titleH - p.TextH()) / 2 + 1, kInk);
	if (close.r > close.l) {
		p.Fill(close, kAccent, p.Hover(close) ? 0.3f : 0.12f);
		// × は文字ではなく点で描く（フォントに左右されず真ん中に収まる）
		const int n = 10, x0 = (close.l + close.r) / 2 - n / 2, y0 = (close.t + close.b) / 2 - n / 2;
		for (int i = 0; i < n; ++i) {
			p.Fill(Rc{ x0 + i, y0 + i, x0 + i + 2, y0 + i + 1 }, kInk);
			p.Fill(Rc{ x0 + n - 2 - i, y0 + i, x0 + n - i, y0 + i + 1 }, kInk);
		}
	}
}

void Scanlines(const Pen& p, const Rc& a) {
	for (int y = a.t; y < a.b; y += 3) p.Fill(Rc{ a.l, y, a.r, y + 1 }, kBlack, 0.10f);
}

void Button(const Pen& p, const Rc& r, const char* label, bool enabled, const float* tint) {
	const bool hot = enabled && p.Hover(r);
	p.Fill(r, tint, hot ? 0.28f : 0.14f);
	Frame(p, r, tint, enabled ? 0.8f : 0.3f);
	p.TextCenter(label, r, enabled ? kInk : kDim, enabled ? 1.0f : 0.5f);
}

void Trash(const Pen& p, const Rc& r, const Hold& held) {
	const bool hit = held.active && r.In(p.mx, p.my) && !held.item.locked;
	p.Fill(r, kRed, hit ? 0.45f : 0.12f);
	Frame(p, r, kRed, held.active ? 0.9f : 0.5f);
	// 箱の絵（ふたと胴）と文字
	const int ix = r.l + 10, iy = r.t + 6;
	p.Fill(Rc{ ix, iy, ix + 12, iy + 2 }, kInk, 0.9f);
	p.Fill(Rc{ ix + 4, iy - 2, ix + 8, iy }, kInk, 0.9f);
	p.Fill(Rc{ ix + 1, iy + 3, ix + 11, iy + 14 }, kInk, 0.9f);
	for (int k = 0; k < 3; ++k) p.Fill(Rc{ ix + 3 + k * 3, iy + 5, ix + 4 + k * 3, iy + 12 }, kHolo, 1.0f);
	p.Text("ゴミ箱", ix + 18, (r.t + r.b - p.TextH()) / 2, kInk);
}

void GridBase(const Pen& p, const Rc& g, int w, int h) {
	p.Fill(g, kBlack, 0.35f);
	for (int x = 0; x <= w; ++x) p.Fill(Rc{ g.l + x * kCell, g.t, g.l + x * kCell + 1, g.b }, kAccent, 0.16f);
	for (int y = 0; y <= h; ++y) p.Fill(Rc{ g.l, g.t + y * kCell, g.r, g.t + y * kCell + 1 }, kAccent, 0.16f);
	Frame(p, Rc{ g.l - 1, g.t - 1, g.r + 2, g.b + 2 }, kAccent, 0.55f);
}

void Item(DDState* st, const Pen& p, const GridItem& it, int ox, int oy, float alpha, bool hot) {
	const Grid::Cells c = Grid::CellsOf(st->items, it.id, it.rot);
	float a[3], b[3];
	CrackView::RarityColors(st, it.rarity, a, b);
	const float* edge = hot ? kWhite : a;
	int labelX = -1, labelY = -1;
	for (int y = 0; y < c.h; ++y)
		for (int x = 0; x < c.w; ++x) {
			if (!c.At(x, y)) continue;
			const int l = ox + x * kCell, t = oy + y * kCell;
			// 隣も同じ素材なら、間の網目の線まで塗って1つの塊に見せる
			const Rc body{ l + (c.At(x - 1, y) ? 0 : 1), t + (c.At(x, y - 1) ? 0 : 1), l + kCell, t + kCell };
			p.Fill(body, a, 0.30f * alpha);
			p.Fill(body, kBlack, 0.25f * alpha);
			// 外側の辺だけ縁取る
			if (!c.At(x, y - 1)) p.Fill(Rc{ l + 1, t + 1, l + kCell, t + 3 }, edge, 0.95f * alpha);
			if (!c.At(x, y + 1)) p.Fill(Rc{ l + 1, t + kCell - 2, l + kCell, t + kCell }, edge, 0.95f * alpha);
			if (!c.At(x - 1, y)) p.Fill(Rc{ l + 1, t + 1, l + 3, t + kCell }, edge, 0.95f * alpha);
			if (!c.At(x + 1, y)) p.Fill(Rc{ l + kCell - 2, t + 1, l + kCell, t + kCell }, edge, 0.95f * alpha);
			if (labelX < 0) { labelX = l; labelY = t; }
		}
	if (labelX < 0) return;
	char ext[24];
	snprintf(ext, sizeof(ext), ".%s", it.id.c_str());
	p.Text(ext, labelX + (kCell - p.TextW(ext)) / 2 + 1, labelY + 5, kInk, alpha);
	// レア度：拡張子の下に小さな点
	const int dots = it.rarity, dw = 4, gap = 2;
	const int dx = labelX + (kCell - (dots * dw + (dots - 1) * gap)) / 2 + 1;
	for (int i = 0; i < dots; ++i) p.Fill(Rc{ dx + i * (dw + gap), labelY + kCell - 9, dx + i * (dw + gap) + dw, labelY + kCell - 5 }, b, alpha);
	// 鍵：右上に小さな錠（輪と胴）
	if (it.locked) {
		int rx = ox;
		for (int x = c.w - 1; x >= 0; --x) if (c.At(x, 0)) { rx = ox + x * kCell; break; }
		const int lx = rx + kCell - 13, ly = oy + 4;
		p.Fill(Rc{ lx + 2, ly, lx + 7, ly + 1 }, kWhite, alpha);
		p.Fill(Rc{ lx + 1, ly + 1, lx + 2, ly + 4 }, kWhite, alpha);
		p.Fill(Rc{ lx + 7, ly + 1, lx + 8, ly + 4 }, kWhite, alpha);
		p.Fill(Rc{ lx, ly + 4, lx + 9, ly + 10 }, kWhite, alpha);
		p.Fill(Rc{ lx + 4, ly + 6, lx + 5, ly + 8 }, kBlack, alpha);
	}
}

void Items(DDState* st, const Pen& p, const StashGrid& g, const Rc& at, int hotIndex) {
	for (int i = 0; i < (int)g.items.size(); ++i) {
		const GridItem& it = g.items[(size_t)i];
		Item(st, p, it, at.l + it.x * kCell, at.t + it.y * kCell, 1.0f, i == hotIndex);
	}
}

void DropPreview(DDState* st, const Pen& p, const StashGrid& g, const Rc& at, const GridItem& it, int tx, int ty) {
	const bool ok = Grid::Fits(g, st->items, it.id, it.rot, tx, ty);
	const Grid::Cells c = Grid::CellsOf(st->items, it.id, it.rot);
	for (int y = 0; y < c.h; ++y)
		for (int x = 0; x < c.w; ++x) {
			if (!c.At(x, y)) continue;
			const int gx = tx + x, gy = ty + y;
			if (gx < 0 || gy < 0 || gx >= g.w || gy >= g.h) continue;
			p.Fill(Rc{ at.l + gx * kCell + 1, at.t + gy * kCell + 1, at.l + (gx + 1) * kCell, at.t + (gy + 1) * kCell },
				ok ? kFits : kRed, 0.35f);
		}
}

bool Pick(DDState* st, StashGrid& g, const Rc& at, int source, int x, int y, Hold& h) {
	int cx = 0, cy = 0;
	if (!CellIn(at, x, y, cx, cy)) return false;
	const int idx = Grid::ItemAt(g, st->items, cx, cy);
	if (idx < 0) return false;
	GridItem it;
	Grid::Remove(g, idx, &it);
	h.active = true;
	h.item = it;
	h.from = it;
	h.source = source;
	h.grabX = x - (at.l + it.x * kCell);
	h.grabY = y - (at.t + it.y * kCell);
	return true;
}

void Rotate(DDState* st, Hold& h) {
	if (!h.active) return;
	const Grid::Cells c = Grid::CellsOf(st->items, h.item.id, h.item.rot);
	const int gx = h.grabX, gy = h.grabY;
	h.item.rot = (h.item.rot + 1) % 4;
	h.grabX = c.h * kCell - gy;
	h.grabY = gx;
}

void Return(DDState* st, StashGrid& from, Hold& h) {
	if (!h.active) return;
	if (Grid::Place(from, st->items, h.from) < 0) {
		// 元の場所が埋まっていることは無いはずだが、念のため空いている所へ
		GridItem it = h.from;
		if (Grid::FindSpot(from, st->items, it.id, it.x, it.y, it.rot)) Grid::Place(from, st->items, it);
	}
	h.active = false;
}

std::string StarsOf(int n) {
	std::string s;
	for (int i = 0; i < 5; ++i) s += (i < n) ? "★" : "☆";
	return s;
}

} // namespace GridPainter
