#include "PanelParts.h"
#include <cstdio>
#include <cstring>

// 名前の比べ方（UTF-8 のまま。かなは五十音、英字は大文字小文字を区別しない程度で十分）
bool NameLess(const std::string& a, const std::string& b) {
	const size_t n = a.size() < b.size() ? a.size() : b.size();
	for (size_t i = 0; i < n; ++i) {
		char x = a[i], y = b[i];
		if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
		if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
		if (x != y) return (unsigned char)x < (unsigned char)y;
	}
	return a.size() < b.size();
}

// はみ出していて下にまだ行がある時は、一覧の下端に「▼」の帯が重なる。帯の下の行は押せない
LONG ListHotBottom(const UiList& l, int lineH) {
	const int rest = l.count - l.VisibleRows() - l.scroll;
	if (l.count > l.VisibleRows() && rest > 0) return l.rect.bottom - 1 - (lineH + 4);
	return l.rect.bottom;
}

// 並べ替えの掴み方を、押した場所で決める。≡ を押したらすぐ掴む（動かしても取りやめにしない）。
// それ以外の場所は長押しで掴む（クリック・ホイールと区別する）
void ArmReorder(UiListReorder& r, const UiList& l, int mx, int my) {
	const bool grip = UiHit(l.rect, mx, my) && mx < l.rect.left + kGripW;
	r.holdMs = grip ? 0 : 400;
	r.slopPx = grip ? 100000 : 6;
}

// カーソルを乗せた物の説明を控える
void Hint(std::string& out, const UiButton& b, const char* text) { if (b.hovered) out = text; }

void WheelList(StickerState* st, UiList& l, int mx, int my) {
	if (!st->host->input->GetWheel || !UiHit(l.rect, mx, my)) return;
	const int n = st->host->input->GetWheel(st->host->host);
	if (n != 0) l.ScrollBy(-n);
}

int TextW(const DrawContext* dc, const char* s) { return dc->TextWidth ? dc->TextWidth(dc->impl, s) : 8 * (int)strlen(s); }

void Fill(const DrawContext* dc, const RECT& r, const UiColor& c, float a) { dc->FillRect(dc->impl, r, c.r, c.g, c.b, a); }

UiColor Faded(const UiColor& c, float a) { return UiColor{ c.r, c.g, c.b, a }; }

void Label(const DrawContext* dc, const char* text, int x, int y) {
	if (dc->DrawText) dc->DrawText(dc->impl, text, x, y);
}

// 矩形の高さの中央に文字を置く
void LabelIn(const DrawContext* dc, const char* text, int x, const RECT& row) {
	if (dc->DrawText) dc->DrawText(dc->impl, text, x, UiTextTop(dc, row));
}

void DimIn(const DrawContext* dc, const char* text, int x, const RECT& row, const UiStyle& s) {
	UiDrawTextColored(dc, text, x, UiTextTop(dc, row), s.dim);
}

// 1段目：画面の名前と、下の区切り線（基盤の画面と同じ形）
void DrawTitleRow(const DrawContext* dc, int W, const char* title, const UiStyle& s) {
	UiDrawTextIn(dc, RECT{ 10, 8, W - 10, 36 }, title, 2);
	Fill(dc, RECT{ 10, kTitleBottom + 1, W - 10, kTitleBottom + 2 }, s.dim, 0.3f);
}

// 押せない時は薄く描く（受け取ったレイアウトで変えられない項目・何も選んでいない時など）
void DrawButtonEnabled(const DrawContext* dc, const UiButton& b, const char* label, bool enabled, const UiStyle& s) {
	if (enabled) { UiDrawButton(dc, b, label, s); return; }
	Fill(dc, b.rect, s.item, s.item.a * 0.4f);
	const int tw = TextW(dc, label);
	UiDrawTextColored(dc, label, (int)b.rect.left + ((int)(b.rect.right - b.rect.left) - tw) / 2, UiTextTop(dc, b.rect), s.dim);
}

// 目立たせるボタン（次に押す物・保存していない時の Save）
void DrawAccentButton(const DrawContext* dc, const UiButton& b, const char* label, bool accent, const UiStyle& s) {
	if (!accent) { UiDrawButton(dc, b, label, s); return; }
	const UiColor& c = b.pressed ? s.itemActive : (b.hovered ? s.itemHover : s.selected);
	Fill(dc, b.rect, c, c.a);
	UiDrawTextCentered(dc, b.rect, label);
}

