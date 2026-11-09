#include "ManagerPanel.h"
#include "../platform/FileUtil.h"
#include "../logic/Display.h"
#include "../store/StickerStore.h"
#include "../logic/Editing.h"
#include "../logic/Layouts.h"
#include "../logic/Presets.h"
#include "PanelParts.h"
#include <algorithm>
#include <cstdio>

// 部品の置き場所（パネルの左上からの座標）。文字の幅で決まる物は、描く時に詰め直す
void LayoutManagerPanel(StickerState* st) {
	const int W = kManagerW;
	st->btnMgrClose.rect = RECT{ W - 40, 8, W - 10, 36 };
	st->btnOpenEditor.rect = RECT{ W - 46 - 100, 8, W - 46, 36 };
	st->btnTabPreset.rect = RECT{ 10, 48, 120, 76 };
	st->btnTabLayout.rect = RECT{ 120, 48, 230, 76 };
	st->mgrSearch.rect = RECT{ 10, 84, 200, 110 };
	st->mgrSearch.maxChars = 32;
	st->btnFilterAll.rect = RECT{ 206, 84, 254, 110 };
	st->btnFilterShown.rect = RECT{ 254, 84, 322, 110 };
	st->btnSort.rect = RECT{ W - 10 - 140, 116, W - 10, 138 };
	st->mgrList.rect = RECT{ 10, 142, W - 10, 142 + 30 * 6 };
	st->mgrList.rowHeight = 30;
	int y = 330;
	// プリセットのタブ
	st->presetNameField.rect = RECT{ 10, y, 186, y + 26 };
	st->presetNameField.maxChars = 32;
	st->btnPresetSave.rect = RECT{ W - 10 - 60 - 6 - 70, y, W - 10 - 60 - 6, y + 26 };
	st->btnPresetDelete.rect = RECT{ W - 10 - 60, y, W - 10, y + 26 };
	st->btnPresetAdd.rect = RECT{ 10, y + 34, W - 10, y + 62 };
	// レイアウトのタブ
	st->btnDelLayout.rect = RECT{ W - 10 - 56, y, W - 10, y + 26 };
	st->btnEdit.rect = RECT{ W - 10 - 56 - 6 - 56, y, W - 10 - 56 - 6, y + 26 };
	st->layerDrop.rect = RECT{ 40, y, 160, y + 26 };   // 左に「層」の文字
	st->layerDrop.count = 3;
	st->layerDrop.rowHeight = 24;
	st->layerDrop.limitBottom = kManagerH;
	st->btnExport.rect = RECT{ W - 10 - 110, y + 34, W - 10, y + 60 };
	st->btnImportLayout.rect = RECT{ W - 10 - 110 - 6 - 100, y + 34, W - 10 - 110 - 6, y + 60 };
	// 書き出し方を選ぶ時は、詳細欄の中に出す
	const int d = y + 70;
	st->btnExportFree.rect = RECT{ 18, d + 32, W - 18, d + 64 };
	st->btnExportPosition.rect = RECT{ 18, d + 70, W - 18, d + 102 };
	st->btnExportCancel.rect = RECT{ W - 18 - 90, d + 110, W - 18, d + 136 };
}

static bool ManagerCanReorder(StickerState* st) {
	return st->mgrSort[st->mgrTab] == 0 && st->mgrFilter[st->mgrTab] == 0 && Trim(st->mgrSearch.text).empty();
}

