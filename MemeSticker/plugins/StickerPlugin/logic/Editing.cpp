#include "Editing.h"
#include "../platform/FileUtil.h"
#include "../store/StickerStore.h"
#include "Display.h"

// 配置タブで貼れるステッカー（検索で絞る前）
//   自分のレイアウト               … 自分の stickers/
//   受け取った（自由に編集してよい） … 同梱の物 ＋ 自分の stickers/
//   受け取った（位置の調整だけ）     … 同梱の物だけ
//   他のレイアウトに同梱の物は、どこにも出さない
static std::vector<int> PlaceableStickers(StickerState* st) {
	std::vector<int> out;
	const Layout* L = Editing(st);
	if (!L) return out;
	for (size_t i = 0; i < st->stickers.size(); ++i) {
		const Sticker& s = st->stickers[i];
		if (s.removed) continue;
		const bool bundled = L->imported && !L->name.empty() && s.owner == L->name;
		const bool own = s.owner.empty() && !PositionOnly(*L);
		if (bundled || own) out.push_back((int)i);
	}
	return out;
}

std::vector<int> FilteredStickers(StickerState* st) {
	std::vector<int> out;
	for (int i : PlaceableStickers(st))
		if (UiTextContains(st->stickers[i].name.c_str(), st->searchField.text.c_str())) out.push_back(i);
	return out;
}

void SelectItem(StickerState* st, int item) {
	st->selItem = item;
	st->shownValid = false;
	st->anchorDrop.Close();
}

bool BeginEdit(StickerState* st, int layoutIndex) {
	if (layoutIndex < 0 || layoutIndex >= (int)st->layouts.size()) return false;
	if (!EnsureParsed(st, st->layouts[layoutIndex])) { st->message = "レイアウトを読めませんでした"; return false; }
	Layout* cur = Editing(st);
	if (cur && st->editLayout != layoutIndex && cur->dirty) {
		st->message = "編集中のレイアウトに保存していない変更があります。保存するか、閉じてから選んでください";
		return false;
	}
	// 何も貼っていない下書きから別の物へ移る時は、下書きを捨てる
	if (cur && st->editLayout != layoutIndex && cur->draft && cur->items.empty()) {
		const int d = st->editLayout;
		st->layouts.erase(st->layouts.begin() + d);
		st->editLayout = -1;
		if (layoutIndex > d) --layoutIndex;
		if (st->selLayout == d) st->selLayout = -1;
		else if (st->selLayout > d) --st->selLayout;
	}
	const int prev = st->editLayout;
	st->editLayout = layoutIndex;
	if (prev >= 0 && prev < (int)st->layouts.size() && prev != layoutIndex)
		ReapplyLayout(st, st->layouts[prev]);   // 前の物は触り方を戻す
	Layout& L = st->layouts[layoutIndex];
	SyncVisibility(st);
	ReapplyLayout(st, L);            // 編集中は全部掴める
	SelectItem(st, -1);
	st->layoutNameField.text = L.name;
	st->itemList.scroll = 0;
	st->editorVisible = true;
	st->tab = 1;
	st->selLayout = layoutIndex;
	Disarm(st);
	BringPanel(st, kEditor);
	return true;
}

// 新しいレイアウト（下書き）。名前は保存する時に決める
void BeginDraft(StickerState* st) {
	Layout L;
	L.draft = true;
	L.parsed = true;
	L.shown = true;                  // 保存したら、そのまま飾られている状態にする
	st->layouts.push_back(L);
	BeginEdit(st, (int)st->layouts.size() - 1);
	st->message = "新しいレイアウトです。貼って、名前を決めて保存してください";
}

void EndEdit(StickerState* st) {
	Layout* L = Editing(st);
	st->editLayout = -1;
	SelectItem(st, -1);
	st->itemReorder.Reset();
	if (L) ReapplyLayout(st, *L);
	SyncVisibility(st);              // 「その他を隠す」で隠していた物も戻る
}

// 保存した状態に戻す（下書きなら捨てる）。編集は終える
void RevertEditing(StickerState* st) {
	Layout* L = Editing(st);
	if (!L) return;
	const int index = st->editLayout;
	EndEdit(st);
	Layout& R = st->layouts[index];
	for (Item& it : R.items) HideItem(st, it);
	if (R.draft) {
		st->layouts.erase(st->layouts.begin() + index);
		st->selLayout = -1;
		return;
	}
	R.items = R.saved;               // 控えておいた保存の状態へ（読み直さない）
	R.dirty = false;
	SyncVisibility(st);
}

