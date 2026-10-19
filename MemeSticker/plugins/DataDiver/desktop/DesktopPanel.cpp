#include "DesktopPanel.h"
#include <cstdio>

namespace {
	// 既定の置き場所（右下、タスクバーの少し上）。ドラッグで動かすまではこれを使う
	const Placement kDefault = { Anchor::BottomRight, 24, 64, 260, 64 };

	std::string FormatPlayTime(int64_t ms) {
		const long long sec = ms / 1000;
		char buf[48];
		snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld", sec / 3600, (sec / 60) % 60, sec % 60);
		return buf;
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
		DDLog(L"desktop", L"窓の置き場所を記録した");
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
	RECT full = { 0, 0, dc->width, dc->height };
	dc->FillRect(dc->impl, full, 0.06f, 0.09f, 0.12f, 0.85f);
	const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;

	dc->DrawText(dc->impl, "DataDiver", 10, 6);
	char line[128];
	snprintf(line, sizeof(line), "所持金 %d　起動 %s", st->game.money, FormatPlayTime(st->game.playMs).c_str());
	dc->DrawText(dc->impl, line, 10, 6 + lh + 4);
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
