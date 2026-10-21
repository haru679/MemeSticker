#include "StorageView.h"
#include "../DeviceLook.h"
#include "../desktop/CrackView.h"
#include "../logic/dive/Loot.h"
#include "Terminal.h"
#include <algorithm>
#include <cstdio>

//============================================================
// 見た目：端末から映し出された、半透明のシアンの窓。走査線がうっすら入る。
//   素材は、レア度の色で塗ったマスの集まり。外側だけ縁取りし、左上のマスに拡張子、その下にレア度の点。
//   鍵の付いた物は右上に小さな錠。掴んでいる物はカーソルに付いて動き、置く先のマスを緑（置ける）・赤で示す。
// 窓の大きさは、回収物の有無とマス目の大きさで決まる（Layout）。変わったら MoveSurface で付け直す。
//============================================================
namespace {
	using namespace Look;

	constexpr int kCell = 34;            // 1マス（px）。拡張子4文字（美咲フォント 16px で 32px）が収まる
	constexpr int kPad = 16;
	constexpr int kTitleB = 30;          // 題名の帯の下（ここを掴んで動かす）
	constexpr int kLabelY = 38;          // マス目の見出し
	constexpr int kGridT = 62;           // マス目の上
	constexpr int kGap = 28;             // ストレージと回収物の間
	constexpr int kBtnH = 26;
	constexpr int64_t kArmMs = 2500;     // 「確定」の2回目を待つ時間
	constexpr int64_t kMessageMs = 3000;

	const float kHolo[3]  = { 0.02f, 0.09f, 0.13f };
	const float kFits[3]  = { 0.3f, 1.0f, 0.55f };

	bool ShowHaul(const DDState* st) {
		return !st->game.haul.items.empty() || (st->held.active && st->held.fromHaul);
	}

	struct Layout {
		int w = 0, h = 0;
		Rc storage{}, haul{};            // マス目の範囲（回収物が無ければ haul は空）
		Rc close{}, tidy{}, moveAll{}, discard{}, trash{};
		int infoY = 0;
		bool haulShown = false;
	};

	Layout LayoutOf(const DDState* st) {
		Layout L;
		const StashGrid& s = st->game.storage;
		const StashGrid& h = st->game.haul;
		L.haulShown = ShowHaul(st);
		// 回収物は左、ストレージは右
		int left = kPad, bottom = kGridT;
		if (L.haulShown) {
			L.haul = Rc{ left, kGridT, left + h.w * kCell, kGridT + h.h * kCell };
			left = L.haul.r + kGap;
			bottom = L.haul.b;
		}
		L.storage = Rc{ left, kGridT, left + s.w * kCell, kGridT + s.h * kCell };
		bottom = (std::max)(bottom, L.storage.b);
		L.w = L.storage.r + kPad;
		const int by = bottom + 12;
		L.tidy = Rc{ L.storage.l, by, L.storage.l + 88, by + kBtnH };
		L.trash = Rc{ L.storage.r - 96, by, L.storage.r, by + kBtnH };   // 掴んだ物をここで離すと捨てる
		if (L.haulShown) {
			L.moveAll = Rc{ L.haul.l, by, L.haul.l + 124, by + kBtnH };
			L.discard = Rc{ L.moveAll.r + 8, by, L.moveAll.r + 8 + 72, by + kBtnH };
			if (L.discard.r > L.haul.r) {   // 回収物が細い時は、2つ目のボタンを下の行へ
				L.discard = Rc{ L.haul.l, by + kBtnH + 6, L.haul.l + 72, by + kBtnH * 2 + 6 };
			}
		}
		const int btnB = (std::max)(L.tidy.b, L.discard.b);
		L.infoY = btnB + 10;
		L.h = L.infoY + 22 + 10;
		L.close = Rc{ L.w - 30, 4, L.w - 6, kTitleB - 4 };
		return L;
	}

	bool CursorIn(const DDState* st, int& x, int& y) {
		const HostApi* h = st->host;
		if (st->storageId < 0 || !h->GetCursorLocal) return false;
		const bool in = h->GetCursorLocal(h->host, st->storageId, &x, &y) != 0;
		return in && h->IsTopmostAt && h->IsTopmostAt(h->host, st->storageId);
	}

