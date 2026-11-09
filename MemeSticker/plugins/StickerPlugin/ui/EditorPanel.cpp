#include "EditorPanel.h"
#include "../platform/FileUtil.h"
#include "../store/StickerStore.h"
#include "../logic/Display.h"
#include "../logic/Library.h"
#include "../logic/Editing.h"
#include "PanelParts.h"
#include <shellapi.h>     // ShellExecuteW（開く・フォルダを開く）
#include <algorithm>
#include <cstdio>

// 貼るタブ：一覧を伸ばした分、下の部品（ボタン・選んだ1枚の設定）を下げる量
static const int kPlaceDy = 134;

// プレビューで見る画面の大きさ（0 はこのPCの画面）
static const int kMonitorSize[kMonitorCount][2] = { { 0, 0 }, { 1366, 768 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 } };

// プレビューの右の並び：画面の枠と、その中のステッカー（描く時と掴む時で同じ計算を使う）
struct PreviewGeo { RECT scr; RECT stk; int sw, sh, pw, ph; bool has; };
static PreviewGeo PreviewGeometry(StickerState* st, float scale) {
	PreviewGeo g{};
	const int sel = st->monitorDrop.selected;
	g.sw = kMonitorSize[sel][0];
	g.sh = kMonitorSize[sel][1];
	if (g.sw <= 0 || g.sh <= 0) {
		if (st->host->surface->GetScreenSize) st->host->surface->GetScreenSize(st->host->host, &g.sw, &g.sh);
		if (g.sw <= 0 || g.sh <= 0) { g.sw = 1920; g.sh = 1080; }
	}
	g.scr = UiFitRect(RECT{ 212, kPreviewY, kEditorW - 10, kPreviewY + kPreviewH }, g.sw, g.sh);
	g.has = st->pickedW > 0 && st->pickedH > 0;
	if (!g.has) return g;
	g.pw = (int)(st->pickedW * scale);
	g.ph = (int)(st->pickedH * scale);
	// 縮めずに、画面と同じ比で描く（画面より大きければ枠からはみ出し、見切れて見える）
	const float k = (float)(g.scr.right - g.scr.left) / g.sw;
	int w = (int)(g.pw * k), h = (int)(g.ph * k);
	if (w < 2) w = 2;
	if (h < 2) h = 2;
	const int sw = (int)(g.scr.right - g.scr.left), sh = (int)(g.scr.bottom - g.scr.top);
	// 真ん中の位置（割合）。まだ動かしていなければ、収まるなら右下、収まらなければ真ん中
	int cx, cy;
	if (st->previewMoved) {
		cx = (int)g.scr.left + (int)(st->previewCX * sw);
		cy = (int)g.scr.top + (int)(st->previewCY * sh);
	}
	else if (w <= sw - 12 && h <= sh - 20) { cx = (int)g.scr.right - 10 - w / 2; cy = (int)g.scr.bottom - 12 - h / 2; }
	else { cx = (int)(g.scr.left + g.scr.right) / 2; cy = (int)(g.scr.top + g.scr.bottom) / 2; }
	// 画像の端が画面の端を越えるまで動かせる（大きい画像も、端まで見られるように）。
	// ただし画面の中に必ず少し残す（見失わず、掴み直せるように）
	const int keep = 16;
	int left = cx - w / 2, top = cy - h / 2;
	if (left > g.scr.right - keep) left = (int)g.scr.right - keep;
	if (left + w < g.scr.left + keep) left = (int)g.scr.left + keep - w;
	if (top > g.scr.bottom - keep) top = (int)g.scr.bottom - keep;
	if (top + h < g.scr.top + keep) top = (int)g.scr.top + keep - h;
	g.stk = RECT{ left, top, left + w, top + h };
	return g;
}

// 貼った物の一覧に落とした時に入る行（0〜件数。件数＝一番下）。行の上半分なら手前、下半分なら奥に入る
static int DropRow(StickerState* st, int my) {
	const UiList& l = st->itemList;
	const int n = l.count;
	if (l.rowHeight <= 0) return n;
	int r = l.scroll + (my - (int)l.rect.top + l.rowHeight / 2) / l.rowHeight;
	if (r < 0) r = 0;
	if (r > n) r = n;
	return r;
}

// 部品の置き場所（パネルの左上からの座標）。文字の幅で決まる物は、描く時に詰め直す
void LayoutEditorPanel(StickerState* st) {
	const int W = kEditorW;
	st->btnCloseEditor.rect = RECT{ W - 40, 8, W - 10, 36 };
	st->btnFold.rect = RECT{ W - 76, 8, W - 46, 36 };
	st->btnTabCreate.rect = RECT{ 10, 48, 80, 76 };
	st->btnTabPlace.rect = RECT{ 80, 48, 150, 76 };

	// 作るタブ
	st->btnPick.rect = RECT{ 10, 84, 150, 112 };
	st->scaleField.rect = RECT{ 200, kSizeRowY, 260, kSizeRowY + 26 };   // 横の位置は描く時に詰める
	st->nameField.rect = RECT{ 10, 308, W - 10, 336 };
	// 機能の枠（344〜444）：クリックした時 [することのプルダウン] ／ 開く物の欄と参照
	st->clickDrop.rect = RECT{ 150, 376, 380, 402 };
	st->clickDrop.count = kClickKindCount;
	st->clickDrop.rowHeight = 24;
	st->clickDrop.limitBottom = kEditorH;
	st->clickDrop.selected = kClickNone;
	st->actionField.rect = RECT{ 150, 410, W - 90, 436 };
	st->btnBrowseAction.rect = RECT{ W - 84, 410, W - 18, 436 };
	st->btnCreate.rect = RECT{ 10, 452, W - 10, 482 };          // 直している時は左を「保存」、右を「取り消し」にする
	st->btnCancelEdit.rect = RECT{ 310, 452, W - 10, 482 };
	st->libSearch.rect = RECT{ 10, 500, 240, 526 };
	st->btnLibSort.rect = RECT{ W - 10 - 150, 502, W - 10, 524 };
	st->libList.rect = RECT{ 10, 532, W - 10, 532 + 36 * 4 };
	st->libList.rowHeight = 36;
	st->btnImportSticker.rect = RECT{ 10, 684, 110, 710 };
	st->btnOpenFolder.rect = RECT{ 116, 684, 246, 710 };
	st->btnRescan.rect = RECT{ 252, 684, 332, 710 };
	st->btnEditSticker.rect = RECT{ W - 140, 684, W - 76, 710 };
	st->btnDeleteSticker.rect = RECT{ W - 70, 684, W - 10, 710 };
	// プレビューで見る画面の大きさ（右の枠の下）
	st->monitorDrop.rect = RECT{ W - 10 - 170, kPreviewY + kPreviewH + 2, W - 10, kPreviewY + kPreviewH + 26 };
	st->monitorDrop.count = kMonitorCount;
	st->monitorDrop.rowHeight = 24;
	st->monitorDrop.limitBottom = kEditorH;
	st->monitorDrop.selected = 0;
	st->scaleField.text = "1.0";
	st->scaleField.maxChars = 8;
	st->scaleField.allowIme = false;
	st->scaleField.accept = UiAcceptNumber;
	st->nameField.maxChars = 32;
	st->nameField.accept = UiAcceptFileName;
	st->actionField.maxChars = 260;
	st->libSearch.maxChars = 32;

	// 貼るタブ
	st->layoutNameField.rect = RECT{ 10, 84, 250, 112 };
	st->btnOthers.rect = RECT{ W - 80 - 6 - 124, 84, W - 80 - 6, 112 };
	st->btnSave.rect = RECT{ W - 80, 84, W - 10, 112 };
	st->searchField.rect = RECT{ 10, 142, 240, 168 };
	st->placeLibList.rect = RECT{ 10, 172, 240, 172 + 34 * 8 };
	st->placeLibList.rowHeight = 34;
	st->itemList.rect = RECT{ 252, 142, W - 10, 142 + 28 * 10 };
	st->itemList.rowHeight = 28;
	const int D = kPlaceDy;   // 一覧を伸ばした分、下の部品を下げる
	st->btnAdd.rect = RECT{ 10, 318 + D, 240, 346 + D };
	st->btnRemoveItem.rect = RECT{ 252, 318 + D, 318, 346 + D };
	st->btnFront.rect = RECT{ 324, 318 + D, 404, 346 + D };
	st->btnBack.rect = RECT{ 410, 318 + D, W - 10, 346 + D };
	// 選んだ1枚の設定（枠で囲む）
	st->anchorDrop.rect = RECT{ 60, 386 + D, 180, 412 + D };
	st->anchorDrop.count = 9;
	st->anchorDrop.rowHeight = 24;
	st->anchorDrop.limitBottom = kEditorH;
	st->xField.rect = RECT{ 210, 386 + D, 280, 412 + D };
	st->yField.rect = RECT{ 308, 386 + D, 378, 412 + D };
	st->btnAutoAnchor.rect = RECT{ 390, 386 + D, W - 18, 412 + D };
	st->itemScaleField.rect = RECT{ 60, 420 + D, 130, 446 + D };
	st->btnInteract[0].rect = RECT{ 206, 420 + D, 266, 446 + D };
	st->btnInteract[1].rect = RECT{ 266, 420 + D, 326, 446 + D };
	st->btnInteract[2].rect = RECT{ 326, 420 + D, 416, 446 + D };
	st->btnLayer[0].rect = RECT{ 60, 454 + D, 150, 480 + D };
	st->btnLayer[1].rect = RECT{ 150, 454 + D, 240, 480 + D };
	st->layoutNameField.maxChars = 32;
	st->layoutNameField.accept = UiAcceptFileName;              // フォルダ名になる
	st->searchField.maxChars = 32;
	for (UiTextField* f : { &st->xField, &st->yField }) {
		f->maxChars = 7;
		f->allowIme = false;
		f->accept = AcceptInteger;
	}
	st->itemScaleField.maxChars = 8;
	st->itemScaleField.allowIme = false;
	st->itemScaleField.accept = UiAcceptNumber;
}

