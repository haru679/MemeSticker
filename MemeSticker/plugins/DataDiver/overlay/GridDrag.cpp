#include "GridDrag.h"
#include "GridPainter.h"
#include "StorageView.h"
#include "RestockView.h"
#include <cstdio>

namespace GridDrag {

StashGrid& GridOf(DDState* st, int source) {
	if (source == kMemory) return st->game.memory;
	if (source == kShop) return st->game.shopStock;
	return st->game.storage;
}

bool CursorScreen(const DDState* st, int& sx, int& sy) {
	const HostApi* h = st->host;
	if (!h->input->GetCursorLocal) return false;
	int x = 0, y = 0;
	if (st->storageId >= 0) { h->input->GetCursorLocal(h->host, st->storageId, &x, &y); sx = st->storX + x; sy = st->storY + y; return true; }
	if (st->restockId >= 0) { h->input->GetCursorLocal(h->host, st->restockId, &x, &y); sx = st->restX + x; sy = st->restY + y; return true; }
	return false;
}

Target TargetAt(const DDState* st) {
	Target t;
	int sx = 0, sy = 0;
	if (!CursorScreen(st, sx, sy)) return t;
	// 一番手前の窓だけが受ける（重なっていても片方だけ）
	if (RestockView::TargetAt(st, sx, sy, t)) return t;
	if (StorageView::TargetAt(st, sx, sy, t)) return t;
	return Target{};
}

void Cancel(DDState* st) {
	if (!st->held.active) return;
	GridPainter::Return(st, GridOf(st, st->held.source), st->held);
	if (st->held.source == kShop) st->restSel = (int)st->game.shopStock.items.size() - 1;
}

void Release(DDState* st) {
	GridHold& h = st->held;
	if (!h.active) return;
	const Target t = TargetAt(st);
	int sx = 0, sy = 0;
	CursorScreen(st, sx, sy);
	bool done = false;
	if (t.trash) {
		char m[128];
		if (h.item.locked) snprintf(m, sizeof(m), "鍵の付いた物は捨てられません");
		else {
			snprintf(m, sizeof(m), "捨てました：.%s %s", h.item.id.c_str(), GridPainter::StarsOf(h.item.rarity).c_str());
			h.active = false;
			done = true;
		}
		st->storMessage = m;
		st->storMessageUntilMs = st->game.playMs + 3000;
	}
	else if (t.source >= 0) {
		GridItem it = h.item;
		GridPainter::DropCell(t.grid, sx, sy, h, it.x, it.y);
		if (t.source == kShop) {
			if (h.source != kShop) ShopSim::PrepareForStock(it, st->game.priceMemo);
			it.locked = false;
		}
		else {
			ShopSim::ClearTag(it);
			if (t.source == kMemory) it.locked = false;   // 携帯メモリへ移した物は鍵を外す
		}
		done = Grid::Place(GridOf(st, t.source), st->items, it) >= 0;
		if (done) {
			h.active = false;
			if (t.source == kShop) st->restSel = (int)st->game.shopStock.items.size() - 1;   // 入れた物の値札を出す
		}
	}
	if (!done) Cancel(st);
	DDAdvanceTime(st);
	DDSaveGame(st);
	st->host->time->RequestUpdateAfter(st->host->host, 0);
}

} // namespace GridDrag