	// 窓の大きさを今の中身に合わせる（回収物の有無・マス目の大きさが変わった時）
	void Relayout(DDState* st) {
		if (st->storageId < 0) return;
		const Layout L = LayoutOf(st);
		// 回収物の列が出入りしたら、ストレージが画面の同じ所に残るように窓の左をずらす
		const int shift = st->storGridL > 0 ? L.storage.l - st->storGridL : 0;
		st->storGridL = L.storage.l;
		if (L.w == st->storW && L.h == st->storH && shift == 0) return;
		st->storX -= shift;
		st->storW = L.w;
		st->storH = L.h;
		st->host->MoveSurface(st->host->host, st->storageId, Placement{ Anchor::TopLeft, st->storX, st->storY, L.w, L.h });
	}

	void Say(DDState* st, const char* text) {
		st->storMessage = text;
		st->storMessageUntilMs = st->game.playMs + kMessageMs;
	}

	// 窓の座標 (x, y) にあるマス目とマス。無ければ false
	bool CellAt(const Layout& L, const DDState* st, int x, int y, bool& haul, int& cx, int& cy) {
		if (L.storage.In(x, y)) { haul = false; cx = (x - L.storage.l) / kCell; cy = (y - L.storage.t) / kCell; return true; }
		if (L.haulShown && L.haul.In(x, y)) { haul = true; cx = (x - L.haul.l) / kCell; cy = (y - L.haul.t) / kCell; return true; }
		(void)st;
		return false;
	}

	StashGrid& GridOf(DDState* st, bool haul) { return haul ? st->game.haul : st->game.storage; }

	// 掴んでいる物を置く先：カーソルの下のマス目で、掴んだ所を合わせた左上のマス（いちばん近いマスへ丸める）
	bool DropTarget(const Layout& L, const DDState* st, int mx, int my, bool& haul, int& tx, int& ty) {
		int cx = 0, cy = 0;
		if (!CellAt(L, st, mx, my, haul, cx, cy)) return false;
		const Rc& g = haul ? L.haul : L.storage;
		const int px = mx - st->held.grabX - g.l, py = my - st->held.grabY - g.t;
		tx = (px + (px >= 0 ? kCell / 2 : -kCell / 2)) / kCell;
		ty = (py + (py >= 0 ? kCell / 2 : -kCell / 2)) / kCell;
		return true;
	}

	// 掴んでいる物を元の場所へ戻す
	void ReturnHeld(DDState* st) {
		if (!st->held.active) return;
		StashGrid& g = GridOf(st, st->held.fromHaul);
		if (Grid::Place(g, st->items, st->held.from) < 0) {
			// 元の場所が埋まっていることは無いはずだが、念のため空いている所へ
			GridItem it = st->held.from;
			if (Grid::FindSpot(g, st->items, it.id, it.x, it.y, it.rot)) Grid::Place(g, st->items, it);
		}
		st->held.active = false;
	}

	void PlaceDefault(DDState* st, int w, int h) {
		int sw = 1920, sh = 1080;
		if (st->host->GetScreenSize) st->host->GetScreenSize(st->host->host, &sw, &sh);
		if (st->storX >= 0 && st->storY >= 0 && st->storX <= sw - 40 && st->storY <= sh - 40) return;
		if (Terminal::IsOpen(st) && st->termX >= 0) {   // 端末の右に映し出す
			st->storX = (std::min)(st->termX + 340 + 12, (std::max)(0, sw - w));
			st->storY = (std::max)(0, (std::min)(st->termY, sh - h));
		}
		else {
			st->storX = (std::max)(0, (sw - w) / 2);
			st->storY = (std::max)(0, (sh - h) / 2);
		}
	}

	//--- 描く ----------------------------------------------------------------

	void Frame(const Pen& p, const Rc& r, const float* c, float a, int t = 1) {
		p.Fill(Rc{ r.l, r.t, r.r, r.t + t }, c, a);
		p.Fill(Rc{ r.l, r.b - t, r.r, r.b }, c, a);
		p.Fill(Rc{ r.l, r.t, r.l + t, r.b }, c, a);
		p.Fill(Rc{ r.r - t, r.t, r.r, r.b }, c, a);
	}