// 検索・表示・並びから、一覧に出す行を組み直す（毎フレーム。数は多くないので作り直す）
//   プリセット … 自分の順は presets の順
//   レイアウト … 重なり順は上ほど手前（layouts の後ろから並べる。貼るタブの「貼った物」と同じ向き）
//   検索：語＝名前。プリセットは「@語」で中のレイアウトの名前でも探せる
static void BuildManagerView(StickerState* st) {
	std::vector<int>& v = st->mgrView;
	v.clear();
	const UiQuery q = UiQuery::Parse(st->mgrSearch.text.c_str());
	const bool shownOnly = st->mgrFilter[st->mgrTab] == 1;
	if (st->mgrTab == 0) {
		for (int i = 0; i < (int)st->presets.size(); ++i) {
			const Preset& p = st->presets[i];
			if (shownOnly && !PresetOn(st, p)) continue;
			std::string inside;
			for (const PresetEntry& e : p.layouts) { inside += e.name; inside += ' '; }
			if (!q.Match(p.name.c_str(), inside.c_str(), "")) continue;
			v.push_back(i);
		}
		if (st->mgrSort[0] == 1)
			std::stable_sort(v.begin(), v.end(), [&](int a, int b) { return NameLess(st->presets[a].name, st->presets[b].name); });
	}
	else {
		for (int i = (int)st->layouts.size() - 1; i >= 0; --i) {
			const Layout& L = st->layouts[i];
			if (shownOnly && !L.shown && !IsEditing(st, L)) continue;
			if (!q.Match(LayoutName(L).c_str(), "", "")) continue;
			v.push_back(i);
		}
		if (st->mgrSort[1] == 1)
			std::stable_sort(v.begin(), v.end(), [&](int a, int b) { return NameLess(LayoutName(st->layouts[a]), LayoutName(st->layouts[b])); });
	}
	st->mgrList.count = (int)v.size();
	st->mgrList.ScrollBy(0);
	const int sel = st->mgrTab == 0 ? st->selPreset : st->selLayout;
	st->mgrList.selected = -1;
	for (int r = 0; r < (int)v.size(); ++r) if (v[r] == sel) { st->mgrList.selected = r; break; }
}

static void SwitchManagerTab(StickerState* st, int tab) {
	if (st->mgrTab == tab) return;
	st->mgrTab = tab;
	st->mgrSearch.text.clear();
	st->mgrSearch.caret = 0;
	st->mgrList.scroll = 0;
	st->mgrReorder.Reset();
	st->layerDrop.Close();
	st->exportPicking = false;
	Disarm(st);
}

