#include "DesktopPanel.h"
#include "../overlay/Terminal.h"
#include "../DeviceLook.h"
#include "CrackView.h"
#include <cstdio>
#include <algorithm>

namespace {
	using namespace Look;

	constexpr int kW = 300, kH = 96;
	// 既定の置き場所（右下、タスクバーの少し上）。ドラッグで動かすまではこれを使う
	const Placement kDefault = { Anchor::BottomRight, 24, 64, kW, kH };

	// 小さな画面と、右の物理ボタン（ウィジェットの中の座標）
	constexpr Rc kLcd{ 18, 14, 206, 82 };
	constexpr Rc kTermKey{ 216, 12, 288, 50 };     // 端末
	constexpr Rc kShopKey{ 216, 56, 288, 84 };     // 露店（まだ無い。出し入れの場所だけ取っておく）
	constexpr int kCellW = 18, kCellH = 28, kCellGap = 4;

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

	// 枠1つ：入っていれば小さな亀裂（上下が細く真ん中が太い、縁の2色のギザギザ）、空きは点線
	void DrawCell(DDState* st, const Pen& p, const Crack& c, bool old, int x, int y) {
		const Rc r{ x, y, x + kCellW, y + kCellH };
		p.Fill(Rc{ r.l - 1, r.t - 1, r.r + 1, r.b + 1 }, kBodyLo);
		p.Fill(r, kBlack, 0.85f);
		const int cx = (r.l + r.r) / 2;
		if (!c.active) {
			for (int yy = r.t + 4; yy < r.b - 3; yy += 4) p.Fill(Rc{ cx, yy, cx + 1, yy + 2 }, kDim, 0.3f);
			return;
		}
		float ca[3], cb[3];
		CrackView::LookColors(st, c, ca, cb);
		p.Fill(Rc{ cx - 5, r.t + 5, cx + 5, r.b - 5 }, ca, 0.14f);   // にじみ
		p.Fill(Rc{ cx - 3, r.t + 8, cx + 3, r.b - 8 }, cb, 0.14f);
		// 亀裂本体と同じ作り：外の1pxが自分の色（左 A・右 B）、その内側が2色の間の淡い色、真ん中が黒
		// 内側の色：2色の間の淡い色。シアン＋マゼンタのように分けたままの段は、左右それぞれの色を暗くした物
		const float blend = CrackView::EdgeBlend(st, c);
		float mid[3], midL[3], midR[3];
		for (int i = 0; i < 3; ++i) {
			mid[i] = (ca[i] + cb[i]) * 0.5f * 0.8f + 0.2f;
			midL[i] = (ca[i] + (mid[i] - ca[i]) * blend) * (blend < 1.0f ? 0.7f : 1.0f);
			midR[i] = (cb[i] + (mid[i] - cb[i]) * blend) * (blend < 1.0f ? 0.7f : 1.0f);
		}
		uint32_t hsh = c.id * 2654435761u;
		const int n = (kCellH - 4) / 2;
		for (int i = 0; i < n; ++i) {
			const float t = n > 1 ? i / (float)(n - 1) : 0.5f;
			const int wt = 2 + (int)(5.0f * (1.0f - (2 * t - 1) * (2 * t - 1)));   // 端は細く、真ん中は太く
			hsh = hsh * 1103515245u + 12345u;
			const int dx = (int)((hsh >> 16) % 3) - 1;                            // 少しずつ左右にずれる
			const int l = cx + dx - wt / 2, rr = l + wt;
			const int yy = r.t + 2 + i * 2;
			p.Fill(Rc{ l, yy, rr, yy + 2 }, kBlack);
			if (wt >= 5) {
				p.Fill(Rc{ l + 1, yy, l + 2, yy + 2 }, midL, 0.9f);
				p.Fill(Rc{ rr - 2, yy, rr - 1, yy + 2 }, midR, 0.9f);
			}
			else if (wt == 3) p.Fill(Rc{ l + 1, yy, l + 2, yy + 2 }, blend < 1.0f ? midL : mid, 0.9f);
			p.Fill(Rc{ l, yy, l + 1, yy + 2 }, ca);
			p.Fill(Rc{ rr - 1, yy, rr, yy + 2 }, cb);
		}
		// 次に入れ替わる物は、下に赤い印
		if (old) p.Fill(Rc{ r.l + 3, r.b - 2, r.r - 3, r.b }, kRed, 0.9f);
	}

	// 基準を変えずに、見た目の位置を dx,dy だけ動かす（右・下の基準は内側へのずれなので向きが逆）
	Placement MovedBy(Placement p, int dx, int dy) {
		const bool right = p.anchor == Anchor::TopRight || p.anchor == Anchor::MiddleRight || p.anchor == Anchor::BottomRight;
		const bool bottom = p.anchor == Anchor::BottomLeft || p.anchor == Anchor::BottomCenter || p.anchor == Anchor::BottomRight;
		p.offX += right ? -dx : dx;
		p.offY += bottom ? -dy : dy;
		return p;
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
		h->SetDraggable(h->host, st->panelId, 0);   // 動かすのは自分で（ボタンを押した時に動かないように）
	}
	else if (!show && st->panelId >= 0) {
		h->DestroySurface(h->host, st->panelId);
		st->panelId = -1;
		st->panelDragging = false;
	}
}