	void Button(const Pen& p, const Rc& r, const char* label, bool enabled, const float* tint = kAccent) {
		const bool hot = enabled && p.Hover(r);
		p.Fill(r, tint, hot ? 0.28f : 0.14f);
		Frame(p, r, tint, enabled ? 0.8f : 0.3f);
		p.TextCenter(label, r, enabled ? kInk : kDim, enabled ? 1.0f : 0.5f);
	}

	// マス目の地（空いたマスの網目）
	void DrawGridBase(const Pen& p, const Rc& g, int w, int h) {
		p.Fill(g, kBlack, 0.35f);
		for (int x = 0; x <= w; ++x) p.Fill(Rc{ g.l + x * kCell, g.t, g.l + x * kCell + 1, g.b }, kAccent, 0.16f);
		for (int y = 0; y <= h; ++y) p.Fill(Rc{ g.l, g.t + y * kCell, g.r, g.t + y * kCell + 1 }, kAccent, 0.16f);
		Frame(p, Rc{ g.l - 1, g.t - 1, g.r + 2, g.b + 2 }, kAccent, 0.55f);
	}

	// 素材1つ。(ox, oy) は形の左上（px）。alpha は掴んでいる時に薄くする
	void DrawItem(DDState* st, const Pen& p, const GridItem& it, int ox, int oy, float alpha, bool hot) {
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
				// 外側の辺だけ縁取る（隣が同じ素材なら縁を描かない）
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
			int rx = ox, ry = oy;
			for (int x = c.w - 1; x >= 0; --x) if (c.At(x, 0)) { rx = ox + x * kCell; break; }
			const int lx = rx + kCell - 13, ly = ry + 4;
			p.Fill(Rc{ lx + 2, ly, lx + 7, ly + 1 }, kWhite, alpha);
			p.Fill(Rc{ lx + 1, ly + 1, lx + 2, ly + 4 }, kWhite, alpha);
			p.Fill(Rc{ lx + 7, ly + 1, lx + 8, ly + 4 }, kWhite, alpha);
			p.Fill(Rc{ lx, ly + 4, lx + 9, ly + 10 }, kWhite, alpha);
			p.Fill(Rc{ lx + 4, ly + 6, lx + 5, ly + 8 }, kBlack, alpha);
		}
	}

	void DrawGridItems(DDState* st, const Pen& p, const StashGrid& g, const Rc& at, int hotIndex) {
		for (int i = 0; i < (int)g.items.size(); ++i) {
			const GridItem& it = g.items[(size_t)i];
			DrawItem(st, p, it, at.l + it.x * kCell, at.t + it.y * kCell, 1.0f, i == hotIndex);
		}
	}

	std::string StarsOf(int n) {
		std::string s;
		for (int i = 0; i < 5; ++i) s += (i < n) ? "★" : "☆";
		return s;
	}
}

//------------------------------------------------------------

bool StorageView::IsOpen(const DDState* st) { return st->storageId >= 0; }

void StorageView::Open(DDState* st) {
	const HostApi* h = st->host;
	if (st->storageId < 0) {
		const Layout L = LayoutOf(st);
		PlaceDefault(st, L.w, L.h);
		st->storW = L.w;
		st->storH = L.h;
		st->storGridL = L.storage.l;
		st->storageId = h->CreateSurface(h->host, kSurfStorage, Placement{ Anchor::TopLeft, st->storX, st->storY, L.w, L.h });
		h->SetDraggable(h->host, st->storageId, 0);   // 動かすのは題名の帯だけ（素材を掴んだ時に窓ごと動かないように）
	}
	h->BringToFront(h->host, st->storageId);
	h->RequestUpdateAfter(h->host, 0);
}

void StorageView::Close(DDState* st) {
	if (st->storageId < 0) return;
	if (st->held.active) { ReturnHeld(st); DDSaveGame(st); }
	st->host->DestroySurface(st->host->host, st->storageId);
	st->storageId = -1;
	st->storDragging = false;
	st->storDiscardArmUntilMs = -1;
}

void StorageView::Toggle(DDState* st) {
	if (st->storageId >= 0) Close(st);
	else Open(st);
}