void UpdateManager(StickerState* st, int mx, int my, bool down, bool pressed, bool released, double deltaMs) {
	std::string& hint = st->managerHint;
	hint.clear();
	const int tab = st->mgrTab;

	// 1段目
	if (st->btnMgrClose.Update(mx, my, down, pressed, released)) {
		st->managerVisible = false;
		st->exportPicking = false;
		st->layerDrop.Close();
		st->mgrReorder.Reset();
		return;
	}
	if (st->btnOpenEditor.Update(mx, my, down, pressed, released)) {
		st->editorVisible = true;
		BringPanel(st, kEditor);
	}
	Hint(hint, st->btnOpenEditor, "画像からステッカーを作る・レイアウトに貼る画面を出します");

	// 層のプルダウンは他より先に見る（開くと下の部品に重なる。開いている間の押下は下へ渡さない）
	if (tab == 1 && ManagerSelected(st) && !st->exportPicking) {
		st->layerDrop.selected = ManagerSelected(st)->layerMode;
		const int a = st->layerDrop.Update(mx, my, pressed);
		if (a >= 0) SetLayerMode(st, a);
		if (st->layerDrop.consumed) pressed = false;
		if (st->layerDrop.open || st->layerDrop.hovered)
			hint = "このレイアウトの層。Default＝貼った1枚ごとの設定のまま／Overlay＝全部いつも手前／Desktop＝全部ウィンドウの奥";
	}
	else st->layerDrop.Close();

	if (st->btnTabPreset.Update(mx, my, down, pressed, released)) { SwitchManagerTab(st, 0); return; }
	if (st->btnTabLayout.Update(mx, my, down, pressed, released)) { SwitchManagerTab(st, 1); return; }

	// 2段目：検索・表示
	st->mgrSearch.Update(mx, my, down, pressed, released);
	if (UiHit(st->mgrSearch.rect, mx, my))
		hint = tab == 0 ? "名前で探す。@ を付けると中のレイアウトの名前（例 @仕事用）。空白で and、| で or、- で not"
		                : "名前で探す。空白で and、| で or、- で not";
	if (st->btnFilterAll.Update(mx, my, down, pressed, released)) st->mgrFilter[tab] = 0;
	if (st->btnFilterShown.Update(mx, my, down, pressed, released)) st->mgrFilter[tab] = 1;
	if (st->btnSort.Update(mx, my, down, pressed, released)) st->mgrSort[tab] ^= 1;
	Hint(hint, st->btnSort, tab == 0 ? "自分の順（≡ で並べ替えた順）／名前順"
	                                 : "重なり順（上ほど手前。≡ で並べ替え）／名前順");

	// プリセットの名前の欄。欄の外を押した時の確定は、一覧で選び直す前に受け取る
	//（別のプリセットの名前にならないように）
	if (tab == 0 && SelectedPreset(st)) {
		st->presetNameField.Update(mx, my, down, pressed, released);
		if (st->presetNameField.TakeResult() == UiTextField::kCommitted) RenamePreset(st);
		if (UiHit(st->presetNameField.rect, mx, my)) hint = "選んだプリセットの名前。打って Enter で変わります";
	}

	// 一覧
	BuildManagerView(st);
	const bool canReorder = ManagerCanReorder(st);
	const LONG hot = UiListHotBottom(st->mgrList);
	const bool inList = UiHit(st->mgrList.rect, mx, my) && my < hot;
	if (pressed && canReorder && inList) ArmReorder(st->mgrReorder, st->mgrList, mx, my);
	const int row = st->mgrList.Update(mx, my, pressed && inList);
	if (!inList) st->mgrList.hoveredRow = -1;
	if (row >= 0 && row < (int)st->mgrView.size()) {
		const int idx = st->mgrView[row];
		const bool onDot = mx >= st->mgrList.rect.left + kGripW && mx < st->mgrList.rect.left + kGripW + kDotW;
		ClearMessage(st);
		if (tab == 0) {
			st->selPreset = idx;
			st->presetNameField.text = st->presets[idx].name;
			if (onDot) TogglePreset(st, idx);
		}
		else {
			st->selLayout = idx;
			st->exportPicking = false;
			if (onDot) ToggleShown(st, idx);
		}
	}
	if (canReorder) {
		int fromRow = -1, toRow = -1;
		if (st->mgrReorder.Update(st->mgrList, mx, my, down, pressed && inList, released, deltaMs, fromRow, toRow)) {
			if (tab == 0) MovePresetOrder(st, fromRow, toRow);
			else {
				const int n = (int)st->layouts.size();
				MoveLayoutOrder(st, n - 1 - fromRow, n - 1 - toRow);   // 一覧は上ほど手前（並びの後ろ）
			}
		}
	}
	else st->mgrReorder.Reset();
	st->mgrCursorY = my;
	WheelList(st, st->mgrList, mx, my);
	// 一覧の上にカーソルを乗せただけでは説明を変えない（選んだ物の説明が、読んでいる途中で消えないように）。
	// 一覧の使い方は、何も選んでいない時の説明に出す（ManagerUsage）

	if (tab == 0) {
		if (st->btnPresetSave.Update(mx, my, down, pressed, released)) OverwritePreset(st);
		Hint(hint, st->btnPresetSave, "選んだプリセットを、今出しているレイアウトの組み合わせで上書きします");
		if (st->btnPresetDelete.Update(mx, my, down, pressed, released)) DeletePreset(st);
		Hint(hint, st->btnPresetDelete, "選んだプリセットを消します（2回押し。中のレイアウトは消えません）");
		if (SelectedPreset(st)) {
			// 説明は出さない（ボタンは詳細欄の中にあるので、説明に替わると押す前に消えてしまう）
			if (st->btnPresetKey.Update(mx, my, down, pressed, released)) OpenPresetHotkey(st, st->selPreset);
		}
		else st->btnPresetKey.rect = RECT{};
		if (st->btnPresetAdd.Update(mx, my, down, pressed, released)) AddPreset(st);
		Hint(hint, st->btnPresetAdd, "今出しているレイアウトの組み合わせに、名前を付けて残します");
		return;
	}

	if (st->btnEdit.Update(mx, my, down, pressed, released)) {
		if (ManagerSelected(st)) BeginEdit(st, st->selLayout);
		else st->message = "レイアウトを選んでください";
	}
	Hint(hint, st->btnEdit, "選んだレイアウトを「作る・貼る」の貼るタブで編集します");
	if (st->btnDelLayout.Update(mx, my, down, pressed, released)) DeleteLayout(st);
	Hint(hint, st->btnDelLayout, "選んだレイアウトを消します（2回押し）");

	if (st->exportPicking) {
		if (st->btnExportFree.Update(mx, my, down, pressed, released)) { st->exportPicking = false; ExportLayout(st, kEditFree); }
		if (st->btnExportPosition.Update(mx, my, down, pressed, released)) { st->exportPicking = false; ExportLayout(st, kEditPosition); }
		if (st->btnExportCancel.Update(mx, my, down, pressed, released)) st->exportPicking = false;
	}
	if (st->btnImportLayout.Update(mx, my, down, pressed, released)) ImportLayout(st);
	Hint(hint, st->btnImportLayout, "書き出されたレイアウト（layout.json）を、ステッカーごと取り込みます");
	if (st->btnExport.Update(mx, my, down, pressed, released) && CanExport(st)) st->exportPicking = true;
	Hint(hint, st->btnExport, "選んだレイアウトを、使っているステッカーごと exports\\ に書き出します");
}