// 名前を変える（フォルダ・同梱のステッカーの持ち主・プリセットの中の名前も揃える）
static bool RenameLayout(StickerState* st, Layout& L, const std::string& name) {
	if (L.legacy) {   // 古い形はファイル1つ。新しい名前のフォルダへ保存し直すので、古い方は消す
		DeleteFileW(ToWide(LayoutsRoot(st) + "\\" + L.name + ".json").c_str());
		L.legacy = false;
	}
	if (!L.draft && !L.name.empty() && Exists(LayoutDir(st, L.name))) {
		if (!MoveDir(LayoutDir(st, L.name), LayoutDir(st, name))) return false;
	}
	if (!L.name.empty()) {
		for (Sticker& s : st->stickers) if (s.owner == L.name) s.owner = name;
		bool presetChanged = false;
		for (Preset& p : st->presets)
			for (PresetEntry& e : p.layouts)
				if (e.name == L.name) { e.name = name; presetChanged = true; }
		if (presetChanged) SavePresets(st);
		for (std::string& r : st->recent) if (r == L.name) r = name;
	}
	L.name = name;
	return true;
}

void SaveEditing(StickerState* st) {
	Layout* L = Editing(st);
	if (!L) return;
	const std::string name = Trim(st->layoutNameField.text);
	if (name.empty()) { st->message = "レイアウトの名前を入れてください"; return; }
	if (name != L->name) {
		const int other = FindLayout(st, name);
		if ((other >= 0 && &st->layouts[other] != L) || Exists(LayoutDir(st, name))) {
			st->message = "同じ名前のレイアウトがあります";
			return;
		}
		if (!RenameLayout(st, *L, name)) { st->message = "名前を変えられませんでした（フォルダを開いていませんか）"; return; }
	}
	st->layoutNameField.text = L->name;
	st->message = SaveLayout(st, *L) ? "保存しました：" + L->name : "保存できませんでした";
	SaveState(st);
	Disarm(st);
}

// 1枚貼る。index は items の位置（＝重なりの位置。size なら一番手前）。まず画面の真ん中に出し、あとはマウスや数値で動かす
void AddItemAt(StickerState* st, int sticker, int index) {
	Layout* L = Editing(st);
	if (!L || sticker < 0 || sticker >= (int)st->stickers.size()) return;
	const int n = (int)L->items.size();
	if (index < 0 || index > n) index = n;
	Item it;
	it.sticker = sticker;
	it.pl.anchor = Anchor::Center;
	L->items.insert(L->items.begin() + index, it);
	ShowItem(st, *L, L->items[(size_t)index]);
	ApplyOrderAll(st);
	SelectItem(st, index);
	const int row = ItemToRow(*L, index);   // 入った行が見えるように
	if (row < st->itemList.scroll) st->itemList.scroll = row;
	else if (row >= st->itemList.scroll + st->itemList.VisibleRows()) st->itemList.scroll = row - st->itemList.VisibleRows() + 1;
	L->dirty = true;
	st->message = "貼りました。画面の物を掴んで動かせます";
}

void AddItem(StickerState* st) {
	Layout* L = Editing(st);
	if (!L) return;
	const std::vector<int> list = FilteredStickers(st);
	const int row = st->placeLibList.selected;
	if (row < 0 || row >= (int)list.size()) { st->message = "貼るステッカーを選んでください"; return; }
	AddItemAt(st, list[row], (int)L->items.size());   // 一番上（一番手前）に入る
}

void RemoveItem(StickerState* st) {
	Layout* L = Editing(st);
	Item* it = Selected(st);
	if (!L || !it) { st->message = "外す物を選んでください"; return; }
	HideItem(st, *it);
	L->items.erase(L->items.begin() + st->selItem);
	SelectItem(st, -1);
	L->dirty = true;
}