// 作る・貼るの画面を畳む／戻す（高さだけ変える。位置は基盤の台帳の今の値のまま）
static void SetFolded(StickerState* st, bool folded) {
	if (st->folded == folded) return;
	st->folded = folded;
	st->anchorDrop.Close();
	Placement pl{};
	if (!st->host->surface->GetSurfaceRect || !st->host->surface->GetSurfaceRect(st->host->host, st->editorHostId, &pl)) return;
	pl.h = folded ? kEditorFoldH : kEditorH;
	if (st->host->surface->MoveSurface) st->host->surface->MoveSurface(st->host->host, st->editorHostId, pl);
}

// 作るタブの一覧：自分のステッカーを検索で絞り、並べる
static void BuildLibView(StickerState* st) {
	std::vector<int>& v = st->libView;
	v.clear();
	for (int i : OwnStickers(st))
		if (UiTextContains(st->stickers[i].name.c_str(), st->libSearch.text.c_str())) v.push_back(i);
	if (st->libSort == 0)
		std::stable_sort(v.begin(), v.end(), [&](int a, int b) {
			const long long ta = st->stickers[a].created, tb = st->stickers[b].created;
			return ta != tb ? ta > tb : a > b;
		});
	else
		std::stable_sort(v.begin(), v.end(), [&](int a, int b) { return NameLess(st->stickers[a].name, st->stickers[b].name); });
	st->libList.count = (int)v.size();
	st->libList.ScrollBy(0);
	st->libList.selected = -1;
	for (int r = 0; r < (int)v.size(); ++r) if (v[r] == st->selSticker) { st->libList.selected = r; break; }
}