void StorageView::ReceiveHaul(DDState* st, const std::vector<ItemStack>& got) {
	if (Inventory::Total(got) == 0) return;
	const std::vector<ItemStack> lost = Grid::AddGrowing(st->game.haul, st->items, got, 6, 16);
	if (!lost.empty()) DDLog(L"storage", L"回収物のマス目に入りきらない物があった（捨てた）");
	DDSaveGame(st);
	Relayout(st);
	Open(st);
}

void StorageView::Draw(DDState* st, const DrawContext* dc) {
	const Layout L = LayoutOf(st);
	Pen p{ dc };
	int mx = -1, my = -1;
	if (!CursorIn(st, mx, my)) { mx = my = -1; }
	p.mx = mx; p.my = my;
	p.bodyFont = st->fontBody;
	p.headFont = st->fontHead;
	p.UseBody();
	const int W = dc->width, H = dc->height;

	// 窓：半透明の地、縁、題名の帯、走査線
	p.Fill(Rc{ 0, 0, W, H }, kHolo, 0.90f);
	Frame(p, Rc{ 0, 0, W, H }, kAccent, 0.85f, 2);
	p.Fill(Rc{ 2, 2, W - 2, kTitleB }, kAccent, 0.16f);
	p.Fill(Rc{ 2, kTitleB, W - 2, kTitleB + 1 }, kAccent, 0.6f);
	p.Text("ストレージ", 12, (kTitleB - p.TextH()) / 2 + 1, kInk);
	{
		const bool hot = p.Hover(L.close);
		p.Fill(L.close, kAccent, hot ? 0.3f : 0.12f);
		const int n = 10, x0 = (L.close.l + L.close.r) / 2 - n / 2, y0 = (L.close.t + L.close.b) / 2 - n / 2;
		for (int i = 0; i < n; ++i) {
			p.Fill(Rc{ x0 + i, y0 + i, x0 + i + 2, y0 + i + 1 }, kInk);
			p.Fill(Rc{ x0 + n - 2 - i, y0 + i, x0 + n - i, y0 + i + 1 }, kInk);
		}
	}

	// 見出し
	char line[128];
	const StashGrid& s = st->game.storage;
	const int used = s.w * s.h - Grid::FreeCells(s, st->items);
	snprintf(line, sizeof(line), "%d / %d マス", used, s.w * s.h);
	p.Text("ストレージ", L.storage.l, kLabelY, kAccent);
	p.TextRight(line, L.storage.r, kLabelY, kDim);
	if (L.haulShown) {
		snprintf(line, sizeof(line), "%d 個", Grid::Total(st->game.haul));
		p.Text("回収物", L.haul.l, kLabelY, kAccent);
		p.TextRight(line, L.haul.r, kLabelY, kDim);
	}

	// マス目と素材（カーソルの下の素材は縁を明るく）
	int hotIndex = -1;
	bool hotHaul = false;
	{
		bool hh = false; int cx = 0, cy = 0;
		if (!st->held.active && mx >= 0 && CellAt(L, st, mx, my, hh, cx, cy)) {
			hotIndex = Grid::ItemAt(GridOf(st, hh), st->items, cx, cy);
			hotHaul = hh;
		}
	}
	DrawGridBase(p, L.storage, s.w, s.h);
	DrawGridItems(st, p, s, L.storage, hotHaul ? -1 : hotIndex);
	if (L.haulShown) {
		const StashGrid& h = st->game.haul;
		DrawGridBase(p, L.haul, h.w, h.h);
		DrawGridItems(st, p, h, L.haul, hotHaul ? hotIndex : -1);
	}

	// ボタン
	Button(p, L.tidy, "整える", !s.items.empty());
	{
		// ゴミ箱：掴んで上に来たら赤く光らせる（鍵の付いた物は弾くので、その時は暗いまま）
		const bool over = st->held.active && L.trash.In(mx, my);
		const bool hit = over && !st->held.item.locked;
		p.Fill(L.trash, kRed, hit ? 0.45f : 0.12f);
		Frame(p, L.trash, kRed, st->held.active ? 0.9f : 0.5f);
		// 箱の絵（ふたと胴）と文字
		const int ix = L.trash.l + 10, iy = L.trash.t + 6;
		p.Fill(Rc{ ix, iy, ix + 12, iy + 2 }, kInk, 0.9f);
		p.Fill(Rc{ ix + 4, iy - 2, ix + 8, iy }, kInk, 0.9f);
		p.Fill(Rc{ ix + 1, iy + 3, ix + 11, iy + 14 }, kInk, 0.9f);
		for (int k = 0; k < 3; ++k) p.Fill(Rc{ ix + 3 + k * 3, iy + 5, ix + 4 + k * 3, iy + 12 }, kHolo, 1.0f);
		p.Text("ゴミ箱", ix + 18, (L.trash.t + L.trash.b - p.TextH()) / 2, kInk);
	}
	if (L.haulShown) {
		Button(p, L.moveAll, "まとめて入れる", !st->game.haul.items.empty());
		const bool armed = st->storDiscardArmUntilMs >= 0 && st->game.playMs < st->storDiscardArmUntilMs;
		Button(p, L.discard, armed ? "もう一度" : "確定", !st->game.haul.items.empty(), kRed);
	}

	// 下の行：知らせ・掴んでいる物・カーソルの下の物・操作の案内
	{
		const GridItem* info = nullptr;
		if (st->held.active) info = &st->held.item;
		else if (hotIndex >= 0) {
			const StashGrid& g = GridOf(st, hotHaul);
			if (hotIndex < (int)g.items.size()) info = &g.items[(size_t)hotIndex];
		}
		const bool msg = st->storMessageUntilMs >= 0 && st->game.playMs < st->storMessageUntilMs;
		const bool armed = st->storDiscardArmUntilMs >= 0 && st->game.playMs < st->storDiscardArmUntilMs;
		if (armed && L.haulShown) {
			snprintf(line, sizeof(line), "もう一度押すと、残りの回収物 %d 個を捨てて確定します", Grid::Total(st->game.haul));
			p.Text(line, kPad, L.infoY, kRed);
		}
		else if (msg) {
			p.Text(st->storMessage.c_str(), kPad, L.infoY, kAccent);
		}
		else if (info) {
			const ItemDef* d = st->items.Find(info->id);
			snprintf(line, sizeof(line), "%s .%s　%s%s", d ? d->name.c_str() : info->id.c_str(), info->id.c_str(),
				StarsOf(info->rarity).c_str(), info->locked ? "　鍵" : "");
			p.Text(line, kPad, L.infoY, kInk);
		}
		else {
			p.Text("掴んで右クリック：回す　右クリック：鍵", kPad, L.infoY, kDim);
		}
	}

	// 掴んでいる物：置く先のマスを色で示し、カーソルに付けて描く
	if (st->held.active) {
		int cx = 0, cy = 0;
		const HostApi* h = st->host;
		if (h->GetCursorLocal) h->GetCursorLocal(h->host, st->storageId, &cx, &cy);   // 外にいても座標は返る
		bool toHaul = false; int tx = 0, ty = 0;
		if (DropTarget(L, st, cx, cy, toHaul, tx, ty)) {
			const StashGrid& g = GridOf(st, toHaul);
			const bool ok = Grid::Fits(g, st->items, st->held.item.id, st->held.item.rot, tx, ty);
			const Rc& at = toHaul ? L.haul : L.storage;
			const Grid::Cells c = Grid::CellsOf(st->items, st->held.item.id, st->held.item.rot);
			for (int y = 0; y < c.h; ++y)
				for (int x = 0; x < c.w; ++x) {
					if (!c.At(x, y)) continue;
					const int gx = tx + x, gy = ty + y;
					if (gx < 0 || gy < 0 || gx >= g.w || gy >= g.h) continue;
					p.Fill(Rc{ at.l + gx * kCell + 1, at.t + gy * kCell + 1, at.l + (gx + 1) * kCell, at.t + (gy + 1) * kCell },
						ok ? kFits : kRed, 0.35f);
				}
		}
		DrawItem(st, p, st->held.item, cx - st->held.grabX, cy - st->held.grabY, 0.85f, true);
	}

	// 走査線（ホログラムらしさ。文字は読める濃さ）
	for (int y = kTitleB + 2; y < H - 2; y += 3) p.Fill(Rc{ 2, y, W - 2, y + 1 }, kBlack, 0.10f);
}

