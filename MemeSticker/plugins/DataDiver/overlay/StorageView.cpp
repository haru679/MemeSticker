#include "StorageView.h"
#include "GridPainter.h"
#include "GridDrag.h"
#include "../logic/dive/Loot.h"
#include "Terminal.h"
#include <algorithm>
#include <cstdio>

//============================================================
// 窓の中の並び：左に携帯メモリ、右にストレージ。その下にボタン（まとめて入れる・整える・ゴミ箱）と、知らせの行。
// 窓の大きさは、マス目の大きさで決まる（Layout）。変わったら MoveSurface で付け直す。
// 描き方と掴む時の計算は GridPainter（潜行中の携帯メモリと共通）。離した時の置き場所は GridDrag（補充の窓とまたぐ）。
//============================================================
namespace {
	using namespace Look;
	using GridPainter::kCell;

	constexpr int kPad = 16;
	constexpr int kTitleB = 30;          // 題名の帯の下（ここを掴んで動かす）
	constexpr int kLabelY = 38;          // マス目の見出し
	constexpr int kGridT = 62;           // マス目の上
	constexpr int kGap = 28;             // 携帯メモリとストレージの間
	constexpr int kBtnH = 26;
	constexpr int64_t kMessageMs = 3000;

	constexpr int kFromStorage = GridDrag::kStorage, kFromMemory = GridDrag::kMemory;

	struct Layout {
		int w = 0, h = 0;
		Rc memory{}, storage{};          // マス目の範囲（左が携帯メモリ、右がストレージ）
		Rc close{}, tidy{}, moveAll{}, trash{};
		int infoY = 0;
	};

	Layout LayoutOf(const DDState* st) {
		Layout L;
		const StashGrid& s = st->game.storage;
		const StashGrid& m = st->game.memory;
		// 携帯メモリは左、ストレージは右（左から右へ運ぶ流れ）
		L.memory = Rc{ kPad, kGridT, kPad + m.w * kCell, kGridT + m.h * kCell };
		const int left = L.memory.r + kGap;
		L.storage = Rc{ left, kGridT, left + s.w * kCell, kGridT + s.h * kCell };
		const int bottom = (std::max)(L.memory.b, L.storage.b);
		L.w = L.storage.r + kPad;
		const int by = bottom + 12;
		L.moveAll = Rc{ L.memory.l, by, L.memory.l + 124, by + kBtnH };
		L.tidy = Rc{ L.storage.l, by, L.storage.l + 88, by + kBtnH };
		L.trash = Rc{ L.storage.r - 96, by, L.storage.r, by + kBtnH };   // 掴んだ物をここで離すと捨てる
		L.infoY = by + kBtnH + 10;
		L.h = L.infoY + 22 + 10;
		L.close = Rc{ L.w - 30, 4, L.w - 6, kTitleB - 4 };
		return L;
	}

	bool CursorIn(const DDState* st, int& x, int& y) {
		const HostApi* h = st->host;
		if (st->storageId < 0 || !h->input->GetCursorLocal) return false;
		const bool in = h->input->GetCursorLocal(h->host, st->storageId, &x, &y) != 0;
		return in && h->surface->IsTopmostAt && h->surface->IsTopmostAt(h->host, st->storageId);
	}

	// 窓の大きさを今のマス目の大きさに合わせる（stash.json・強化で変わった時）
	void Relayout(DDState* st) {
		if (st->storageId < 0) return;
		const Layout L = LayoutOf(st);
		if (L.w == st->storW && L.h == st->storH) return;
		st->storW = L.w;
		st->storH = L.h;
		st->host->surface->MoveSurface(st->host->host, st->storageId, Placement{ Anchor::TopLeft, st->storX, st->storY, L.w, L.h });
	}

	void Say(DDState* st, const char* text) {
		st->storMessage = text;
		st->storMessageUntilMs = st->game.playMs + kMessageMs;
	}

	StashGrid& GridOf(DDState* st, int source) { return GridDrag::GridOf(st, source); }
	const StashGrid& GridOf(const DDState* st, int source) { return source == kFromMemory ? st->game.memory : st->game.storage; }
	const Rc& RectOf(const Layout& L, int source) { return source == kFromMemory ? L.memory : L.storage; }

	// 窓の座標 (x, y) の下のマス目（無ければ -1）
	int SourceAt(const Layout& L, int x, int y) {
		if (L.memory.In(x, y)) return kFromMemory;
		if (L.storage.In(x, y)) return kFromStorage;
		return -1;
	}