static bool HasLayouts(StickerState* st) {
	for (const Layout& L : st->layouts) if (!L.draft) return true;
	return false;
}

// 一覧の1行（プリセットかレイアウト）。≡・●○・名前・右端の印
static void DrawManagerRow(StickerState* st, const DrawContext* dc, const RECT& r, int idx, bool grip) {
	const UiStyle& s = st->style;
	if (grip) DrawGrip(dc, r, s);
	const RECT dot{ r.left + kGripW, r.top + 3, r.left + kGripW + kDotW - 2, r.bottom - 3 };
	int right = (int)r.right - 6;
	bool on = false;
	std::string name;
	bool dimName = false;
	if (st->mgrTab == 0) {
		const Preset& p = st->presets[idx];
		on = PresetOn(st, p);
		name = PresetChanged(st, p) ? p.name + " *" : p.name;   // 切り替えた後に手で出し入れした
		const std::string key = PresetHotkeyText(st, idx);
		if (!key.empty()) {
			const int kw = TextW(dc, key.c_str());
			UiDrawTextColored(dc, key.c_str(), right - kw, UiTextTop(dc, r), s.dim);
			right -= kw + 8;
		}
	}
	else {
		const Layout& L = st->layouts[idx];
		on = L.shown;
		name = LayoutName(L);
		dimName = L.draft;
		if (L.dirty || (L.draft && !L.items.empty()))   // 保存していない変更は、左端に目立つ色の帯
			Fill(dc, RECT{ r.left, r.top + 4, r.left + 3, r.bottom - 4 }, s.accent, s.accent.a);
		if (IsEditing(st, L)) right -= DrawChip(dc, right, r, "編集中", s.accent) + 6;
		if (PositionOnly(L)) { DrawLock(dc, right - 14, (r.top + r.bottom) / 2 - 9, s.dim); right -= 20; }
		if (L.layerMode != kLayerDefault) right -= DrawChip(dc, right, r, kLayerModeShort[L.layerMode], s.accent) + 6;
	}
	Fill(dc, dot, s.item, 0.9f);
	if (on) UiDrawTextCentered(dc, dot, "●");
	else {
		const int tw = TextW(dc, "○");
		UiDrawTextColored(dc, "○", (int)dot.left + ((int)(dot.right - dot.left) - tw) / 2, UiTextTop(dc, dot), s.dim);
	}
	const RECT text{ dot.right + 4, r.top, right, r.bottom };
	if (dimName) UiDrawTextColored(dc, UiEllipsize(dc, name.c_str(), (int)(text.right - text.left) - 8).c_str(), (int)text.left + 4, UiTextTop(dc, text), s.dim);
	else UiDrawTextClipped(dc, text, name.c_str(), 4);
}

// 詳細欄の中身（説明が無く、何も選んでいない時）：一覧の使い方
static const char* ManagerUsage(StickerState* st) {
	const bool canReorder = ManagerCanReorder(st);
	if (st->mgrTab == 0)
		return canReorder ? "● で切り替える（出せるプリセットは1つ。もう一度押すとしまう）。≡ を掴むと並べ替え。押して選ぶと、ここに中身が出て、切り替えるキーも付けられます"
		                  : "● で切り替える（出せるプリセットは1つ。もう一度押すとしまう）。押して選ぶと、ここに中身が出て、切り替えるキーも付けられます";
	return canReorder ? "● で出す／しまう（いくつでも重ねて出せる）。≡ を掴むと並べ替え（上ほど手前に重なる）。押して選ぶと、ここに中身が出ます"
	                  : "● で出す／しまう（いくつでも重ねて出せる）。押して選ぶと、ここに中身が出ます";
}

