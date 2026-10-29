#include "RestockView.h"
#include "GridPainter.h"
#include "StorageView.h"
#include "../desktop/CrackView.h"
#include <algorithm>
#include <cstdio>

//============================================================
// 窓の中の並び：上にお店の在庫（4×3）、その下に選んだ素材の大きな値札（紙の札）、一番下に知らせの行。
//============================================================
namespace {
	using namespace Look;
	using GridPainter::kCell;

	constexpr int kW = 268;
	constexpr int kPad = 16;
	constexpr int kTitleB = 30;
	constexpr int kLabelY = 38;
	constexpr int kGridT = 62;
	constexpr int kTagH = 116;
	constexpr int kDigits = 6;                // 値札は6桁まで
	constexpr int kDigitW = 30, kDigitH = 38;

	// 紙の札の色
	const float kPaper[3] = { 0.94f, 0.89f, 0.76f };
	const float kPaperDark[3] = { 0.85f, 0.80f, 0.68f };
	const float kPaperLine[3] = { 0.55f, 0.50f, 0.40f };
	const float kPrint[3] = { 0.10f, 0.10f, 0.10f };
	const float kFaint[3] = { 0.62f, 0.58f, 0.50f };

	struct Layout {
		int w = kW, h = 0;
		Rc grid{}, tag{}, close{};
		Rc digit[kDigits]{};
		int infoY = 0;
	};

	Layout LayoutOf(const DDState* st) {
		Layout L;
		const StashGrid& g = st->game.shopStock;
		L.grid = Rc{ kPad, kGridT, kPad + g.w * kCell, kGridT + g.h * kCell };
		L.w = (std::max)(kW, L.grid.r + kPad);
		L.tag = Rc{ kPad, L.grid.b + 16, L.w - kPad, L.grid.b + 16 + kTagH };
		const int dx = L.tag.l + 24;
		for (int i = 0; i < kDigits; ++i) L.digit[i] = Rc{ dx + i * (kDigitW + 4), L.tag.t + 50, dx + i * (kDigitW + 4) + kDigitW, L.tag.t + 50 + kDigitH };
		L.infoY = L.tag.b + 10;
		L.h = L.infoY + 22 + 10;
		L.close = Rc{ L.w - 30, 4, L.w - 6, kTitleB - 4 };
		return L;
	}

	bool CursorIn(const DDState* st, int& x, int& y) {
		const HostApi* h = st->host;
		if (st->restockId < 0 || !h->input->GetCursorLocal) return false;
		const bool in = h->input->GetCursorLocal(h->host, st->restockId, &x, &y) != 0;
		return in && h->surface->IsTopmostAt && h->surface->IsTopmostAt(h->host, st->restockId);
	}

	const GridItem* Selected(const DDState* st) {
		const auto& v = st->game.shopStock.items;
		return (st->restSel >= 0 && st->restSel < (int)v.size()) ? &v[(size_t)st->restSel] : nullptr;
	}

	int Pow10(int k) { int v = 1; while (k-- > 0) v *= 10; return v; }

	// 位 i（左から）の箱の上半分なら +1、下半分なら -1。箱の外なら 0
	int DigitStep(const Layout& L, int x, int y, int& place) {
		for (int i = 0; i < kDigits; ++i) {
			if (!L.digit[i].In(x, y)) continue;
			place = Pow10(kDigits - 1 - i);
			return y < (L.digit[i].t + L.digit[i].b) / 2 ? +1 : -1;
		}
		return 0;
	}

	void ChangePrice(DDState* st, long long delta) {
		const GridItem* it = Selected(st);
		if (!it) return;
		DDAdvanceTime(st);
		ShopSim::SetPrice(st->game.shopStock, st->restSel, (long long)it->price + delta, st->game.priceMemo);
		DDSaveGame(st);
	}

	const char* ReactionWord(int r) {
		switch ((StallSim::Reaction)r) {
		case StallSim::Reaction::Cheap: return "安い";
		case StallSim::Reaction::Fair:  return "いいね";
		case StallSim::Reaction::High:  return "高い";
		default: return nullptr;
		}
	}

