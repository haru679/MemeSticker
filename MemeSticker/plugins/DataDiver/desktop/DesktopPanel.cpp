#include "DesktopPanel.h"
#include "../overlay/Terminal.h"
#include "../DeviceLook.h"
#include "CrackView.h"
#include <cstdio>

namespace {
	using namespace Look;

	constexpr int kW = 316, kH = 108;
	// 既定の置き場所（右下、タスクバーの少し上）。ドラッグで動かすまではこれを使う
	const Placement kDefault = { Anchor::BottomRight, 24, 64, kW, kH };

	// 小さな画面と、右の物理ボタン（ウィジェットの中の座標）
	constexpr Rc kLcd{ 20, 16, 214, 92 };
	constexpr Rc kTermKey{ 226, 14, 302, 56 };     // 端末
	constexpr Rc kShopKey{ 226, 62, 302, 94 };     // 露店（まだ無い。出し入れの場所だけ取っておく）

	std::string FormatHms(int64_t ms) {
		if (ms < 0) ms = 0;
		const long long sec = ms / 1000;
		char buf[48];
		snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld", sec / 3600, (sec / 60) % 60, sec % 60);
		return buf;
	}

	bool CursorOnPanel(DDState* st, int& x, int& y) {
		const HostApi* h = st->host;
		if (st->panelId < 0 || !h->GetCursorLocal) return false;
		if (!h->GetCursorLocal(h->host, st->panelId, &x, &y)) return false;
		return !h->IsTopmostAt || h->IsTopmostAt(h->host, st->panelId);
	}

	// 亀裂の枠を小さな四角で並べる。入っている枠は亀裂の縁の2色、空きは暗い
	int DrawSlots(DDState* st, const Pen& p, const std::vector<Crack>& slots, int x, int y) {
		for (const Crack& c : slots) {
			const Rc r{ x, y, x + 12, y + 12 };
			p.Fill(Rc{ r.l - 1, r.t - 1, r.r + 1, r.b + 1 }, kBodyLo);
			if (c.active) {
				float ca[3], cb[3];
				CrackView::LookColors(st, c, ca, cb);
				p.Fill(Rc{ r.l, r.t, r.l + 6, r.b }, ca);
				p.Fill(Rc{ r.l + 6, r.t, r.r, r.b }, cb);
			}
			else p.Fill(r, kPage);
			x += 16;
		}
		return x;
	}

	// 窓がドラッグで動いていたら、近い基準に付け替えて記録する。
	// 見た目の位置は変えずに基準だけ選び直すので、解像度が変わっても同じ隅に残る。
	void RecordPosition(DDState* st) {
		const HostApi* h = st->host;
		if (st->panelId < 0 || !h->GetSurfaceRect || !h->SnapPlacement) return;
		Placement now{}, snapped{};
		if (!h->GetSurfaceRect(h->host, st->panelId, &now)) return;
		if (!h->SnapPlacement(h->host, now, &snapped)) return;

		PanelPosition& pos = st->settings.desktopPanel;
		const Placement cur = pos.custom
			? Placement{ (Anchor)pos.anchor, pos.offX, pos.offY, now.w, now.h }
			: kDefault;
		if (snapped.anchor == cur.anchor && snapped.offX == cur.offX && snapped.offY == cur.offY) return;

		pos.custom = true;
		pos.anchor = (int)snapped.anchor;
		pos.offX = snapped.offX;
		pos.offY = snapped.offY;
		h->MoveSurface(h->host, st->panelId, snapped);   // 付け替えた基準で持ち直す（見た目は同じ）
		DDSaveSettings(st);
		DDLog(L"desktop", L"ウィジェットの置き場所を記録した");
	}
}

void DesktopPanel::Show(DDState* st, bool show) {
	const HostApi* h = st->host;
	if (show && st->panelId < 0) {
		Placement p = kDefault;
		const PanelPosition& pos = st->settings.desktopPanel;
		if (pos.custom) { p.anchor = (Anchor)pos.anchor; p.offX = pos.offX; p.offY = pos.offY; }
		st->panelId = h->CreateSurface(h->host, kSurfDesktopPanel, p);
		h->SetSurfaceLayer(h->host, st->panelId, MS_LAYER_DESKTOP);
	}
	else if (!show && st->panelId >= 0) {
		h->DestroySurface(h->host, st->panelId);
		st->panelId = -1;
	}
}

void DesktopPanel::Draw(DDState* st, const DrawContext* dc) {
	Pen p;
	p.dc = dc;
	if (!CursorOnPanel(st, p.mx, p.my)) p.mx = p.my = -1;
	p.Body(Rc{ 0, 0, kW, kH }, 5);

	// 小さな画面：亀裂の枠（通常｜取り置き）・次の亀裂・所持金と倉庫
	p.ScreenWell(kLcd, kPage);
	const int lh = p.TextH();
	const int x0 = kLcd.l + 6;
	int y = kLcd.t + 1;
	{
		p.Text("亀裂", x0, y, kInk);
		const int sy = y + (lh - 12) / 2;
		int x = DrawSlots(st, p, st->game.cracks.slots, x0 + p.TextW("亀裂") + 8, sy);
		p.Fill(Rc{ x + 1, sy - 2, x + 2, sy + 14 }, kDim, 0.6f);
		DrawSlots(st, p, st->game.cracks.reserve, x + 7, sy);
	}
	y += lh;
	char line[96];
	snprintf(line, sizeof(line), "次の亀裂 %s", FormatHms(st->game.cracks.nextSpawnMs - st->game.playMs).c_str());
	p.Text(line, x0, y, kDim);
	y += lh;
	snprintf(line, sizeof(line), "所持金 %d　倉庫 %d", st->game.money, Inventory::Total(st->game.stash));
	p.Text(line, x0, y, kAccent);

	// 端末のボタン（開いている間はランプが点く）と、露店（まだ無い）
	const bool open = Terminal::IsOpen(st);
	p.Key(kTermKey, "端末", open, true, p.Hover(kTermKey), open ? kAccent : kInk);
	p.Lamp(kTermKey.r - 11, kTermKey.t + 5, open, 5);
	p.Key(kShopKey, "露店", false, false, false);
}

bool DesktopPanel::OnMouseDown(DDState* st) {
	int x = 0, y = 0;
	if (!CursorOnPanel(st, x, y)) return false;
	if (!kTermKey.In(x, y)) return false;   // 他の所は基盤のドラッグに任せる
	Terminal::Toggle(st);
	st->host->RequestUpdateAfter(st->host->host, 0);
	return true;
}

void DesktopPanel::OnMouseUp(DDState* st) {
	if (st->panelId < 0) return;
	// 位置を読むのは次の OnUpdate（基盤がドラッグを終えて位置を確定させた後に読むため）
	st->checkPanelPos = true;
	st->host->RequestUpdateAfter(st->host->host, 0);
}

void DesktopPanel::Update(DDState* st) {
	if (!st->checkPanelPos) return;
	st->checkPanelPos = false;
	RecordPosition(st);
}
