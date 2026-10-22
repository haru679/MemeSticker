// ============================================================
//  PanelParts — 2つのパネルで使う見た目と操作の部品
//  基盤の画面（ランチャー・キー設定・設定）と見た目をそろえる：題の行・選べるボタン・
//  ≡・錠前・札・一覧の枠と「▼」・並べ替えの線と掴んだ行・枠で囲んだ詳細欄
// ============================================================
#pragma once
#include "../StickerState.h"

bool NameLess(const std::string& a, const std::string& b);
LONG ListHotBottom(const UiList& l, int lineH);
void ArmReorder(UiListReorder& r, const UiList& l, int mx, int my);
void Hint(std::string& out, const UiButton& b, const char* text);
void WheelList(StickerState* st, UiList& l, int mx, int my);
int TextW(const DrawContext* dc, const char* s);
void Fill(const DrawContext* dc, const RECT& r, const UiColor& c, float a);
UiColor Faded(const UiColor& c, float a);
void Label(const DrawContext* dc, const char* text, int x, int y);
void LabelIn(const DrawContext* dc, const char* text, int x, const RECT& row);
void DimIn(const DrawContext* dc, const char* text, int x, const RECT& row, const UiStyle& s);
void DrawTitleRow(const DrawContext* dc, int W, const char* title, const UiStyle& s);
void DrawButtonEnabled(const DrawContext* dc, const UiButton& b, const char* label, bool enabled, const UiStyle& s);
void DrawAccentButton(const DrawContext* dc, const UiButton& b, const char* label, bool accent, const UiStyle& s);
void DrawButtonArmable(StickerState* st, const DrawContext* dc, const UiButton& b, const char* label, bool enabled = true);
void DrawSelectable(const DrawContext* dc, const UiButton& b, bool on, const char* label, const UiStyle& s, bool enabled = true);
void DrawCheck(const DrawContext* dc, const UiButton& b, bool on, const char* label, const UiStyle& s);
void DrawGrip(const DrawContext* dc, const RECT& row, const UiStyle& s);
void DrawLock(const DrawContext* dc, int x, int y, const UiColor& c);
void DrawLinkMark(const DrawContext* dc, int x, int y, const UiColor& c);
int DrawChip(const DrawContext* dc, int right, const RECT& row, const char* text, const UiColor& c);
void DrawListBack(const DrawContext* dc, const UiList& l, const UiStyle& s);
RECT ListRow(const UiList& l, int i);
void DrawRowBack(const DrawContext* dc, const UiList& l, int i, const UiStyle& s);
void DrawListFrame(const DrawContext* dc, const UiList& l, const UiStyle& s);
RECT DrawDetailFrame(StickerState* st, const DrawContext* dc, const RECT& box);
void DrawFirstSteps(const DrawContext* dc, const RECT& box, const UiStyle& s);
void DrawImageRow(StickerState* st, const DrawContext* dc, const RECT& row, const Sticker& k, const char* label, bool grip);

// 並べ替えの途中：掴んだ行の元の場所は空け、入る場所に線、掴んだ行はカーソルに付いてくる
template <class DrawRowFn>
void DrawReorder(const DrawContext* dc, const UiList& l, const UiListReorder& r, int cursorY, const UiStyle& s, DrawRowFn drawRow) {
	if (!r.dragging || r.from < 0) return;
	if (r.target >= 0 && r.target != r.from && l.RowVisible(r.target)) {
		const RECT row = ListRow(l, r.target);
		const LONG y = (r.target > r.from) ? row.bottom - 2 : row.top - 1;   // 下へ動かす時は行の下、上へは行の上
		Fill(dc, RECT{ row.left + 2, y, row.right - 2, y + 3 }, s.accent, 1.0f);
	}
	int top = cursorY - l.rowHeight / 2;
	if (top < (int)l.rect.top - l.rowHeight / 2) top = (int)l.rect.top - l.rowHeight / 2;
	if (top > (int)l.rect.bottom - l.rowHeight / 2) top = (int)l.rect.bottom - l.rowHeight / 2;
	const RECT g{ l.rect.left + 12, top, l.rect.right + 2, top + l.rowHeight };
	Fill(dc, g, s.selected, 0.85f);
	UiDrawFrame(dc, g, s.accent);
	drawRow(g, r.from);
}

// 掴んでいる物をカーソルに付けて描く（一覧の外へ持ち出した時・別の一覧へ運ぶ時）
template <class DrawFn>
void DrawGhost(const DrawContext* dc, int cx, int cy, int w, int h, const UiColor& edge, const UiStyle& s, DrawFn draw) {
	const RECT g{ cx + 12, cy + 4, cx + 12 + w, cy + 4 + h };   // カーソルの右下（入る位置の線を隠さない）
	Fill(dc, g, s.selected, 0.85f);
	UiDrawFrame(dc, g, edge);
	draw(g);
}