	// 在庫の素材の右下に小さな紙の値札（一番下の段の、一番右のマス）
	void SmallTags(DDState* st, const Pen& p, const StashGrid& g, const Rc& at) {
		for (const GridItem& it : g.items) {
			const Grid::Cells c = Grid::CellsOf(st->items, it.id, it.rot);
			int bx = -1, by = -1;
			for (int y = c.h - 1; y >= 0 && bx < 0; --y)
				for (int x = c.w - 1; x >= 0; --x) if (c.At(x, y)) { bx = x; by = y; break; }
			if (bx < 0) continue;
			const int r = at.l + (it.x + bx + 1) * kCell - 2, b = at.t + (it.y + by + 1) * kCell - 2;
			const Rc tag{ r - 30, b - 11, r, b };
			const bool priced = it.price > 0;
			const float grey[3] = { 0.4f, 0.4f, 0.38f };
			p.Fill(tag, priced ? kPaper : grey, 0.95f);
			char s[16];
			if (!priced) snprintf(s, sizeof(s), "-");
			else if (it.price < 10000) snprintf(s, sizeof(s), "%d", it.price);
			else snprintf(s, sizeof(s), "%d万", it.price / 10000);
			p.Text(s, tag.r - 2 - p.TextW(s), tag.t + (tag.b - tag.t - p.TextH()) / 2, priced ? kPrint : kWhite);
			if (it.reaction == (int)StallSim::Reaction::High) p.Fill(Rc{ tag.r - 3, tag.t, tag.r, tag.b }, kRed);
		}
	}

	// 大きな値札：名前・★・最後の反応のはんこ・6桁の位の箱
	void BigTag(DDState* st, const Pen& p, const Layout& L) {
		const Rc& t = L.tag;
		const GridItem* it = Selected(st);
		if (!it) {
			GridPainter::Frame(p, t, kAccent, 0.35f);
			p.UseBody();
			p.TextCenter("在庫の素材を選ぶと値札が出ます", t, kDim);
			return;
		}
		// 紙（左の角を落とし、穴を開ける）
		const int notch = 14;
		p.Fill(Rc{ t.l + notch, t.t, t.r, t.b }, kPaper);
		for (int k = 0; k < notch; ++k) p.Fill(Rc{ t.l + notch - k, t.t + k, t.l + notch + 1, t.b - k }, kPaper);
		p.Fill(Rc{ t.l + 8, (t.t + t.b) / 2 - 4, t.l + 16, (t.t + t.b) / 2 + 4 }, GridPainter::kHolo);
		// 名前と★
		p.UseBody();
		const ItemDef* d = st->items.Find(it->id);
		char line[96];
		snprintf(line, sizeof(line), "%s .%s", d ? d->name.c_str() : it->id.c_str(), it->id.c_str());
		p.Text(line, t.l + 24, t.t + 8, kPrint);
		float ra[3], rb[3];
		CrackView::RarityColors(st, it->rarity, ra, rb);
		p.Text(GridPainter::StarsOf(it->rarity).c_str(), t.l + 24, t.t + 26, rb);
		// 最後の反応のはんこ
		if (const char* w = ReactionWord(it->reaction)) {
			const float* col = it->reaction == (int)StallSim::Reaction::High ? kRed : kAccent;
			const int sw = p.TextW(w) + 12;
			const Rc stamp{ t.r - 10 - sw, t.t + 8, t.r - 10, t.t + 8 + p.TextH() + 8 };
			GridPainter::Frame(p, stamp, col, 1.0f, 2);
			p.TextCenter(w, stamp, col);
		}
		// 6桁：位ごとの箱。上の位で0が続く所は空にする。カーソルが乗った位は上半分（＋）か下半分（－）を示す
		char digits[16];
		snprintf(digits, sizeof(digits), "%06d", it->price);
		bool lead = true;
		p.UseHead();
		for (int i = 0; i < kDigits; ++i) {
			const Rc& b = L.digit[i];
			p.Fill(b, kPaperDark);
			GridPainter::Frame(p, b, kPaperLine, 1.0f);
			if (digits[i] != '0' || i == kDigits - 1) lead = false;
			if (p.Hover(b)) {
				const bool up = p.my < (b.t + b.b) / 2;
				p.Fill(up ? Rc{ b.l + 1, b.t + 1, b.r - 1, (b.t + b.b) / 2 } : Rc{ b.l + 1, (b.t + b.b) / 2, b.r - 1, b.b - 1 }, kAccent, 0.35f);
			}
			const char ch[2] = { digits[i], 0 };
			p.TextCenter(lead ? "" : ch, b, lead ? kFaint : kPrint);
		}
		p.UseBody();
		if (it->price == 0) p.Text("値札なし（売れません）", t.l + 24, L.digit[0].b + 6, kRed);
		else p.Text("上で＋・下で－・ホイール", t.l + 24, L.digit[0].b + 6, kPaperLine);
	}