static bool HasManagerSelection(StickerState* st) {
	return st->mgrTab == 0 ? SelectedPreset(st) != nullptr : ManagerSelected(st) != nullptr;
}

// 詳細欄の中身（説明が無い時）：選んでいる物
static void DrawManagerSelection(StickerState* st, const DrawContext* dc, const RECT& area) {
	const UiStyle& s = st->style;
	const int lh = st->lineH;
	const int x = (int)area.left + s.padX - 2;
	int y = (int)area.top;
	if (st->mgrTab == 0) {
		const Preset* p = SelectedPreset(st);
		if (!p) return;
		UiDrawTextClipped(dc, RECT{ area.left, y, area.right, y + lh }, p->name.c_str(), s.padX - 2);
		y += lh + 2;
		// キー：付いているキー（無ければ「なし」）と、キー設定へ連れて行くボタン
		{
			const std::string key = PresetHotkeyText(st, st->selPreset);
			const RECT line{ area.left, y, area.right, y + lh + 4 };
			const int kx = x + UiDrawSmall(dc, line, x, "キー", s.dim, s) + 10;
			UiDrawTextColored(dc, key.empty() ? "なし" : key.c_str(), kx, UiTextTop(dc, line), key.empty() ? s.faint : UiColor{ 1, 1, 1, 1 });
			const char* label = key.empty() ? "キーを付ける" : "キーを変える";
			const int bw = UiSmallWidth(dc, label, s) + 20;
			st->btnPresetKey.rect = RECT{ area.right - bw - 4, line.top, area.right - 4, line.bottom };   // 次の更新の当たり判定もこの位置
			UiFont(dc, s.fontSmall);
			UiDrawButton(dc, st->btnPresetKey, label, s);
			UiFont(dc, 0);
			y = (int)line.bottom + 6;
		}
		if (p->layouts.empty()) { UiDrawTextColored(dc, "（何も出さない）", x + 8, y, s.dim); return; }
		for (const PresetEntry& e : p->layouts) {
			if (y + lh > area.bottom) break;
			const int li = FindLayout(st, e.name);
			const bool shown = li >= 0 && st->layouts[li].shown;
			const RECT row{ area.left, y, area.right, y + lh };
			UiDrawTextColored(dc, shown ? "●" : "○", x + 8, y, shown ? UiColor{ 1, 1, 1, 1 } : s.dim);
			const int nx = x + 8 + TextW(dc, "●") + 8;
			UiDrawTextColored(dc, e.name.c_str(), nx, y, shown ? UiColor{ 1, 1, 1, 1 } : s.dim);
			int cx = nx + TextW(dc, e.name.c_str()) + 10;
			if (li < 0) UiDrawTextColored(dc, "見つからない", cx, y, s.warn);
			else if (e.layerMode != kLayerDefault) {
				const int w = TextW(dc, kLayerModeShort[e.layerMode]) + 10;
				DrawChip(dc, cx + w, row, kLayerModeShort[e.layerMode], s.accent);
			}
			y += lh + 2;
		}
		return;
	}
	const Layout* L = ManagerSelected(st);
	if (!L) return;
	const std::string name = LayoutName(*L);
	Label(dc, name.c_str(), x, y);
	if (PositionOnly(*L)) DrawLock(dc, x + TextW(dc, name.c_str()) + 8, y + (lh - 17) / 2, UiColor{ 1, 1, 1, 0.9f });
	y += lh + 6;
	if (PositionOnly(*L)) {
		UiDrawTextColored(dc, "作った人が「使うだけ」で渡した物", x, y, s.dim); y += lh;
		UiDrawTextColored(dc, "位置と重なり順だけ変えられる", x, y, s.dim); y += lh;
	}
	else if (L->imported) { UiDrawTextColored(dc, "受け取った物（自由に使える）", x, y, s.dim); y += lh; }
	if (L->parsed) {
		const std::string n = "貼った物 " + std::to_string(L->items.size());
		UiDrawTextColored(dc, n.c_str(), x, y, s.dim);
		y += lh;
	}
	if (IsEditing(st, *L)) UiDrawTextColored(dc, "編集中", x, y, s.accent);
}