bool StorageView::OnMouseDown(DDState* st) {
	int x = 0, y = 0;
	if (!CursorIn(st, x, y)) return false;
	const HostApi* h = st->host;
	h->BringToFront(h->host, st->storageId);
	h->RequestUpdateAfter(h->host, 0);
	if (st->held.active) return true;   // 掴んでいる間の押し直しは無視（離した時に置く）
	const Layout L = LayoutOf(st);
	DDAdvanceTime(st);

	if (L.close.In(x, y)) { Close(st); return true; }
	if (L.tidy.In(x, y) && !st->game.storage.items.empty()) {
		if (Grid::Tidy(st->game.storage, st->items)) { Say(st, "左上から詰め直しました"); DDSaveGame(st); }
		else Say(st, "入りきらないので、整えませんでした");
		return true;
	}
	if (L.haulShown && L.moveAll.In(x, y) && !st->game.haul.items.empty()) {
		const int n = Grid::TransferAll(st->game.haul, st->game.storage, st->items);
		char m[96];
		if (n == 0) snprintf(m, sizeof(m), "ストレージに空きがありません");
		else if (st->game.haul.items.empty()) snprintf(m, sizeof(m), "%d 個を全部入れました", n);
		else snprintf(m, sizeof(m), "%d 個入れました。残りは自分で並べるか、確定で捨てます", n);
		Say(st, m);
		DDSaveGame(st);
		Relayout(st);
		return true;
	}
	if (L.haulShown && L.discard.In(x, y) && !st->game.haul.items.empty()) {
		if (st->storDiscardArmUntilMs >= 0 && st->game.playMs < st->storDiscardArmUntilMs) {
			char m[96];
			snprintf(m, sizeof(m), "残りの回収物 %d 個を捨てました", Grid::Total(st->game.haul));
			st->game.haul.items.clear();
			st->storDiscardArmUntilMs = -1;
			Say(st, m);
			DDSaveGame(st);
			Relayout(st);
			DDLog(L"storage", L"回収物の残りを捨てた");
		}
		else st->storDiscardArmUntilMs = st->game.playMs + kArmMs;
		return true;
	}

	// 素材を掴む
	bool haul = false; int cx = 0, cy = 0;
	if (CellAt(L, st, x, y, haul, cx, cy)) {
		StashGrid& g = GridOf(st, haul);
		const int idx = Grid::ItemAt(g, st->items, cx, cy);
		if (idx >= 0) {
			const Rc& at = haul ? L.haul : L.storage;
			GridItem it;
			Grid::Remove(g, idx, &it);
			st->held.active = true;
			st->held.item = it;
			st->held.from = it;
			st->held.fromHaul = haul;
			st->held.grabX = x - (at.l + it.x * kCell);
			st->held.grabY = y - (at.t + it.y * kCell);
		}
		return true;
	}

	// 題名の帯を掴んだら窓を動かす
	if (y < kTitleB) {
		st->storDragging = true;
		st->storGrabX = x;
		st->storGrabY = y;
	}
	return true;
}

