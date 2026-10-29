#include "Display.h"
#include "../store/StickerStore.h"

int EffectiveLayer(const Layout& L, const Item& it) {
	if (L.layerMode == kLayerAllOverlay) return MS_LAYER_OVERLAY;
	if (L.layerMode == kLayerAllDesktop) return MS_LAYER_DESKTOP;
	return it.layer;
}

// 触り方と層をサーフェスに当てる。編集中は触り方に関係なく掴める（クリック無視の物も置けるように）
void ApplyAttrs(StickerState* st, const Layout& L, const Item& it) {
	if (!it.hostId) return;
	const bool drag = IsEditing(st, L) || it.interact == kDraggable;
	if (st->host->surface->SetDraggable) st->host->surface->SetDraggable(st->host->host, it.hostId, drag ? 1 : 0);
	if (st->host->surface->SetSurfaceLayer) st->host->surface->SetSurfaceLayer(st->host->host, it.hostId, EffectiveLayer(L, it));
}

void ReapplyLayout(StickerState* st, const Layout& L) {
	for (const Item& it : L.items) ApplyAttrs(st, L, it);
}

void ShowItem(StickerState* st, const Layout& L, Item& it) {
	if (it.hostId) return;
	EnsureTexture(st, st->stickers[it.sticker]);   // 画像は出す時に初めて読む
	ApplySize(st, it);
	it.localId = st->nextLocalId++;
	it.hostId = st->host->surface->CreateSurface(st->host->host, it.localId, it.pl);
	ApplyAttrs(st, L, it);
}

// 基盤の台帳にある今の位置を写し取る（ドラッグで動いた分。位置の真実は台帳）
void SyncItem(StickerState* st, Item& it) {
	if (!it.hostId || !st->host->surface->GetSurfaceRect) return;
	Placement pl{};
	if (st->host->surface->GetSurfaceRect(st->host->host, it.hostId, &pl)) it.pl = pl;
}

void HideItem(StickerState* st, Item& it) {
	if (!it.hostId) return;
	SyncItem(st, it);
	if (st->host->surface->DestroySurface) st->host->surface->DestroySurface(st->host->host, it.hostId);
	it.hostId = 0;
	it.localId = 0;
}

void BringPanel(StickerState* st, int panel) {
	if (!st->host->surface->BringToFront) return;
	st->host->surface->BringToFront(st->host->host, panel == kManager ? st->managerHostId : st->editorHostId);
	st->topPanel = panel;
}

// 重なり順を並びどおりに戻す。並び（レイアウトの順 → 各レイアウトの items の順）が正で、
// 基盤で掴んで手前に出た分・新しく出した分を、手前に出すのを順に呼び直して揃える。
// パネルは最後に出し、ステッカーの下に隠れないようにする。
void ApplyOrderAll(StickerState* st) {
	if (!st->host->surface->BringToFront) return;
	for (const Layout& L : st->layouts)
		for (const Item& it : L.items)
			if (it.hostId) st->host->surface->BringToFront(st->host->host, it.hostId);
	const int top = st->topPanel;
	const int other = (top == kManager) ? kEditor : kManager;
	if (other == kManager ? st->managerVisible : st->editorVisible) BringPanel(st, other);
	if (top == kManager ? st->managerVisible : st->editorVisible) BringPanel(st, top);
}

// 出すべきか：編集中の物は必ず出す。「その他を隠す」の間は、編集中の物以外を出さない
static bool WantVisible(StickerState* st, const Layout& L) {
	if (IsEditing(st, L)) return true;
	if (st->editLayout >= 0 && st->hideOthers) return false;
	return L.shown;
}

// 表示の設定に合わせて、サーフェスを出し入れする（表示が変わる操作の後は必ずここを通す）
void SyncVisibility(StickerState* st) {
	bool created = false;
	for (Layout& L : st->layouts) {
		const bool want = WantVisible(st, L);
		for (Item& it : L.items) {
			if (want && !it.hostId) { ShowItem(st, L, it); created = true; }
			else if (!want && it.hostId) HideItem(st, it);
		}
	}
	if (created) ApplyOrderAll(st);
}