// 書き出し方を選ぶ（詳細欄の中に出す）
static void DrawExportPicker(StickerState* st, const DrawContext* dc, const RECT& area) {
	const UiStyle& s = st->style;
	const Layout* L = ManagerSelected(st);
	const std::string title = "「" + (L ? L->name : std::string()) + "」を書き出す";
	UiDrawTextClipped(dc, RECT{ area.left, area.top, area.right, area.top + st->lineH }, title.c_str(), s.padX - 2);
	const UiButton& a = st->btnExportFree;
	const UiButton& b = st->btnExportPosition;
	UiDrawButton(dc, a, "", s);
	UiDrawButton(dc, b, "", s);
	LabelIn(dc, "自由に使える", (int)a.rect.left + 10, a.rect);
	DimIn(dc, "相手も編集できる", (int)a.rect.left + 130, a.rect, s);
	DrawLock(dc, (int)b.rect.left + 10, (b.rect.top + b.rect.bottom) / 2 - 9, UiColor{ 1, 1, 1, 0.9f });
	LabelIn(dc, "使うだけ", (int)b.rect.left + 32, b.rect);
	DimIn(dc, "位置と重なり順だけ", (int)b.rect.left + 130, b.rect, s);
	UiDrawButton(dc, st->btnExportCancel, "Cancel", s);
}