bool StorageView::OnRightDown(DDState* st) {
	if (st->storageId < 0) return false;
	const HostApi* h = st->host;
	if (st->held.active) {
		// 右回りに回す。掴んだ所を中心に回るように、掴んだ点も回す（高さ - y, x）
		const Grid::Cells c = Grid::CellsOf(st->items, st->held.item.id, st->held.item.rot);
		const int gx = st->held.grabX, gy = st->held.grabY;
		st->held.item.rot = (st->held.item.rot + 1) % 4;
		st->held.grabX = c.h * kCell - gy;
		st->held.grabY = gx;
		h->RequestUpdateAfter(h->host, 0);
		return true;
	}
	int x = 0, y = 0;
	if (!CursorIn(st, x, y)) return false;
	const Layout L = LayoutOf(st);
	bool haul = false; int cx = 0, cy = 0;
	if (CellAt(L, st, x, y, haul, cx, cy) && !haul) {   // 鍵はストレージの物だけ（回収物は整えない）
		const int idx = Grid::ItemAt(st->game.storage, st->items, cx, cy);
		if (idx >= 0) {
			Grid::ToggleLock(st->game.storage, idx);
			DDSaveGame(st);
		}
	}
	h->RequestUpdateAfter(h->host, 0);
	return true;
}