void DesktopPanel::Draw(DDState* st, const DrawContext* dc) {
	Pen p;
	p.dc = dc;
	p.bodyFont = st->fontBody;
	p.headFont = st->fontHead;
	if (!CursorOnPanel(st, p.mx, p.my)) p.mx = p.my = -1;
	p.UseBody();
	p.Body(Rc{ 0, 0, kW, kH }, 5);

	// 小さな画面
	p.ScreenWell(kLcd, kPage, false);
	const CrackState& cs = st->game.cracks;
	const int x0 = kLcd.l + 6;
	int y = kLcd.t + 4;
	// 1段目：亀裂の枠（観測中｜保管中）
	{
		const uint32_t oldId = CrackSystem::NextToBeReplaced(cs);
		const bool full = CrackSystem::ActiveCount(cs) >= (int)cs.slots.size();
		// 端末と同じく消える順（古い物が左）。空きは右に寄せる
		auto ordered = [](const std::vector<Crack>& v) {
			std::vector<Crack> out(v.begin(), v.end());
			std::stable_sort(out.begin(), out.end(), [](const Crack& a, const Crack& b) {
				if (a.active != b.active) return a.active;
				return a.active && a.id < b.id;
			});
			return out;
		};
		int x = x0;
		for (const Crack& c : ordered(cs.slots)) { DrawCell(st, p, c, full && c.active && c.id == oldId, x, y); x += kCellW + kCellGap; }
		x += 2;
		p.Fill(Rc{ x, y + 2, x + 1, y + kCellH - 2 }, kDim, 0.5f);
		x += 7;
		for (const Crack& c : ordered(cs.reserve)) { DrawCell(st, p, c, false, x, y); x += kCellW + kCellGap; }
	}
	y += kCellH + 5;
	// 2段目：観測中の数と次の亀裂までの時間、その下に進み具合
	{
		// 左に観測中の数（保管中の数は枠の絵で分かるので出さない）、右に次の亀裂までの時間
		char count[32];
		snprintf(count, sizeof(count), "%d/%d", CrackSystem::ActiveCount(cs), (int)cs.slots.size());
		p.Text("観測", x0, y, kDim);
		p.Text(count, x0 + p.TextW("観測") + 6, y, kInk);
		const std::string left = FormatHms(cs.nextSpawnMs - st->game.playMs);
		p.TextRight(left.c_str(), kLcd.r - 6, y, kInk);
		p.TextRight("次", kLcd.r - 6 - p.TextW(left.c_str()) - 6, y, kDim);
		y += p.TextH() + 2;
		const Rc bar{ x0, y, kLcd.r - 6, y + 3 };
		p.Fill(bar, kBlack, 0.9f);
		const int64_t interval = st->crackRules.intervalMs > 0 ? st->crackRules.intervalMs : 1;
		const int64_t rest = (std::max)((int64_t)0, (std::min)(interval, cs.nextSpawnMs - st->game.playMs));
		const int fillW = (int)((bar.r - bar.l) * (interval - rest) / interval);
		const int steps = 16;
		for (int i = 0; i < steps; ++i) {   // 暗い青から明るいシアンへ
			const int l = bar.l + fillW * i / steps, r = bar.l + fillW * (i + 1) / steps;
			const float u = i / (float)(steps - 1);
			const float c[3] = { 0.05f + 0.2f * u, 0.3f + 0.62f * u, 0.55f + 0.45f * u };
			p.Fill(Rc{ l, bar.t, r, bar.b }, c);
		}
	}

	// 端末のボタン（開いている間はランプが点く）と、露店（まだ無い）
	const bool open = Terminal::IsOpen(st);
	p.Key(kTermKey, "端末", open, true, p.Hover(kTermKey), open ? kAccent : kInk);
	p.Lamp(kTermKey.r - 10, kTermKey.t + 5, open, 4);
	p.Key(kShopKey, "露店", false, false, false);
}

bool DesktopPanel::OnMouseDown(DDState* st) {
	int x = 0, y = 0;
	if (!CursorOnPanel(st, x, y)) return false;
	if (kTermKey.In(x, y)) Terminal::Toggle(st);
	else if (kShopKey.In(x, y)) {}   // まだ何も無い
	else {
		// ボタン以外を掴んだら動かす
		st->panelDragging = true;
		st->panelGrabX = x;
		st->panelGrabY = y;
	}
	st->host->RequestUpdateAfter(st->host->host, 0);
	return true;
}

void DesktopPanel::OnMouseUp(DDState* st) {
	if (st->panelId < 0 || !st->panelDragging) return;
	st->panelDragging = false;
	// 位置を読むのは次の OnUpdate
	st->checkPanelPos = true;
	st->host->RequestUpdateAfter(st->host->host, 0);
}

void DesktopPanel::Update(DDState* st) {
	const HostApi* h = st->host;
	if (st->panelDragging && st->panelId >= 0) {
		int x = 0, y = 0;
		h->GetCursorLocal(h->host, st->panelId, &x, &y);   // 外にいても座標は返る
		Placement now{};
		if ((x != st->panelGrabX || y != st->panelGrabY) && h->GetSurfaceRect(h->host, st->panelId, &now))
			h->MoveSurface(h->host, st->panelId, MovedBy(now, x - st->panelGrabX, y - st->panelGrabY));
	}
	if (!st->checkPanelPos) return;
	st->checkPanelPos = false;
	RecordPosition(st);
}