	void PlaceDefault(DDState* st, int w, int h) {
		int sw = 1920, sh = 1080;
		if (st->host->surface->GetScreenSize) st->host->surface->GetScreenSize(st->host->host, &sw, &sh);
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
		st->storageId = h->surface->CreateSurface(h->host, kSurfStorage, Placement{ Anchor::TopLeft, st->storX, st->storY, L.w, L.h });
		h->surface->SetDraggable(h->host, st->storageId, 0);   // 動かすのは題名の帯だけ（素材を掴んだ時に窓ごと動かないように）
	}
	h->surface->BringToFront(h->host, st->storageId);
	h->time->RequestUpdateAfter(h->host, 0);
}

void StorageView::Close(DDState* st) {
	if (st->storageId < 0) return;
	if (st->held.active) {
		GridDrag::Cancel(st);
		DDSaveGame(st);
	}
	st->host->surface->DestroySurface(st->host->host, st->storageId);
	st->storageId = -1;
	st->storDragging = false;
}

void StorageView::Toggle(DDState* st) {
	if (st->storageId >= 0) Close(st);
	else Open(st);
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
	GridPainter::Window(p, Rc{ 0, 0, W, H }, kTitleB, "ストレージ", L.close);

	// 見出し：使っているマスの数
	char line[128];
	auto heading = [&](const Rc& at, const char* name, const StashGrid& g) {
		snprintf(line, sizeof(line), "%d / %d マス", g.w * g.h - Grid::FreeCells(g, st->items), g.w * g.h);
		p.Text(name, at.l, kLabelY, kAccent);
		p.TextRight(line, at.r, kLabelY, kDim);
	};
	heading(L.memory, "携帯メモリ", st->game.memory);
	heading(L.storage, "ストレージ", st->game.storage);

	// マス目と素材（カーソルの下の素材は縁を明るく）
	int hotSource = -1, hotIndex = -1;
	if (!st->held.active && mx >= 0) {
		hotSource = SourceAt(L, mx, my);
		int cx = 0, cy = 0;
		if (hotSource >= 0 && GridPainter::CellIn(RectOf(L, hotSource), mx, my, cx, cy))
			hotIndex = Grid::ItemAt(GridOf(st, hotSource), st->items, cx, cy);
	}
	for (int src : { (int)kFromMemory, (int)kFromStorage }) {
		const StashGrid& g = GridOf(st, src);
		GridPainter::GridBase(p, RectOf(L, src), g.w, g.h);
		GridPainter::Items(st, p, g, RectOf(L, src), hotSource == src ? hotIndex : -1);
	}

	// ボタン
	GridPainter::Button(p, L.moveAll, "まとめて入れる", !st->game.memory.items.empty());
	GridPainter::Button(p, L.tidy, "整える", !st->game.storage.items.empty());
	GridPainter::Trash(p, L.trash, st->held);

	// 下の行：知らせ・掴んでいる物・カーソルの下の物・操作の案内
	{
		const GridItem* info = nullptr;
		if (st->held.active) info = &st->held.item;
		else if (hotIndex >= 0) info = &GridOf(st, hotSource).items[(size_t)hotIndex];
		if (st->storMessageUntilMs >= 0 && st->game.playMs < st->storMessageUntilMs) {
			p.Text(st->storMessage.c_str(), kPad, L.infoY, kAccent);
		}
		else if (info) {
			const ItemDef* d = st->items.Find(info->id);
			snprintf(line, sizeof(line), "%s .%s　%s%s", d ? d->name.c_str() : info->id.c_str(), info->id.c_str(),
				GridPainter::StarsOf(info->rarity).c_str(), info->locked ? "　鍵" : "");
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
		if (h->input->GetCursorLocal) h->input->GetCursorLocal(h->host, st->storageId, &cx, &cy);   // 外にいても座標は返る
		const int src = mx >= 0 ? SourceAt(L, cx, cy) : -1;   // この窓が一番手前の時だけ、置く先を示す
		if (src >= 0) {
			int tx = 0, ty = 0;
			GridPainter::DropCell(RectOf(L, src), cx, cy, st->held, tx, ty);
			GridPainter::DropPreview(st, p, GridOf(st, src), RectOf(L, src), st->held.item, tx, ty);
		}
		GridPainter::Item(st, p, st->held.item, cx - st->held.grabX, cy - st->held.grabY, 0.85f, true);
	}

	GridPainter::Scanlines(p, Rc{ 2, kTitleB + 2, W - 2, H - 2 });
}

bool StorageView::OnMouseDown(DDState* st) {
	int x = 0, y = 0;
	if (!CursorIn(st, x, y)) return false;
	const HostApi* h = st->host;
	h->surface->BringToFront(h->host, st->storageId);
	h->time->RequestUpdateAfter(h->host, 0);
	if (st->held.active) return true;   // 掴んでいる間の押し直しは無視（離した時に置く）
	const Layout L = LayoutOf(st);
	DDAdvanceTime(st);

	if (L.close.In(x, y)) { Close(st); return true; }
	if (L.tidy.In(x, y) && !st->game.storage.items.empty()) {
		if (Grid::Tidy(st->game.storage, st->items)) { Say(st, "左上から詰め直しました"); DDSaveGame(st); }
		else Say(st, "入りきらないので、整えませんでした");
		return true;
	}
	if (L.moveAll.In(x, y) && !st->game.memory.items.empty()) {
		const int n = Grid::TransferAll(st->game.memory, st->game.storage, st->items);
		char m[96];
		if (n == 0) snprintf(m, sizeof(m), "ストレージに空きがありません");
		else if (st->game.memory.items.empty()) snprintf(m, sizeof(m), "%d 個を全部入れました", n);
		else snprintf(m, sizeof(m), "%d 個入れました。残りは携帯メモリに残ります", n);
		Say(st, m);
		DDSaveGame(st);
		return true;
	}

	// 素材を掴む
	const int src = SourceAt(L, x, y);
	if (src >= 0) {
		GridPainter::Pick(st, GridOf(st, src), RectOf(L, src), src, x, y, st->held);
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
		GridPainter::Rotate(st, st->held);
		h->time->RequestUpdateAfter(h->host, 0);
		return true;
	}
	int x = 0, y = 0;
	if (!CursorIn(st, x, y)) return false;
	const Layout L = LayoutOf(st);
	int cx = 0, cy = 0;
	if (GridPainter::CellIn(L.storage, x, y, cx, cy)) {   // 鍵はストレージの物だけ（携帯メモリは整えない）
		const int idx = Grid::ItemAt(st->game.storage, st->items, cx, cy);
		if (idx >= 0) {
			Grid::ToggleLock(st->game.storage, idx);
			DDSaveGame(st);
		}
	}
	h->time->RequestUpdateAfter(h->host, 0);
	return true;
}

void StorageView::OnMouseUp(DDState* st) {
	st->storDragging = false;
	GridDrag::Release(st);   // 掴んでいれば、カーソルの下の窓のマス目へ（補充の窓でもよい）
}

bool StorageView::TargetAt(const DDState* st, int sx, int sy, GridDrag::Target& t) {
	if (st->storageId < 0 || !st->host->surface->IsTopmostAt || !st->host->surface->IsTopmostAt(st->host->host, st->storageId)) return false;
	const int x = sx - st->storX, y = sy - st->storY;
	if (x < 0 || y < 0 || x >= st->storW || y >= st->storH) return false;
	const Layout L = LayoutOf(st);
	t = GridDrag::Target{};
	if (L.trash.In(x, y)) { t.trash = true; return true; }
	const int src = SourceAt(L, x, y);
	if (src >= 0) {
		const Rc& r = RectOf(L, src);
		t.source = src;
		t.grid = Rc{ r.l + st->storX, r.t + st->storY, r.r + st->storX, r.b + st->storY };
	}
	return true;   // 窓の上（マス目の外なら置き場所なし）
}

void StorageView::Update(DDState* st) {
	if (st->storageId < 0) return;
	const HostApi* h = st->host;
	// 窓の外で離した時、離した知らせが他へ行くことがあるので、ボタンの状態も見る
	if ((st->held.active || st->storDragging) && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
		OnMouseUp(st);
		return;
	}
	if (st->held.active) h->time->RequestUpdateAfter(h->host, 0);   // 掴んでいる間はカーソルに付いて描き直す
	if (st->storDragging) {
		int x = 0, y = 0;
		h->input->GetCursorLocal(h->host, st->storageId, &x, &y);
		const int nx = st->storX + (x - st->storGrabX), ny = st->storY + (y - st->storGrabY);
		if (nx != st->storX || ny != st->storY) {
			st->storX = nx;
			st->storY = ny;
			h->surface->MoveSurface(h->host, st->storageId, Placement{ Anchor::TopLeft, nx, ny, st->storW, st->storH });
		}
	}
	Relayout(st);
}

int StorageView::NextWakeMs(const DDState* st) {
	if (st->storageId < 0) return -1;
	if (st->held.active || st->storDragging) return 16;
	if (st->storMessageUntilMs >= 0 && st->game.playMs < st->storMessageUntilMs)
		return (int)(st->storMessageUntilMs - st->game.playMs);
	return -1;
}

void StorageView::DebugMemory(DDState* st) {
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
	const std::vector<ItemStack> lost = Grid::AddAll(st->game.memory, st->items, got);
	if (!lost.empty()) Say(st, "携帯メモリがいっぱいで、入らない物がありました");
	DDSaveGame(st);
	Open(st);
	DDLog(L"debug", L"携帯メモリに素材を入れた");
}