// 選んでいる1枚を動かす（台帳の値を書き換える。描画と判定が追従する）
static void MoveSelected(StickerState* st, const Placement& pl) {
	Layout* L = Editing(st);
	Item* it = Selected(st);
	if (!L || !it) return;
	it->pl = pl;
	if (it->hostId && st->host->surface->MoveSurface) st->host->surface->MoveSurface(st->host->host, it->hostId, pl);
	st->shownValid = false;
	L->dirty = true;
}

// 見た目の位置は変えずに、基準だけを付け替える
void ChangeAnchor(StickerState* st, Anchor a) {
	Item* it = Selected(st);
	if (!it) return;
	SyncItem(st, *it);
	int sw = 0, sh = 0;
	if (st->host->surface->GetScreenSize) st->host->surface->GetScreenSize(st->host->host, &sw, &sh);
	const int oldIdx = AnchorIndex(it->pl.anchor), newIdx = AnchorIndex(a);
	const int left = AbsFromOff(oldIdx % 3, it->pl.offX, sw, it->pl.w);
	const int top  = AbsFromOff(oldIdx / 3, it->pl.offY, sh, it->pl.h);
	Placement pl = it->pl;
	pl.anchor = a;
	pl.offX = OffFromAbs(newIdx % 3, left, sw, pl.w);
	pl.offY = OffFromAbs(newIdx / 3, top, sh, pl.h);
	MoveSelected(st, pl);
}

// 近い基準に付け替える（基盤の SnapPlacement。画面座標の計算は基盤の仕事）
void SnapSelected(StickerState* st) {
	Item* it = Selected(st);
	if (!it || !st->host->surface->SnapPlacement) return;
	SyncItem(st, *it);
	Placement out{};
	if (st->host->surface->SnapPlacement(st->host->host, it->pl, &out)) MoveSelected(st, out);
}

void ApplyItemScale(StickerState* st) {
	Layout* L = Editing(st);
	Item* it = Selected(st);
	if (!L || !it || PositionOnly(*L)) return;
	float v = 1.0f;
	if (!ParseScale(st->itemScaleField.text, v)) { st->message = "倍率が読めません"; st->shownValid = false; return; }
	SyncItem(st, *it);
	it->scale = v;
	Placement pl = it->pl;
	ApplySize(st, *it);
	pl.w = it->pl.w;
	pl.h = it->pl.h;
	MoveSelected(st, pl);
}

void ApplyPositionFields(StickerState* st) {
	Item* it = Selected(st);
	if (!it) return;
	SyncItem(st, *it);
	Placement pl = it->pl;
	int v = 0;
	if (ParseInt(st->xField.text, v)) pl.offX = v;
	if (ParseInt(st->yField.text, v)) pl.offY = v;
	MoveSelected(st, pl);
}

// 重なり順を動かす（items の添字 from → to）。選んでいる物は付いていく
void MoveItemOrder(StickerState* st, int from, int to) {
	Layout* L = Editing(st);
	if (!L || from == to) return;
	const int n = (int)L->items.size();
	if (from < 0 || to < 0 || from >= n || to >= n) return;
	UiMoveItem(L->items, from, to);
	int sel = st->selItem;
	if (sel == from) sel = to;
	else if (from < sel && sel <= to) --sel;
	else if (to <= sel && sel < from) ++sel;
	st->selItem = sel;
	ApplyOrderAll(st);
	L->dirty = true;
}

// 位置の欄に、選んでいる1枚の今の値を出す（動いた時だけ書き直す。打っている欄は触らない）
void RefreshFields(StickerState* st) {
	Item* it = Selected(st);
	if (!it) { st->shownValid = false; return; }
	SyncItem(st, *it);
	const Placement& p = it->pl;
	const bool same = st->shownValid && p.anchor == st->shownPl.anchor && p.offX == st->shownPl.offX
		&& p.offY == st->shownPl.offY && p.w == st->shownPl.w && p.h == st->shownPl.h;
	if (same) return;
	if (!st->xField.focused) st->xField.text = std::to_string(p.offX);
	if (!st->yField.focused) st->yField.text = std::to_string(p.offY);
	if (!st->itemScaleField.focused) st->itemScaleField.text = FormatScale(it->scale);
	if (!st->anchorDrop.open) st->anchorDrop.selected = AnchorIndex(p.anchor);
	st->shownPl = p;
	st->shownValid = true;
}
