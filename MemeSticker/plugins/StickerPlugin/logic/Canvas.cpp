#include "Canvas.h"
#include "Library.h"
#include "Display.h"
#include "Editing.h"

//   編集中のレイアウトの物 … 押したら選ぶ。動かして離したら、必要なら基準を付け替える
//   それ以外の物           … 動かさずに離したらクリック（開く物があれば開く）
//   どちらも、離した後に重なり順を並びどおりに戻す（基盤で掴むと手前に出るため）
// カーソルの下の一番手前の物
static bool ItemUnderCursor(StickerState* st, int& li, int& ii) {
	for (int l = (int)st->layouts.size() - 1; l >= 0; --l) {
		const Layout& L = st->layouts[l];
		for (int i = (int)L.items.size() - 1; i >= 0; --i) {
			const Item& it = L.items[i];
			if (!it.hostId) continue;
			int lx = 0, ly = 0;
			const bool inside = st->host->input->GetCursorLocal
				&& st->host->input->GetCursorLocal(st->host->host, it.hostId, &lx, &ly) != 0;
			if (!inside) continue;
			if (st->host->surface->IsTopmostAt && st->host->surface->IsTopmostAt(st->host->host, it.hostId) == 0) continue;
			li = l; ii = i;
			return true;
		}
	}
	return false;
}

static bool FindByHostId(StickerState* st, int hostId, int& li, int& ii) {
	for (int l = 0; l < (int)st->layouts.size(); ++l)
		for (int i = 0; i < (int)st->layouts[l].items.size(); ++i)
			if (st->layouts[l].items[i].hostId == hostId) { li = l; ii = i; return true; }
	return false;
}

void UpdateCanvas(StickerState* st, bool pressed, bool released) {
	if (pressed) {
		st->pressHostId = 0;
		int li = -1, ii = -1;
		if (ItemUnderCursor(st, li, ii)) {
			Item& it = st->layouts[li].items[ii];
			SyncItem(st, it);
			st->pressHostId = it.hostId;
			st->pressPl = it.pl;
			if (li == st->editLayout) {
				SelectItem(st, ii);
				st->itemList.scroll = 0;
				const int row = ItemToRow(st->layouts[li], ii);
				const int vis = st->itemList.VisibleRows();
				if (row >= vis) st->itemList.scroll = row - vis + 1;   // 選んだ行が見えるように
			}
		}
	}
	if (!released || !st->pressHostId) return;

	int li = -1, ii = -1;
	const int pressed_ = st->pressHostId;
	st->pressHostId = 0;
	if (!FindByHostId(st, pressed_, li, ii)) return;
	Layout& L = st->layouts[li];
	Item& it = L.items[ii];
	SyncItem(st, it);
	const Placement& a = st->pressPl;
	const bool moved = it.pl.offX != a.offX || it.pl.offY != a.offY || it.pl.anchor != a.anchor;
	if (IsEditing(st, L)) {
		if (moved) {
			L.dirty = true;
			if (st->autoAnchor && st->selItem == ii) SnapSelected(st);   // 動かした時だけ、近い基準に付け替える
		}
	}
	else if (!moved && it.interact != kNoTouch) {
		int l2 = -1, i2 = -1;   // 離した時もその物の上にいる時だけ（外へ逃がせばやめられる）
		if (ItemUnderCursor(st, l2, i2) && l2 == li && i2 == ii) RunAction(st, st->stickers[it.sticker]);
	}
	ApplyOrderAll(st);
}