static void UpdateCreateTab(StickerState* st, int mx, int my, bool down, bool pressed, bool released) {
	std::string& hint = st->editorHint;
	// プルダウンは他より先に見る。開いている間の押下は、下の部品に渡さない
	st->monitorDrop.Update(mx, my, pressed);
	if (st->monitorDrop.consumed) pressed = false;
	if (st->monitorDrop.open || st->monitorDrop.hovered)
		hint = "右のプレビューで見る画面の大きさ。ほかの大きさの画面だと、どのくらいに見えるかを確かめられます";
	st->clickDrop.Update(mx, my, pressed);
	if (st->clickDrop.consumed) pressed = false;
	if (st->clickDrop.open || st->clickDrop.hovered)
		hint = "クリックした時にすること。なし／開く（Webページ・ファイル・アプリ）";
	const bool opens = st->clickDrop.selected == kClickOpen;
	const bool editing = st->editSticker >= 0;
	// 右のプレビューのステッカーは掴んで動かせる（大きさの感じを見るため。貼る位置とは関係ない）
	{
		float pv = 1.0f;
		if (!ParseScale(st->scaleField.text, pv)) pv = 1.0f;
		const PreviewGeo g = PreviewGeometry(st, pv);
		if (pressed && g.has && UiHit(g.stk, mx, my) && UiHit(g.scr, mx, my)) {   // 見えている所だけ掴める
			st->previewDragging = true;
			st->previewGrabX = mx - (int)(g.stk.left + g.stk.right) / 2;
			st->previewGrabY = my - (int)(g.stk.top + g.stk.bottom) / 2;
			pressed = false;
		}
		if (st->previewDragging) {
			if (!down) st->previewDragging = false;
			else {
				const float sw = (float)(g.scr.right - g.scr.left), sh = (float)(g.scr.bottom - g.scr.top);
				st->previewCX = sw > 0 ? (mx - st->previewGrabX - g.scr.left) / sw : 0.5f;
				st->previewCY = sh > 0 ? (my - st->previewGrabY - g.scr.top) / sh : 0.5f;
				st->previewMoved = true;
				// 端で止まったら、止まった所を掴み直す（戻す向きに動かした時に、すぐ付いてくるように）
				const PreviewGeo m = PreviewGeometry(st, pv);
				const int mcx = (int)(m.stk.left + m.stk.right) / 2, mcy = (int)(m.stk.top + m.stk.bottom) / 2;
				st->previewCX = sw > 0 ? (mcx - g.scr.left) / sw : 0.5f;
				st->previewCY = sh > 0 ? (mcy - g.scr.top) / sh : 0.5f;
				st->previewGrabX = mx - mcx;
				st->previewGrabY = my - mcy;
			}
		}
		if (g.has && UiHit(g.scr, mx, my))
			hint = "画面の中での大きさ。ステッカーは掴んで動かせます（見るためだけで、貼る位置には関係しません）";
	}
	// 直している時は、上の行が「編集中：名前」になり、画像のボタンはその右端の「画像を替える」になる
	st->btnPick.rect = editing ? RECT{ kEditorW - 136, 87, kEditorW - 14, 109 } : RECT{ 10, 84, 150, 112 };
	st->btnCreate.rect.right = editing ? 300 : kEditorW - 10;
	st->scaleField.Update(mx, my, down, pressed, released);
	st->nameField.Update(mx, my, down, pressed, released);
	if (opens) st->actionField.Update(mx, my, down, pressed, released);
	if (st->btnPick.Update(mx, my, down, pressed, released)) PickImage(st);
	Hint(hint, st->btnPick, editing ? "このステッカーの画像を、別の画像に替えます（保存するまでは替わりません）"
	                                : "ステッカーにする画像（PNG・JPG・GIF・BMP）を選びます。元の解像度のまま持ちます");
	if (UiHit(st->scaleField.rect, mx, my)) hint = "基本の倍率。貼る時の倍率は、これにさらに掛かります";
	if (UiHit(st->nameField.rect, mx, my))
		hint = editing ? "ステッカーの名前。変えると、このステッカーを貼っているレイアウトの中も一緒に変わります"
		               : "ステッカーの名前。空なら画像のファイル名になります";
	if (opens && UiHit(st->actionField.rect, mx, my))
		hint = "クリックした時に開くWebページ（https://…）やファイル・アプリ";
	if (opens && st->btnBrowseAction.Update(mx, my, down, pressed, released)) BrowseAction(st);
	Hint(hint, st->btnBrowseAction, "クリックで開くファイル・アプリを選びます");
	if (st->btnCreate.Update(mx, my, down, pressed, released)) {
		if (editing) SaveEditedSticker(st);
		else CreateSticker(st);
	}
	Hint(hint, st->btnCreate, editing ? "直した中身で、このステッカーを書き直します。貼ってある物にもすぐ効きます"
	                                  : "選んだ画像からステッカーを作ります。できた物は下の一覧に入ります");
	if (editing) {
		if (st->btnCancelEdit.Update(mx, my, down, pressed, released)) { CancelEditSticker(st); st->message = "直すのをやめました"; }
		Hint(hint, st->btnCancelEdit, "直した所を捨てて、新しく作る欄に戻します");
	}

	st->libSearch.Update(mx, my, down, pressed, released);
	if (UiHit(st->libSearch.rect, mx, my)) hint = "名前の一部で絞り込みます";
	if (st->btnLibSort.Update(mx, my, down, pressed, released)) st->libSort ^= 1;
	BuildLibView(st);
	const bool inList = UiHit(st->libList.rect, mx, my) && my < UiListHotBottom(st->libList);
	const int row = st->libList.Update(mx, my, pressed && inList);
	if (!inList) st->libList.hoveredRow = -1;
	if (row >= 0 && row < (int)st->libView.size()) {
		st->selSticker = st->libView[row];
		ClearMessage(st);
		// 同じ行を続けて押したら（ダブルクリック）、上の欄に読み込んで直す
		const unsigned long long now = GetTickCount64();
		if (row == st->lastLibClickRow && now - st->lastLibClickMs <= GetDoubleClickTime()) {
			BeginEditSticker(st, st->selSticker);
			st->lastLibClickRow = -1;
		}
		else { st->lastLibClickRow = row; st->lastLibClickMs = now; }
	}
	WheelList(st, st->libList, mx, my);
	if (st->libList.hoveredRow >= 0 && st->libList.hoveredRow < (int)st->libView.size()) {
		const Sticker& s = st->stickers[st->libView[st->libList.hoveredRow]];
		char buf[96];
		sprintf_s(buf, "%d × %d px  × %s", s.srcW, s.srcH, FormatScale(s.scale).c_str());
		hint = s.name + "  " + buf + (s.imported ? "\n他の人が作った物（クリックで開くのはWebページだけ）" : "")
			+ (s.action.empty() ? std::string() : "\nクリックで開く：" + s.action);
	}
	if (st->btnImportSticker.Update(mx, my, down, pressed, released)) ImportSticker(st);
	Hint(hint, st->btnImportSticker, "他の人のステッカー（sticker.json）を選んで、自分のステッカーに取り込みます");
	if (st->btnOpenFolder.Update(mx, my, down, pressed, released)) {
		MakeDir(StickersRoot(st));
		ShellExecuteW(nullptr, L"open", ToWide(StickersRoot(st)).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
	}
	Hint(hint, st->btnOpenFolder, "ステッカーのフォルダ（stickers\\）を開きます。ステッカーのフォルダを持ち出す・入れて「Reload」で読む、ができます");
	if (st->btnRescan.Update(mx, my, down, pressed, released)) {
		// 増えた物だけ足す（消えた物は「削除」で。添字が変わると貼ってある物が迷子になる）
		const int added = LoadStickersIn(st, StickersRoot(st), "");
		st->message = "読み直しました（" + std::to_string(added) + " 件追加）";
	}
	Hint(hint, st->btnRescan, "stickers\\ フォルダに入れた物を読み込みます");
	if (st->btnEditSticker.Update(mx, my, down, pressed, released)) {
		if (st->selSticker >= 0) BeginEditSticker(st, st->selSticker);
		else st->message = "直すステッカーを選んでください";
	}
	Hint(hint, st->btnEditSticker, "選んだステッカーを上の欄に読み込んで、倍率・名前・機能・画像を直します（ダブルクリックでも）");
	if (st->btnDeleteSticker.Update(mx, my, down, pressed, released)) DeleteSticker(st);
	Hint(hint, st->btnDeleteSticker, "選んだステッカーを消します（2回押し。使っているレイアウトがあれば消せません）");
}

static void UpdatePlaceTab(StickerState* st, int mx, int my, bool down, bool pressed, bool released, double deltaMs) {
	std::string& hint = st->editorHint;
	if (!Editing(st)) BeginDraft(st);   // 編集中の物が無ければ、新しいレイアウトから始める
	Layout* L = Editing(st);
	if (!L) return;
	const bool full = !PositionOnly(*L);
	Item* it = Selected(st);

	// プルダウンは他より先に見る。開いている間の押下は、下の部品に渡さない
	if (it) {
		const int a = st->anchorDrop.Update(mx, my, pressed);
		if (a >= 0) ChangeAnchor(st, AnchorAt(a));
		if (st->anchorDrop.consumed) pressed = false;
		if (st->anchorDrop.open || st->anchorDrop.hovered)
			hint = "基準。画面のどの隅・辺からの位置で持つかを選びます（見た目の位置は変わりません）";
	}

	st->layoutNameField.Update(mx, my, down, pressed, released);
	if (UiHit(st->layoutNameField.rect, mx, my)) hint = "レイアウトの名前。Save した時にこの名前になります";
	if (st->btnOthers.Update(mx, my, down, pressed, released)) {
		st->hideOthers = !st->hideOthers;
		SyncVisibility(st);
	}
	Hint(hint, st->btnOthers, "編集中のレイアウト以外を隠します（表示の設定は変わりません）");
	if (st->btnSave.Update(mx, my, down, pressed, released)) SaveEditing(st);
	Hint(hint, st->btnSave, "このレイアウトを保存します");

	// ステッカー（検索で絞る）
	st->searchField.Update(mx, my, down, pressed, released);
	if (UiHit(st->searchField.rect, mx, my)) hint = "名前の一部で絞り込みます";
	const std::vector<int> lib = FilteredStickers(st);
	st->placeLibList.count = (int)lib.size();
	if (st->placeLibList.selected >= st->placeLibList.count) st->placeLibList.selected = -1;
	st->placeLibList.ScrollBy(0);
	const bool inLib = UiHit(st->placeLibList.rect, mx, my) && my < UiListHotBottom(st->placeLibList);
	st->placeLibList.Update(mx, my, pressed && inLib);
	if (!inLib) st->placeLibList.hoveredRow = -1;
	WheelList(st, st->placeLibList, mx, my);
	if (inLib) hint = "右の「貼った物」へドラッグすると、落とした位置に貼ります。選んで「貼る ▶」でも貼れます";

	// 左の一覧から右の一覧へのドラッグ：少し動かしたら掴み、右の一覧の上で離すとその位置に貼る
	if (pressed && inLib) {
		st->libPressRow = st->placeLibList.RowAt(mx, my);
		st->libPressX = mx;
		st->libPressY = my;
		st->libDragging = false;
	}
	if (down && st->libPressRow >= 0 && !st->libDragging) {
		const int dx = mx - st->libPressX, dy = my - st->libPressY;
		if (dx * dx + dy * dy > 36 && st->libPressRow < (int)lib.size()) {
			st->libDragging = true;
			st->libDragSticker = lib[(size_t)st->libPressRow];
		}
	}
	if (st->libDragging) {
		st->itemCursorX = mx;
		st->itemCursorY = my;
		hint = UiHit(st->itemList.rect, mx, my) ? "離すと、ここに貼ります（線の位置の重なり）" : "右の「貼った物」に落とすと貼ります";
	}
	if (released || !down) {
		if (st->libDragging && released && UiHit(st->itemList.rect, mx, my)) {
			st->itemList.count = (int)L->items.size();
			const int r = DropRow(st, my);
			AddItemAt(st, st->libDragSticker, (int)L->items.size() - r);   // 行 r に入る items の位置
			it = Selected(st);
		}
		st->libPressRow = -1;
		st->libDragging = false;
	}

	// 貼った物（上ほど手前）。≡ を掴むか長押しで並べ替え
	st->itemList.count = (int)L->items.size();
	st->itemList.ScrollBy(0);
	st->itemList.selected = ItemToRow(*L, st->selItem);
	const bool inItems = UiHit(st->itemList.rect, mx, my) && my < UiListHotBottom(st->itemList);
	if (pressed && inItems) ArmReorder(st->itemReorder, st->itemList, mx, my);
	const int picked = st->itemList.Update(mx, my, pressed && inItems);
	if (!inItems) st->itemList.hoveredRow = -1;
	if (picked >= 0) SelectItem(st, RowToItem(*L, picked));
	// 掴んだまま左の一覧の上で離すと外す（並べ替えはしない）
	const bool overLib = UiHit(st->placeLibList.rect, mx, my);
	int fromRow = -1, toRow = -1;
	if (st->itemReorder.dragging && released && overLib) {
		const int from = st->itemReorder.from;
		st->itemReorder.Reset();
		SelectItem(st, RowToItem(*L, from));
		RemoveItem(st);
	}
	else if (st->itemReorder.Update(st->itemList, mx, my, down, pressed && inItems, released, deltaMs, fromRow, toRow))
		MoveItemOrder(st, RowToItem(*L, fromRow), RowToItem(*L, toRow));
	if (!st->libDragging) { st->itemCursorX = mx; st->itemCursorY = my; }
	WheelList(st, st->itemList, mx, my);
	if (inItems) hint = "上ほど手前に重なります。≡ を掴むか長押しして上下に動かすと並べ替え、左の一覧へ落とすと外します";
	if (st->itemReorder.dragging && overLib) hint = "離すと外します";

	if (st->btnAdd.Update(mx, my, down, pressed, released)) AddItem(st);
	Hint(hint, st->btnAdd, "選んだステッカーを画面の真ん中に貼ります");
	if (st->btnRemoveItem.Update(mx, my, down, pressed, released)) RemoveItem(st);
	Hint(hint, st->btnRemoveItem, "選んだ1枚を外します");
	if (st->btnFront.Update(mx, my, down, pressed, released) && it) MoveItemOrder(st, st->selItem, st->selItem + 1);
	Hint(hint, st->btnFront, "選んだ1枚を1つ手前へ");
	if (st->btnBack.Update(mx, my, down, pressed, released) && it) MoveItemOrder(st, st->selItem, st->selItem - 1);
	Hint(hint, st->btnBack, "選んだ1枚を1つ奥へ");
	it = Selected(st);   // 並べ替えで添字が動いている
	if (!it) return;

	st->xField.Update(mx, my, down, pressed, released);
	st->yField.Update(mx, my, down, pressed, released);
	if (UiHit(st->xField.rect, mx, my) || UiHit(st->yField.rect, mx, my))
		hint = "基準からの位置（px）。右・下の基準は端からの距離、中央は真ん中からのずれです";
	if (st->btnAutoAnchor.Update(mx, my, down, pressed, released)) st->autoAnchor = !st->autoAnchor;
	Hint(hint, st->btnAutoAnchor, "マウスで動かして離した時に、近い基準に付け替えます（画面の大きさが変わっても位置が崩れにくい）");
	if (!full) {
		if (UiHit(RECT{ 10, 418 + kPlaceDy, kEditorW - 10, 482 + kPlaceDy }, mx, my))
			hint = "「使うだけ」で受け取ったレイアウトなので、倍率・触り方・層は変えられません";
		return;
	}
	st->itemScaleField.Update(mx, my, down, pressed, released);
	if (UiHit(st->itemScaleField.rect, mx, my)) hint = "この1枚の倍率（ステッカーの基本の倍率に掛かります）";
	for (int k = 0; k < 3; ++k) {
		if (st->btnInteract[k].Update(mx, my, down, pressed, released) && it->interact != kInteractOrder[k]) {
			it->interact = kInteractOrder[k];
			ApplyAttrs(st, *L, *it);
			L->dirty = true;
		}
		Hint(hint, st->btnInteract[k], "通常＝クリックできる／無視＝クリックが下へ抜ける／動かせる＝マウスで動かせる");
	}
	for (int k = 0; k < 2; ++k) {
		const int layer = k == 0 ? MS_LAYER_OVERLAY : MS_LAYER_DESKTOP;
		if (st->btnLayer[k].Update(mx, my, down, pressed, released)) {
			if (L->layerMode != kLayerDefault) st->message = "管理画面でこのレイアウトの層が「Default」の時だけ、1枚ごとに変えられます";
			else if (it->layer != layer) {
				it->layer = layer;
				ApplyAttrs(st, *L, *it);
				L->dirty = true;
			}
		}
		Hint(hint, st->btnLayer[k], "Overlay＝いつも手前／Desktop＝ウィンドウの奥（デスクトップの上）");
	}
}

void UpdateEditor(StickerState* st, int mx, int my, bool down, bool pressed, bool released, double deltaMs) {
	st->editorHint.clear();
	if (st->btnFold.Update(mx, my, down, pressed, released)) SetFolded(st, !st->folded);
	Hint(st->editorHint, st->btnFold, st->folded ? "元の大きさに戻します" : "題の行だけに畳みます（貼った物を見ながら動かす時に）");
	if (st->btnCloseEditor.Update(mx, my, down, pressed, released)) {
		Layout* L = Editing(st);
		const bool unsaved = L && (L->dirty || (L->draft && !L->items.empty()));
		if (unsaved && !ArmOrFire(st, st->btnCloseEditor, st->editorHostId)) {
			st->message = "保存していない変更があります。もう一度押すと、保存せずに閉じます（保存した状態に戻します）";
			if (st->folded) SetFolded(st, false);   // 理由が読めるように広げる
			return;
		}
		if (L && (unsaved || L->draft)) RevertEditing(st);   // 保存した状態に戻す。下書きは捨てる
		else if (L) EndEdit(st);
		SetFolded(st, false);
		st->editorVisible = false;
		st->anchorDrop.Close();
		return;
	}
	Hint(st->editorHint, st->btnCloseEditor, "編集を終えて閉じます");
	if (st->folded) return;
	if (st->btnTabCreate.Update(mx, my, down, pressed, released)) { st->tab = 0; st->anchorDrop.Close(); }
	if (st->btnTabPlace.Update(mx, my, down, pressed, released)) st->tab = 1;
	if (st->tab == 0) UpdateCreateTab(st, mx, my, down, pressed, released);
	else              UpdatePlaceTab(st, mx, my, down, pressed, released, deltaMs);
}

// 一覧に出す分の画像を読む（描く時に読むと描画の途中で重くなるので、更新の中で）
void EnsureListTextures(StickerState* st) {
	if (!st->editorVisible || st->folded) return;
	if (st->tab == 0) {
		for (int r = 0; r < (int)st->libView.size(); ++r)
			if (st->libList.RowVisible(r)) EnsureTexture(st, st->stickers[st->libView[r]]);
	}
	else {
		const std::vector<int> lib = FilteredStickers(st);
		for (int r = 0; r < (int)lib.size(); ++r)
			if (st->placeLibList.RowVisible(r)) EnsureTexture(st, st->stickers[lib[r]]);
	}
}

// 作る・貼るの欄の確定・取り消しを受け取る。
// パネルの外を押して確定した時は、画面の物を選び直す前に受け取る（前に選んでいた物に当てるため）
void TakeEditorResults(StickerState* st) {
	if (st->scaleField.TakeResult() == UiTextField::kCommitted) {
		float v = 1.0f;
		if (!ParseScale(st->scaleField.text, v)) v = 1.0f;
		st->scaleField.text = FormatScale(v);
	}
	st->nameField.TakeResult();
	st->actionField.TakeResult();
	st->searchField.TakeResult();
	st->libSearch.TakeResult();
	if (st->layoutNameField.TakeResult() == UiTextField::kCommitted) {
		Layout* L = Editing(st);
		if (L && Trim(st->layoutNameField.text) != L->name) L->dirty = true;   // 名前を変えたら保存が要る
	}
	const UiTextField::Result rx = st->xField.TakeResult();
	const UiTextField::Result ry = st->yField.TakeResult();
	if (rx == UiTextField::kCommitted || ry == UiTextField::kCommitted) ApplyPositionFields(st);
	if (rx == UiTextField::kCanceled || ry == UiTextField::kCanceled) st->shownValid = false;
	const UiTextField::Result rs = st->itemScaleField.TakeResult();
	if (rs == UiTextField::kCommitted) ApplyItemScale(st);
	else if (rs == UiTextField::kCanceled) st->shownValid = false;
}

// 市松模様（透明な所が分かるように）
static void DrawChecker(const DrawContext* dc, const RECT& r) {
	const int c = 8;
	for (int y = (int)r.top; y < (int)r.bottom; y += c)
		for (int x = (int)r.left; x < (int)r.right; x += c) {
			const bool dark = (((x - (int)r.left) / c + (y - (int)r.top) / c) & 1) != 0;
			const float v = dark ? 0.30f : 0.25f;
			const RECT t{ x, y, x + c < (int)r.right ? x + c : (int)r.right, y + c < (int)r.bottom ? y + c : (int)r.bottom };
			dc->FillRect(dc->impl, t, v, v, v, 1.0f);
		}
}

// プレビューに使う画像（選んだ画像か、直しているステッカー）。無い・読み途中は 0
static int PreviewTexture(StickerState* st, int& w, int& h) {
	if (!st->pickedPath.empty() && st->pickedW > 0) {
		w = st->pickedW; h = st->pickedH;
		if (st->previewPath != st->pickedPath) {   // 選び直したら読み直す（同じ画像は基盤が使い回す）
			st->previewPath = st->pickedPath;
			st->previewTex = st->host->asset->LoadImageAsync
				? st->host->asset->LoadImageAsync(st->host->host, st->pickedPath.c_str()) : 0;
			st->previewLoading = st->previewTex > 0 && st->host->asset->GetImageState
				&& st->host->asset->GetImageState(st->host->host, st->previewTex) == 0;
		}
		return st->previewLoading ? 0 : st->previewTex;
	}
	if (st->editSticker >= 0 && st->editSticker < (int)st->stickers.size()) {
		Sticker& k = st->stickers[st->editSticker];
		EnsureTexture(st, k);
		w = k.srcW; h = k.srcH;
		return (k.tex > 0 && !k.texLoading) ? k.tex : 0;
	}
	return 0;
}

// プレビュー：左は画像を枠に合わせて（何の画像か）、右は画面の中での大きさ（貼った時の大きさの感じ）
static void DrawPreview(StickerState* st, const DrawContext* dc, float scale) {
	const UiStyle& s = st->style;
	const RECT left{ 10, kPreviewY, 200, kPreviewY + kPreviewH };
	const RECT area{ 212, kPreviewY, kEditorW - 10, kPreviewY + kPreviewH };
	int w = 0, h = 0;
	const int tex = PreviewTexture(st, w, h);
	DrawChecker(dc, left);
	if (tex > 0 && w > 0 && h > 0 && dc->DrawImage) {
		const RECT f = UiFitRect(RECT{ left.left + 6, left.top + 6, left.right - 6, left.bottom - 6 }, w, h);
		dc->DrawImage(dc->impl, Placement{ Anchor::TopLeft, (int)f.left, (int)f.top, (int)(f.right - f.left), (int)(f.bottom - f.top) }, tex, 0);
	}
	else if (w <= 0) UiDrawSmall(dc, left, (int)left.left + 10, "画像を選ぶと、ここに出ます", s.faint, s);

	// 画面の枠（見る画面の縦横の比のまま、右の場所に収める）とタスクバー
	(void)area;
	const PreviewGeo g = PreviewGeometry(st, scale);
	Fill(dc, g.scr, UiColor{ 0.14f, 0.14f, 0.15f, 1 }, 1.0f);
	Fill(dc, RECT{ g.scr.left, g.scr.bottom - 8, g.scr.right, g.scr.bottom }, UiColor{ 0.24f, 0.24f, 0.25f, 1 }, 1.0f);
	UiDrawFrame(dc, g.scr, s.dim);
	char cap[64];
	if (g.has) {
		// 画面の枠の外にはみ出した分は描かない（実際の画面でも見切れるので）
		if (dc->SetClip) dc->SetClip(dc->impl, &g.scr);
		if (tex > 0 && dc->DrawImage)
			dc->DrawImage(dc->impl, Placement{ Anchor::TopLeft, (int)g.stk.left, (int)g.stk.top,
				(int)(g.stk.right - g.stk.left), (int)(g.stk.bottom - g.stk.top) }, tex, 0);
		else Fill(dc, g.stk, s.item, 1.0f);
		if (st->previewDragging) UiDrawFrame(dc, g.stk, UiColor{ 1, 1, 1, 0.9f });
		if (dc->SetClip) dc->SetClip(dc->impl, nullptr);
		UiDrawFrame(dc, g.scr, s.dim);   // はみ出した画像に隠れた枠を描き直す
		sprintf_s(cap, "幅の %d%%", (int)(g.pw * 100.0f / g.sw + 0.5f));
	}
	else cap[0] = '\0';
	const RECT capRow{ 10, kPreviewY + kPreviewH + 2, kEditorW - 10, kPreviewY + kPreviewH + 26 };
	UiDrawSmall(dc, capRow, 12, "画像", s.faint, s);
	if (cap[0]) UiDrawSmall(dc, capRow, (int)g.scr.left, cap, s.dim, s);
}

// 見る画面のプルダウンの文字（0 はこのPCの画面の大きさ）
static void MonitorLabels(StickerState* st, const char* out[kMonitorCount], std::string& self) {
	int sw = 0, sh = 0;
	if (st->host->surface->GetScreenSize) st->host->surface->GetScreenSize(st->host->host, &sw, &sh);
	char buf[48];
	sprintf_s(buf, "この画面 %d×%d", sw, sh);
	self = buf;
	static const char* const kFixed[] = { "", "1366×768", "1920×1080", "2560×1440", "3840×2160" };
	out[0] = self.c_str();
	for (int i = 1; i < kMonitorCount; ++i) out[i] = kFixed[i];
}

static void DrawCreateTab(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	const int W = kEditorW;
	const bool editing = st->editSticker >= 0 && st->editSticker < (int)st->stickers.size();
	const bool picked = (!st->pickedPath.empty() || editing) && st->pickedW > 0;
	BuildLibView(st);       // 作った・消した直後でも、今の中身で描く

	if (editing) {
		// 直している時：上の行を「編集中：名前」の帯にして、右端に「画像を替える」
		const RECT band{ 10, 84, W - 10, 112 };
		Fill(dc, band, s.item, 0.6f);
		UiDrawFrame(dc, band, s.accent);
		std::string label = "編集中：" + st->stickers[st->editSticker].name;
		if (!st->pickedPath.empty()) label += "（画像を替える）";
		UiDrawTextClipped(dc, RECT{ band.left, band.top, st->btnPick.rect.left - 6, band.bottom }, label.c_str(), 8);
		UiDrawButton(dc, st->btnPick, "画像を替える", s);
	}
	else {
		UiDrawButton(dc, st->btnPick, "画像を選ぶ", s);
		const RECT r{ st->btnPick.rect.right + 10, st->btnPick.rect.top, W - 10, st->btnPick.rect.bottom };
		if (picked) {
			const size_t sl = st->pickedPath.find_last_of("\\/");
			const std::string file = sl == std::string::npos ? st->pickedPath : st->pickedPath.substr(sl + 1);
			UiDrawTextClipped(dc, r, file.c_str(), 0);
		}
		else DimIn(dc, "PNG・JPG・GIF・BMP", (int)r.left, r, s);
	}
	{
		float pv = 1.0f;
		if (!ParseScale(st->scaleField.text, pv)) pv = 1.0f;
		DrawPreview(st, dc, pv);
	}

	// 「W × H px」の直後に「× [倍率]」、続けて仕上がりの大きさ。欄は文字の幅に合わせて詰める
	char size[64], result[64];
	if (picked) sprintf_s(size, "%d × %d px", st->pickedW, st->pickedH);
	else        sprintf_s(size, "- × - px");
	const RECT row{ 10, kSizeRowY, W - 10, kSizeRowY + 26 };
	if (picked) LabelIn(dc, size, 12, row);
	else DimIn(dc, size, 12, row, s);
	const int mulX = 12 + TextW(dc, size) + 12;
	DimIn(dc, "×", mulX, row, s);
	const int fx = mulX + TextW(dc, "×") + 8;
	st->scaleField.rect.left = fx;               // 次のフレームの当たり判定もこの位置で
	st->scaleField.rect.right = fx + 60;
	UiDrawTextField(dc, st->scaleField, s);
	float v = 1.0f;
	if (picked && ParseScale(st->scaleField.text, v)) {
		sprintf_s(result, "＝ %d × %d px", (int)(st->pickedW * v), (int)(st->pickedH * v));
		LabelIn(dc, result, fx + 60 + 10, row);
	}

	UiDrawTextFieldHint(dc, st->nameField, "名前（空なら画像の名前）", s);
	// 機能：きっかけ（クリックした時）→ すること。きっかけは行を足して広げる
	{
		const RECT box{ 10, 344, W - 10, 444 };
		Fill(dc, box, s.item, 0.25f);
		UiDrawFrame(dc, box, Faded(s.dim, 0.35f));
		const RECT head{ box.left, box.top + 2, box.right, box.top + 28 };
		LabelIn(dc, "機能", 18, head);
		DimIn(dc, "押した時などに、ステッカーがすること", 18 + TextW(dc, "機能") + 12, head, s);
		DimIn(dc, "クリックした時", 18, st->clickDrop.rect, s);
		if (st->clickDrop.selected == kClickOpen) {
			UiDrawTextFieldHint(dc, st->actionField, "URL・ファイル・アプリ", s);
			UiDrawButton(dc, st->btnBrowseAction, "参照", s);
		}
	}
	if (editing) {
		DrawAccentButton(dc, st->btnCreate, "保存", true, s);
		UiDrawButton(dc, st->btnCancelEdit, "取り消し", s);
	}
	else DrawAccentButton(dc, st->btnCreate, "作る", picked, s);
	Fill(dc, RECT{ 10, st->btnCreate.rect.bottom + 9, W - 10, st->btnCreate.rect.bottom + 10 }, s.dim, 0.3f);

	UiDrawTextFieldHint(dc, st->libSearch, "ステッカーを探す", s);
	UiDrawButton(dc, st->btnLibSort, st->libSort == 0 ? "並び：新しい順" : "並び：名前順", s);
	const UiList& l = st->libList;
	DrawListBack(dc, l, s);
	for (int r = 0; r < (int)st->libView.size(); ++r) {
		if (!l.RowVisible(r)) continue;
		const Sticker& k = st->stickers[st->libView[r]];
		DrawRowBack(dc, l, r, s);
		RECT rr = ListRow(l, r);
		if (!k.action.empty()) { DrawLinkMark(dc, (int)rr.right - 20, (rr.top + rr.bottom) / 2 - 6, s.accent); rr.right -= 26; }
		if (st->libView[r] == st->editSticker) {
			// 直している物に札（どれを直しているか、一覧でも分かるように）
			const char* tag = "編集中";
			const int tw = UiSmallWidth(dc, tag, s) + 12;
			const RECT chip{ rr.right - tw - 6, rr.top + 8, rr.right - 6, rr.bottom - 8 };
			UiDrawFrame(dc, chip, UiColor{ 1, 1, 1, 0.9f });
			UiDrawSmall(dc, chip, (int)chip.left + 6, tag, UiColor{ 1, 1, 1, 1 }, s);
			rr.right = chip.left - 4;
		}
		DrawImageRow(st, dc, rr, k, k.name.c_str(), false);
	}
	if (st->libView.empty()) {
		if (!st->libSearch.text.empty()) DimIn(dc, "見つかりません", (int)l.rect.left + 12, l.RowRect(0), s);
		else DimIn(dc, "まだありません。上で画像を選んで「作る」", (int)l.rect.left + 12, l.RowRect(0), s);
	}
	DrawListFrame(dc, l, s);
	UiDrawButton(dc, st->btnImportSticker, "インポート", s);
	UiDrawButton(dc, st->btnOpenFolder, "フォルダを開く", s);
	UiDrawButton(dc, st->btnRescan, "Reload", s);
	const bool sel = st->selSticker >= 0 && st->selSticker < (int)st->stickers.size() && !st->stickers[st->selSticker].removed;
	const bool own = sel && st->stickers[st->selSticker].owner.empty();
	DrawButtonEnabled(dc, st->btnEditSticker, "編集", own, s);
	DrawButtonArmable(st, dc, st->btnDeleteSticker, "削除", sel);

	const RECT area = DrawDetailFrame(st, dc, RECT{ 10, st->btnRescan.rect.bottom + 8, W - 10, kEditorH - 10 });
	std::string text = st->editorHint;
	if (text.empty() && editing) text = "上の欄で直して「保存」。やめる時は「取り消し」";
	else if (text.empty() && sel) {
		const Sticker& k = st->stickers[st->selSticker];
		char buf[96];
		sprintf_s(buf, "%d × %d px  × %s", k.srcW, k.srcH, FormatScale(k.scale).c_str());
		text = k.name + "  " + buf + (k.action.empty() ? std::string() : "\nクリックで開く：" + k.action)
			+ (own ? "\n「編集」かダブルクリックで、上の欄に読み込んで直せます" : "");
	}
	else if (text.empty()) text = "一覧で選ぶと、ここに中身が出ます";
	UiFont(dc, s.fontText);   // 説明は読ませる文の大きさ
	UiDrawTextWrapped(dc, area, text.c_str(), s.padX - 2);
	UiFont(dc, 0);

	// プルダウンは開くと他に重なるので最後に描く（開いている方を後に）
	{
		const char* labels[kMonitorCount];
		std::string self;
		MonitorLabels(st, labels, self);
		UiFont(dc, s.fontSmall);
		if (!st->monitorDrop.open) UiDrawDropdown(dc, st->monitorDrop, labels, s);
		UiFont(dc, 0);
		UiDrawDropdown(dc, st->clickDrop, kClickKindLabel, s);
		UiFont(dc, s.fontSmall);
		if (st->monitorDrop.open) UiDrawDropdown(dc, st->monitorDrop, labels, s);
		UiFont(dc, 0);
	}
}

static void DrawPlaceTab(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	const int W = kEditorW;
	const Layout* L = Editing(st);
	if (!L) return;
	const bool full = !PositionOnly(*L);

	UiDrawTextFieldHint(dc, st->layoutNameField, "レイアウトの名前", s);
	DrawCheck(dc, st->btnOthers, st->hideOthers, "ほかを隠す", s);
	const bool unsaved = L->dirty || L->draft;
	DrawAccentButton(dc, st->btnSave, unsaved ? "Save *" : "Save", unsaved, s);

	const RECT heads{ 10, 118, W - 10, 140 };
	DimIn(dc, "ステッカー", 12, heads, s);
	DimIn(dc, "貼った物（上が手前）", (int)st->itemList.rect.left + 2, heads, s);

	// ステッカー（検索で絞る）
	UiDrawTextFieldHint(dc, st->searchField, "探す", s);
	const std::vector<int> lib = FilteredStickers(st);
	DrawListBack(dc, st->placeLibList, s);
	for (int r = 0; r < (int)lib.size(); ++r) {
		if (!st->placeLibList.RowVisible(r)) continue;
		DrawRowBack(dc, st->placeLibList, r, s);
		const Sticker& k = st->stickers[lib[r]];
		DrawImageRow(st, dc, ListRow(st->placeLibList, r), k, k.name.c_str(), false);
	}
	if (lib.empty()) DimIn(dc, st->searchField.text.empty() ? "ステッカーがありません" : "見つかりません",
		(int)st->placeLibList.rect.left + 10, st->placeLibList.RowRect(0), s);
	DrawListFrame(dc, st->placeLibList, s);

	// 貼った物（上ほど手前）
	const UiList& il = st->itemList;
	const int n = (int)L->items.size();
	auto drawItemRow = [&](const RECT& rr, int row) {
		if (row < 0 || row >= n) return;
		const Item& it = L->items[RowToItem(*L, row)];
		const Sticker& k = st->stickers[it.sticker];
		RECT r2 = rr;
		if (EffectiveLayer(*L, it) == MS_LAYER_DESKTOP) r2.right -= DrawChip(dc, (int)rr.right - 4, rr, "Desktop", s.accent) + 6;
		DrawImageRow(st, dc, r2, k, k.name.c_str(), true);
	};
	DrawListBack(dc, il, s);
	for (int r = 0; r < n; ++r) {
		if (!il.RowVisible(r)) continue;
		if (st->itemReorder.dragging && r == st->itemReorder.from) { Fill(dc, ListRow(il, r), s.item, 0.6f); continue; }
		DrawRowBack(dc, il, r, s);
		drawItemRow(ListRow(il, r), r);
	}
	if (n == 0) DimIn(dc, "まだ何も貼っていません", (int)il.rect.left + 10, il.RowRect(0), s);
	DrawListFrame(dc, il, s);
	const RECT& lr = st->placeLibList.rect;
	if (st->itemReorder.dragging && UiHit(lr, st->itemCursorX, st->itemCursorY)) {
		// 掴んだまま左の一覧の上：離すと外す（赤い枠と帯）。掴んだ行はカーソルに付ける
		Fill(dc, lr, s.danger, 0.10f);
		UiDrawFrame(dc, lr, s.danger);
		UiDrawFrame(dc, RECT{ lr.left + 1, lr.top + 1, lr.right - 1, lr.bottom - 1 }, s.danger);
		const RECT strip{ lr.left + 2, lr.bottom - st->lineH - 8, lr.right - 2, lr.bottom - 2 };
		Fill(dc, strip, s.panel, 0.95f);
		UiDrawTextColored(dc, "離すと外す", (int)strip.left + ((int)(strip.right - strip.left) - TextW(dc, "離すと外す")) / 2,
			UiTextTop(dc, strip), s.danger);
		DrawGhost(dc, st->itemCursorX, st->itemCursorY, 230, il.rowHeight, s.danger, s,
			[&](const RECT& g) { drawItemRow(g, st->itemReorder.from); });
	}
	else DrawReorder(dc, il, st->itemReorder, st->itemCursorY, s, drawItemRow);

	// 左の一覧から掴んでいる時：右の一覧の上なら入る位置に線。掴んだ物はカーソルに付ける
	if (st->libDragging && st->libDragSticker >= 0 && st->libDragSticker < (int)st->stickers.size()) {
		if (UiHit(il.rect, st->itemCursorX, st->itemCursorY)) {
			UiDrawFrame(dc, RECT{ il.rect.left + 1, il.rect.top + 1, il.rect.right - 1, il.rect.bottom - 1 }, s.accent);
			UiDrawFrame(dc, il.rect, s.accent);
			int y = (int)il.rect.top + (DropRow(st, st->itemCursorY) - il.scroll) * il.rowHeight;
			if (y > (int)il.rect.bottom - 3) y = (int)il.rect.bottom - 3;
			Fill(dc, RECT{ il.rect.left + 2, y - 1, il.rect.right - 12, y + 2 }, s.accent, 1.0f);
		}
		const Sticker& k = st->stickers[st->libDragSticker];
		DrawGhost(dc, st->itemCursorX, st->itemCursorY, 230, st->placeLibList.rowHeight, s.accent, s,
			[&](const RECT& g) { DrawImageRow(st, dc, g, k, k.name.c_str(), false); });
	}

	const Item* it = Selected(st);
	DrawAccentButton(dc, st->btnAdd, "貼る ▶", st->placeLibList.selected >= 0, s);
	DrawButtonEnabled(dc, st->btnRemoveItem, "外す", it != nullptr, s);
	DrawButtonEnabled(dc, st->btnFront, "▲ 手前", it != nullptr, s);
	DrawButtonEnabled(dc, st->btnBack, "▼ 奥", it != nullptr, s);

	// 選んだ1枚の設定（枠で囲む）
	const RECT group{ 10, 356 + kPlaceDy, W - 10, 490 + kPlaceDy };
	Fill(dc, group, s.item, 0.25f);
	UiDrawFrame(dc, group, Faded(s.dim, 0.35f));
	if (!it) {
		DimIn(dc, "貼った物か、画面の物を選ぶと、ここで調整できます", (int)group.left + 12, RECT{ group.left, group.top, group.right, group.top + 40 }, s);
	}
	else {
		const Sticker& k = st->stickers[it->sticker];
		UiDrawTextClipped(dc, RECT{ group.left, group.top + 2, group.right, group.top + 28 }, k.name.c_str(), s.padX);
		DimIn(dc, "基準", 18, st->anchorDrop.rect, s);
		DimIn(dc, "X", (int)st->xField.rect.left - 16, st->xField.rect, s);
		DimIn(dc, "Y", (int)st->yField.rect.left - 16, st->yField.rect, s);
		UiDrawTextField(dc, st->xField, s);
		UiDrawTextField(dc, st->yField, s);
		DrawCheck(dc, st->btnAutoAnchor, st->autoAnchor, "自動", s);

		DimIn(dc, "倍率", 18, st->itemScaleField.rect, s);
		if (full) UiDrawTextField(dc, st->itemScaleField, s);
		else DrawButtonEnabled(dc, UiButton{ st->itemScaleField.rect }, FormatScale(it->scale).c_str(), false, s);
		DimIn(dc, "触り方", (int)st->btnInteract[0].rect.left - 58, st->btnInteract[0].rect, s);
		for (int i = 0; i < 3; ++i)
			DrawSelectable(dc, st->btnInteract[i], it->interact == kInteractOrder[i], kInteractLabel[kInteractOrder[i]], s, full);

		DimIn(dc, "層", 18, st->btnLayer[0].rect, s);
		const bool layerFree = full && L->layerMode == kLayerDefault;
		const int layer = EffectiveLayer(*L, *it);
		DrawSelectable(dc, st->btnLayer[0], layer == MS_LAYER_OVERLAY, "Overlay", s, layerFree);
		DrawSelectable(dc, st->btnLayer[1], layer == MS_LAYER_DESKTOP, "Desktop", s, layerFree);
		if (full && L->layerMode != kLayerDefault)
			DimIn(dc, "管理画面でレイアウトごと指定中", (int)st->btnLayer[1].rect.right + 10, st->btnLayer[1].rect, s);
	}

	std::string hint = st->editorHint;
	if (hint.empty() && PositionOnly(*L)) hint = "「使うだけ」で受け取ったレイアウトです。同梱のステッカーの貼り外しと、位置・重なり順だけ変えられます";
	const RECT area = DrawDetailFrame(st, dc, RECT{ 10, group.bottom + 8, W - 10, kEditorH - 10 });
	UiDrawTextWrapped(dc, area, hint.c_str(), s.padX - 2);

	// プルダウンは開くと他に重なるので最後に描く
	if (it) UiDrawDropdown(dc, st->anchorDrop, kAnchorLabel, s);
}

void DrawEditor(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	st->lineH = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
	const int W = dc->width, H = dc->height;
	if (st->canvasDragging) {   // 貼った物を動かしている間は薄く（下が見えるように）
		Fill(dc, RECT{ 0, 0, W, H }, s.panel, 0.2f);
		UiDrawTextColored(dc, "ステッカーを作る・貼る", 12, UiTextTop(dc, RECT{ 0, 8, W, 36 }), Faded(s.dim, 0.6f));
		return;
	}
	Fill(dc, RECT{ 0, 0, W, H }, s.panel, s.panel.a);
	DrawTitleRow(dc, W, "ステッカーを作る・貼る", s);
	UiDrawButton(dc, st->btnFold, st->folded ? "□" : "－", s);
	DrawButtonArmable(st, dc, st->btnCloseEditor, "×");

	if (st->folded) {   // 畳んでいる時は、選んでいる物の名前と位置を1行で
		const RECT line{ 10, kTitleBottom + 2, W - 10, H - 2 };
		const Layout* L = Editing(st);
		const Item* it = Selected(st);
		std::string text;
		if (st->tab == 1 && it) {
			char buf[64];
			sprintf_s(buf, "   %s  X %d  Y %d", kAnchorLabel[AnchorIndex(it->pl.anchor)], it->pl.offX, it->pl.offY);
			text = st->stickers[it->sticker].name + buf;
		}
		else if (L) text = "編集中：" + LayoutName(*L);
		if (!text.empty()) UiDrawTextColored(dc, UiEllipsize(dc, text.c_str(), (int)(line.right - line.left) - 8).c_str(),
			(int)line.left + 2, UiTextTop(dc, line), s.dim);
		return;
	}
	DrawSelectable(dc, st->btnTabCreate, st->tab == 0, "作る", s);
	DrawSelectable(dc, st->btnTabPlace, st->tab == 1, "貼る", s);
	if (st->tab == 0) DrawCreateTab(st, dc);
	else DrawPlaceTab(st, dc);
}