// 「もう一度押すと実行」を構えている間は、問題の色で塗る（広いボタンは文字も変える）
void DrawButtonArmable(StickerState* st, const DrawContext* dc, const UiButton& b, const char* label, bool enabled) {
	const UiStyle& s = st->style;
	if (st->armed != &b) { DrawButtonEnabled(dc, b, label, enabled, s); return; }
	Fill(dc, b.rect, UiColor{ s.danger.r * 0.75f, s.danger.g * 0.6f, s.danger.b * 0.6f, 1.0f }, 0.95f);
	const bool wide = (b.rect.right - b.rect.left) >= TextW(dc, "もう一度押す") + 8;
	UiDrawTextCentered(dc, b.rect, wide ? "もう一度押す" : label);
}

// 選んでいる方を選択色にするボタン（タブ・表示の切替・並んだ選択肢）
void DrawSelectable(const DrawContext* dc, const UiButton& b, bool on, const char* label, const UiStyle& s, bool enabled) {
	if (!enabled) {
		Fill(dc, b.rect, on ? s.selected : s.item, (on ? s.selected.a : s.item.a) * 0.35f);
		const int tw = TextW(dc, label);
		UiDrawTextColored(dc, label, (int)b.rect.left + ((int)(b.rect.right - b.rect.left) - tw) / 2, UiTextTop(dc, b.rect), s.dim);
		return;
	}
	const UiColor& c = on ? s.selected : (b.pressed ? s.itemActive : (b.hovered ? s.itemHover : s.item));
	Fill(dc, b.rect, c, c.a);
	UiDrawTextCentered(dc, b.rect, label);
}

// 四角に印のある切り替え（ほかを隠す・自動）
void DrawCheck(const DrawContext* dc, const UiButton& b, bool on, const char* label, const UiStyle& s) {
	const UiColor& c = b.pressed ? s.itemActive : (b.hovered ? s.itemHover : s.item);
	Fill(dc, b.rect, c, c.a * 0.7f);
	const int cy = (int)(b.rect.top + b.rect.bottom) / 2;
	const RECT box{ b.rect.left + 8, cy - 6, b.rect.left + 20, cy + 6 };
	UiDrawFrame(dc, box, UiColor{ 1, 1, 1, 0.85f });
	if (on) Fill(dc, RECT{ box.left + 3, box.top + 3, box.right - 3, box.bottom - 3 }, s.accent, 1.0f);
	UiDrawTextIn(dc, RECT{ box.right, b.rect.top, b.rect.right, b.rect.bottom }, label, 6);
}

// 一覧の左の ≡（掴むと並べ替え）
void DrawGrip(const DrawContext* dc, const RECT& row, const UiStyle& s) {
	const int cx = (int)row.left + kGripW / 2, cy = (int)(row.top + row.bottom) / 2;
	for (int dy = -5; dy <= 5; dy += 5)
		Fill(dc, RECT{ cx - 5, cy + dy - 1, cx + 5, cy + dy + 1 }, s.dim, 0.7f);
}

// 錠前（「使うだけ」で受け取った物）。文字に頼らず四角で描く（どのフォントでも出るように）
void DrawLock(const DrawContext* dc, int x, int y, const UiColor& c) {
	Fill(dc, RECT{ x + 3, y, x + 11, y + 2 }, c, c.a);           // つる（上）
	Fill(dc, RECT{ x + 3, y, x + 5, y + 7 }, c, c.a);            // つる（左）
	Fill(dc, RECT{ x + 9, y, x + 11, y + 7 }, c, c.a);           // つる（右）
	Fill(dc, RECT{ x, y + 7, x + 14, y + 17 }, c, c.a);          // 本体
	Fill(dc, RECT{ x + 6, y + 10, x + 8, y + 14 }, UiColor{ 0.1f, 0.11f, 0.13f, 1 }, 1.0f);   // 鍵穴
}

// クリックで開く物がある印（右上への矢印）
void DrawLinkMark(const DrawContext* dc, int x, int y, const UiColor& c) {
	for (int i = 0; i < 8; ++i) Fill(dc, RECT{ x + i, y + 9 - i, x + i + 2, y + 11 - i }, c, c.a);
	Fill(dc, RECT{ x + 4, y, x + 11, y + 2 }, c, c.a);
	Fill(dc, RECT{ x + 9, y, x + 11, y + 7 }, c, c.a);
}

// 小さな札（Desktop・Overlay・編集中）。右端を right に合わせ、幅を返す
int DrawChip(const DrawContext* dc, int right, const RECT& row, const char* text, const UiColor& c) {
	const int w = TextW(dc, text) + 10;
	const int th = dc->TextHeight ? dc->TextHeight(dc->impl) : 18;
	const int cy = (int)(row.top + row.bottom) / 2;
	const RECT r{ right - w, cy - th / 2 - 1, right, cy + th / 2 + 1 };
	Fill(dc, r, c, 0.18f);
	UiDrawFrame(dc, r, Faded(c, 0.6f));
	UiDrawTextColored(dc, text, (int)r.left + 5, UiTextTop(dc, r), c);
	return w;
}