void DrawManager(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	st->lineH = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
	const int W = dc->width, H = dc->height;
	if (st->canvasDragging) {   // 貼った物を動かしている間は薄く（下が見えるように）
		Fill(dc, RECT{ 0, 0, W, H }, s.panel, 0.2f);
		UiDrawTextColored(dc, "ステッカー", 12, UiTextTop(dc, RECT{ 0, 8, W, 36 }), Faded(s.dim, 0.6f));
		return;
	}
	Fill(dc, RECT{ 0, 0, W, H }, s.panel, s.panel.a);
	const int tab = st->mgrTab;
	BuildManagerView(st);   // 操作で増減した直後でも、今の中身で描く

	// 1段目
	DrawTitleRow(dc, W, "ステッカー", s);
	DrawAccentButton(dc, st->btnOpenEditor, "作る・貼る", !HasLayouts(st), s);
	UiDrawButton(dc, st->btnMgrClose, "×", s);
	DrawSelectable(dc, st->btnTabPreset, tab == 0, "プリセット", s);
	DrawSelectable(dc, st->btnTabLayout, tab == 1, "レイアウト", s);

	// 2段目：検索・表示
	UiDrawTextFieldHint(dc, st->mgrSearch, tab == 0 ? "プリセットを探す" : "レイアウトを探す", s);
	DrawSelectable(dc, st->btnFilterAll, st->mgrFilter[tab] == 0, "全部", s);
	DrawSelectable(dc, st->btnFilterShown, st->mgrFilter[tab] == 1, "表示中", s);

	// 列の見出しと並び
	{
		const RECT col{ 10, st->btnSort.rect.top, st->btnSort.rect.left - 6, st->btnSort.rect.bottom };
		DimIn(dc, "表示", 12, col, s);
		char buf[64];
		sprintf_s(buf, "%s  %d", tab == 0 ? "プリセット" : "レイアウト", (int)st->mgrView.size());
		DimIn(dc, buf, (int)st->mgrList.rect.left + kGripW + kDotW + 6, col, s);
		const char* sortLabel = st->mgrSort[tab] == 1 ? "並び：名前順" : (tab == 0 ? "並び：自分の順" : "並び：重なり順");
		UiDrawButton(dc, st->btnSort, sortLabel, s);
	}

	// 一覧
	const UiList& l = st->mgrList;
	const bool grip = ManagerCanReorder(st);
	DrawListBack(dc, l, s);
	for (int i = 0; i < (int)st->mgrView.size(); ++i) {
		if (!l.RowVisible(i)) continue;
		if (st->mgrReorder.dragging && i == st->mgrReorder.from) { Fill(dc, ListRow(l, i), s.item, 0.6f); continue; }
		DrawRowBack(dc, l, i, s);
		DrawManagerRow(st, dc, ListRow(l, i), st->mgrView[i], grip);
	}
	if (st->mgrView.empty()) {
		const bool narrowed = !Trim(st->mgrSearch.text).empty() || st->mgrFilter[tab] != 0;
		if (narrowed) DimIn(dc, "見つかりません", (int)l.rect.left + 12, l.RowRect(0), s);
		else if (!HasLayouts(st)) DrawFirstSteps(dc, l.rect, s);
		else {
			const RECT t{ l.rect.left + 12, l.rect.top + 12, l.rect.right - 12, l.rect.bottom };
			const std::vector<std::string> lines = UiWrapText(dc, "レイアウトのタブで ● を押して出してから、下の「＋ 今の表示を残す」で名前を付けて残せます",
				(int)(t.right - t.left), 4);
			for (size_t k = 0; k < lines.size(); ++k)
				UiDrawTextColored(dc, lines[k].c_str(), (int)t.left, (int)t.top + (int)k * st->lineH, s.dim);
		}
	}
	DrawListFrame(dc, l, s);
	DrawReorder(dc, l, st->mgrReorder, st->mgrCursorY, s, [&](const RECT& g, int row) {
		if (row >= 0 && row < (int)st->mgrView.size()) DrawManagerRow(st, dc, g, st->mgrView[row], grip);
	});

	// 一覧の下：選んだ物への操作
	if (tab == 0) {
		const bool sel = SelectedPreset(st) != nullptr;
		if (sel) UiDrawTextFieldHint(dc, st->presetNameField, "名前", s);
		else {
			Fill(dc, st->presetNameField.rect, s.item, s.item.a * 0.4f);
			DimIn(dc, "名前", (int)st->presetNameField.rect.left + s.padX, st->presetNameField.rect, s);
		}
		DrawButtonEnabled(dc, st->btnPresetSave, "上書き", sel, s);
		DrawButtonArmable(st, dc, st->btnPresetDelete, "削除", sel);
		DrawAccentButton(dc, st->btnPresetAdd, "＋ 今の表示を残す", HasLayouts(st) && st->presets.empty(), s);
	}
	else {
		const Layout* L = ManagerSelected(st);
		DimIn(dc, "層", 14, st->layerDrop.rect, s);
		if (!L) DrawButtonEnabled(dc, UiButton{ st->layerDrop.rect }, "Default", false, s);
		DrawButtonEnabled(dc, st->btnEdit, "編集", L != nullptr, s);
		DrawButtonArmable(st, dc, st->btnDelLayout, "削除", L != nullptr);
		UiDrawButton(dc, st->btnImportLayout, "インポート", s);
		DrawButtonEnabled(dc, st->btnExport, "エクスポート", L != nullptr && !PositionOnly(*L), s);
	}

	// 詳細欄
	const RECT box{ 10, st->btnPresetAdd.rect.bottom + 8, W - 10, H - 10 };
	const RECT area = DrawDetailFrame(st, dc, box);
	if (tab == 1 && st->exportPicking) DrawExportPicker(st, dc, area);
	else if (!st->managerHint.empty()) {
		UiFont(dc, s.fontText);   // 説明は読ませる文の大きさ
		UiDrawTextWrapped(dc, area, st->managerHint.c_str(), s.padX - 2);
		UiFont(dc, 0);
	}
	else if (HasManagerSelection(st)) DrawManagerSelection(st, dc, area);
	else {
		UiFont(dc, s.fontText);
		UiDrawTextWrapped(dc, area, ManagerUsage(st), s.padX - 2);
		UiFont(dc, 0);
	}

	// プルダウンは開くと他に重なるので最後に描く
	if (tab == 1 && ManagerSelected(st)) {
		UiDropdown d = st->layerDrop;
		d.selected = ManagerSelected(st)->layerMode;
		UiDrawDropdown(dc, d, kLayerModeShort, s);
	}
}