	void PlaceBesideStorage(DDState* st, int w, int h) {
		int sw = 1920, sh = 1080;
		if (st->host->surface->GetScreenSize) st->host->surface->GetScreenSize(st->host->host, &sw, &sh);
		if (StorageView::IsOpen(st)) {
			st->restX = st->storX + st->storW + 2;   // ストレージの右にくっつける
			st->restY = st->storY;
			if (st->restX + w > sw) st->restX = (std::max)(0, st->storX - w - 2);   // 右が足りなければ左へ
		}
		else {
			st->restX = (std::max)(0, (sw - w) / 2);
			st->restY = (std::max)(0, (sh - h) / 2);
		}
		st->restY = (std::max)(0, (std::min)(st->restY, sh - h));
	}
}

//------------------------------------------------------------

bool RestockView::IsOpen(const DDState* st) { return st->restockId >= 0; }

void RestockView::Open(DDState* st) {
	const HostApi* h = st->host;
	StorageView::Open(st);
	if (st->restockId < 0) {
		const Layout L = LayoutOf(st);
		PlaceBesideStorage(st, L.w, L.h);
		st->restockId = h->surface->CreateSurface(h->host, kSurfRestock, Placement{ Anchor::TopLeft, st->restX, st->restY, L.w, L.h });
		h->surface->SetDraggable(h->host, st->restockId, 0);
		if (Selected(st) == nullptr) st->restSel = st->game.shopStock.items.empty() ? -1 : 0;
	}
	h->surface->BringToFront(h->host, st->restockId);
	h->time->RequestUpdateAfter(h->host, 0);
}

void RestockView::Close(DDState* st) {
	if (st->restockId < 0) return;
	if (st->held.active) { GridDrag::Cancel(st); DDSaveGame(st); }
	st->host->surface->DestroySurface(st->host->host, st->restockId);
	st->restockId = -1;
	st->restDragging = false;
}

void RestockView::Draw(DDState* st, const DrawContext* dc) {
	const Layout L = LayoutOf(st);
	Pen p{ dc };
	int mx = -1, my = -1;
	if (!CursorIn(st, mx, my)) { mx = my = -1; }
	p.mx = mx; p.my = my;
	p.bodyFont = st->fontBody;
	p.headFont = st->fontHead;
	p.UseBody();
	const int W = dc->width, H = dc->height;
	GridPainter::Window(p, Rc{ 0, 0, W, H }, kTitleB, "補充", L.close);

	const StashGrid& g = st->game.shopStock;
	char line[96];
	snprintf(line, sizeof(line), "%d / %d マス", g.w * g.h - Grid::FreeCells(g, st->items), g.w * g.h);
	p.Text("お店の在庫", L.grid.l, kLabelY, kAccent);
	p.TextRight(line, L.w - kPad, kLabelY, kDim);

	int hot = -1, cx = 0, cy = 0;
	if (!st->held.active && GridPainter::CellIn(L.grid, mx, my, cx, cy)) hot = Grid::ItemAt(g, st->items, cx, cy);
	GridPainter::GridBase(p, L.grid, g.w, g.h);
	GridPainter::Items(st, p, g, L.grid, hot >= 0 ? hot : st->restSel);
	{
		Pen tiny = p;
		tiny.bodyFont = st->fontTiny ? st->fontTiny : st->fontBody;
		tiny.UseBody();
		SmallTags(st, tiny, g, L.grid);
		p.UseBody();
	}
	// 在庫の右：値札の無い物の数（売れない物があると分かるように）
	{
		int untagged = 0;
		for (const GridItem& it : g.items) if (it.price <= 0) ++untagged;
		const int x = L.grid.r + 12;
		if (untagged > 0) {
			snprintf(line, sizeof(line), "値札なし %d", untagged);
			p.Text(line, x, L.grid.t + 4, kRed);
			p.Text("売れません", x, L.grid.t + 4 + p.LineH(), kDim);
		}
		else if (!g.items.empty()) p.Text("並べています", x, L.grid.t + 4, kDim);
	}

	BigTag(st, p, L);

	p.Text("ストレージからドラッグで補充", kPad, L.infoY, kDim);

	// 掴んでいる物（どの窓で掴んでも、この窓の上ならここにも描く）
	if (st->held.active) {
		int hx = 0, hy = 0;
		if (st->host->input->GetCursorLocal) st->host->input->GetCursorLocal(st->host->host, st->restockId, &hx, &hy);
		if (mx >= 0 && L.grid.In(hx, hy)) {
			int tx = 0, ty = 0;
			GridPainter::DropCell(L.grid, hx, hy, st->held, tx, ty);
			GridPainter::DropPreview(st, p, g, L.grid, st->held.item, tx, ty);
		}
		GridPainter::Item(st, p, st->held.item, hx - st->held.grabX, hy - st->held.grabY, 0.85f, true);
	}
	GridPainter::Scanlines(p, Rc{ 2, kTitleB + 2, W - 2, H - 2 });
}