// 一覧の背景・行の背景・枠（はみ出している時だけ、つまみと目立つ枠と「▼」）
void DrawListBack(const DrawContext* dc, const UiList& l, const UiStyle& s) { Fill(dc, l.rect, s.item, 0.25f); }

RECT ListRow(const UiList& l, int i) { RECT r = l.RowRect(i); r.right -= 9; return r; }   // スクロールバーに掛けない

void DrawRowBack(const DrawContext* dc, const UiList& l, int i, const UiStyle& s) {
	const RECT r = ListRow(l, i);
	if (i == l.selected)        Fill(dc, r, s.selected, s.selected.a);
	else if (i == l.hoveredRow) Fill(dc, r, s.itemHover, s.itemHover.a);
}

void DrawListFrame(const DrawContext* dc, const UiList& l, const UiStyle& s) {
	UiDrawScrollbar(dc, RECT{ l.rect.left, l.rect.top + 1, l.rect.right - 1, l.rect.bottom - 1 }, 8,
		l.scroll, l.VisibleRows(), l.count, s);
	UiDrawScrollFrame(dc, l.rect, 9, l.scroll, l.VisibleRows(), l.count, s);
}

// 詳細欄：枠を描き、一番下に直前の操作の結果（2行まで）。残りの範囲（説明・選んだ物の中身を描く所）を返す
RECT DrawDetailFrame(StickerState* st, const DrawContext* dc, const RECT& box) {
	const UiStyle& s = st->style;
	Fill(dc, box, s.item, 0.25f);
	UiDrawFrame(dc, box, Faded(s.dim, 0.35f));
	RECT rest{ box.left + 2, box.top + 6, box.right - 2, box.bottom - 4 };
	if (!st->message.empty()) {
		const int lh = st->lineH;
		const int maxW = (int)(box.right - box.left) - s.padX * 2;
		const std::vector<std::string> lines = UiWrapText(dc, st->message.c_str(), maxW, 2);
		const int top = (int)box.bottom - 6 - lh * (int)lines.size();
		Fill(dc, RECT{ box.left + 8, top - 5, box.right - 8, top - 4 }, s.dim, 0.25f);
		for (size_t i = 0; i < lines.size(); ++i)
			Label(dc, lines[i].c_str(), (int)box.left + s.padX, top + (int)i * lh);
		rest.bottom = top - 8;
	}
	return rest;
}

// 初めて（レイアウトが1つも無い）の手順
void DrawFirstSteps(const DrawContext* dc, const RECT& box, const UiStyle& s) {
	const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
	int y = (int)box.top + 14;
	const char* steps[] = { "画像からステッカーを作る", "レイアウトに貼る", "● で出す" };
	for (int i = 0; i < 3; ++i) {
		char n[4];
		sprintf_s(n, "%d", i + 1);
		UiDrawTextColored(dc, n, (int)box.left + 20, y, s.accent);
		Label(dc, steps[i], (int)box.left + 44, y);
		y += lh + 10;
	}
	UiDrawTextColored(dc, "右上の「作る・貼る」から", (int)box.left + 20, y + 4, s.dim);
}

// 画像つきの1行。grip なら左に ≡
void DrawImageRow(StickerState* st, const DrawContext* dc, const RECT& row, const Sticker& k, const char* label, bool grip) {
	const UiStyle& s = st->style;
	int left = (int)row.left;
	if (grip) { DrawGrip(dc, row, s); left += kGripW; }
	const int pad = 3;
	const int size = (int)(row.bottom - row.top) - pad * 2;
	const RECT box{ left + pad, row.top + pad, left + pad + size, row.top + pad + size };
	if (k.tex > 0 && !k.texLoading && dc->DrawImage && k.srcW > 0 && k.srcH > 0) {
		const RECT f = UiFitRect(box, k.srcW, k.srcH);
		dc->DrawImage(dc->impl, Placement{ Anchor::TopLeft, (int)f.left, (int)f.top,
			(int)(f.right - f.left), (int)(f.bottom - f.top) }, k.tex, 0);
	}
	else Fill(dc, box, s.item, s.item.a * 0.6f);
	UiDrawTextClipped(dc, RECT{ box.right, row.top, row.right, row.bottom }, label, s.padX - 2);
}