void StorageView::OnMouseUp(DDState* st) {
	st->storDragging = false;
	if (!st->held.active || st->storageId < 0) return;
	const Layout L = LayoutOf(st);
	int x = 0, y = 0;
	st->host->GetCursorLocal(st->host->host, st->storageId, &x, &y);
	bool haul = false; int tx = 0, ty = 0;
	bool placed = false;
	if (L.trash.In(x, y)) {
		// ゴミ箱：鍵の付いた物は弾いて元へ戻す
		if (st->held.item.locked) {
			Say(st, "鍵の付いた物は捨てられません");
		}
		else {
			char m[128];
			snprintf(m, sizeof(m), "捨てました：.%s %s", st->held.item.id.c_str(), StarsOf(st->held.item.rarity).c_str());
			Say(st, m);
			st->held.active = false;
			placed = true;
		}
	}
	else if (DropTarget(L, st, x, y, haul, tx, ty)) {
		GridItem it = st->held.item;
		it.x = tx; it.y = ty;
		if (haul) it.locked = false;   // 回収物に戻した物は鍵を外す
		placed = Grid::Place(GridOf(st, haul), st->items, it) >= 0;
	}
	if (placed) st->held.active = false;
	else ReturnHeld(st);
	DDAdvanceTime(st);
	DDSaveGame(st);
	Relayout(st);
	st->host->RequestUpdateAfter(st->host->host, 0);
}

void StorageView::Update(DDState* st) {
	if (st->storageId < 0) return;
	const HostApi* h = st->host;
	// 窓の外で離した時、離した知らせが他へ行くことがあるので、ボタンの状態も見る
	if ((st->held.active || st->storDragging) && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
		OnMouseUp(st);
		return;
	}
	if (st->storDragging) {
		int x = 0, y = 0;
		h->GetCursorLocal(h->host, st->storageId, &x, &y);
		const int nx = st->storX + (x - st->storGrabX), ny = st->storY + (y - st->storGrabY);
		if (nx != st->storX || ny != st->storY) {
			st->storX = nx;
			st->storY = ny;
			h->MoveSurface(h->host, st->storageId, Placement{ Anchor::TopLeft, nx, ny, st->storW, st->storH });
		}
	}
	Relayout(st);
}

int StorageView::NextWakeMs(const DDState* st) {
	if (st->storageId < 0) return -1;
	if (st->held.active || st->storDragging) return 16;
	long long best = -1;
	auto take = [&](int64_t until) {
		if (until < 0 || st->game.playMs >= until) return;
		const long long ms = until - st->game.playMs;
		if (best < 0 || ms < best) best = ms;
	};
	take(st->storDiscardArmUntilMs);
	take(st->storMessageUntilMs);
	return (int)best;
}

void StorageView::DebugHaul(DDState* st) {
	// 1回の潜行くらいの量（7個）を、出やすさとレア度の決まりに沿って作る
	if (st->items.defs.empty()) return;
	DDAdvanceTime(st);
	std::vector<ItemStack> got;
	uint32_t k = CrackSystem::Mix((uint32_t)st->game.playMs ^ 0x5EEDu);
	int total = 0;
	for (const ItemDef& d : st->items.defs) total += d.weight;
	for (int i = 0; i < 7 && total > 0; ++i) {
		k = CrackSystem::Mix(k + 0x9E37u);
		int pick = (int)(k % (uint32_t)total);
		const ItemDef* d = &st->items.defs[0];
		for (const ItemDef& e : st->items.defs) { if (pick < e.weight) { d = &e; break; } pick -= e.weight; }
		Inventory::Add(got, d->id, Loot::RollRarity(*d, 2, CrackSystem::Mix(k + 0xA3u)), 1);
	}
	ReceiveHaul(st, got);
	DDLog(L"debug", L"回収物を入れた");
}