bool RestockView::OnMouseDown(DDState* st) {
	int x = 0, y = 0;
	if (!CursorIn(st, x, y)) return false;
	const HostApi* h = st->host;
	h->surface->BringToFront(h->host, st->restockId);
	h->time->RequestUpdateAfter(h->host, 0);
	if (st->held.active) return true;
	const Layout L = LayoutOf(st);
	if (L.close.In(x, y)) { Close(st); return true; }
	// 値札の位
	int place = 0;
	const int step = Selected(st) ? DigitStep(L, x, y, place) : 0;
	if (step != 0) { ChangePrice(st, (long long)step * place); return true; }
	// 在庫の素材を掴む（離した所が同じなら、選んだだけ）
	if (L.grid.In(x, y)) {
		if (GridPainter::Pick(st, st->game.shopStock, L.grid, GridDrag::kShop, x, y, st->held)) st->restSel = -1;
		return true;
	}
	if (y < kTitleB) {
		st->restDragging = true;
		st->restGrabX = x;
		st->restGrabY = y;
	}
	return true;
}

bool RestockView::OnRightDown(DDState* st) {
	if (st->restockId < 0) return false;
	if (st->held.active) {
		GridPainter::Rotate(st, st->held);
		st->host->time->RequestUpdateAfter(st->host->host, 0);
		return true;
	}
	int x = 0, y = 0;
	return CursorIn(st, x, y);   // 窓の上の右クリックは、下のアプリへ渡さない
}

void RestockView::OnMouseUp(DDState* st) {
	st->restDragging = false;
	GridDrag::Release(st);
}

bool RestockView::TargetAt(const DDState* st, int sx, int sy, GridDrag::Target& t) {
	if (st->restockId < 0 || !st->host->surface->IsTopmostAt || !st->host->surface->IsTopmostAt(st->host->host, st->restockId)) return false;
	const Layout L = LayoutOf(st);
	const int x = sx - st->restX, y = sy - st->restY;
	if (x < 0 || y < 0 || x >= L.w || y >= L.h) return false;
	t = GridDrag::Target{};
	if (L.grid.In(x, y)) {
		t.source = GridDrag::kShop;
		t.grid = Rc{ L.grid.l + st->restX, L.grid.t + st->restY, L.grid.r + st->restX, L.grid.b + st->restY };
	}
	return true;
}

void RestockView::Update(DDState* st) {
	if (st->restockId < 0) return;
	const HostApi* h = st->host;
	if ((st->held.active || st->restDragging) && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
		OnMouseUp(st);
		return;
	}
	if (st->held.active) h->time->RequestUpdateAfter(h->host, 0);
	if (st->restDragging) {
		int x = 0, y = 0;
		h->input->GetCursorLocal(h->host, st->restockId, &x, &y);
		const int nx = st->restX + (x - st->restGrabX), ny = st->restY + (y - st->restGrabY);
		if (nx != st->restX || ny != st->restY) {
			const Layout L = LayoutOf(st);
			st->restX = nx;
			st->restY = ny;
			h->surface->MoveSurface(h->host, st->restockId, Placement{ Anchor::TopLeft, nx, ny, L.w, L.h });
		}
	}
	// ホイール：値札の位の上で回すと、その位で上げ下げ
	int x = 0, y = 0;
	if (h->input->GetWheel && CursorIn(st, x, y)) {
		const int notches = h->input->GetWheel(h->host);
		int place = 0;
		if (notches != 0 && Selected(st) && DigitStep(LayoutOf(st), x, y, place) != 0) ChangePrice(st, (long long)notches * place);
	}
}

int RestockView::NextWakeMs(const DDState* st) {
	if (st->restockId < 0) return -1;
	return (st->held.active || st->restDragging) ? 16 : -1;
}
