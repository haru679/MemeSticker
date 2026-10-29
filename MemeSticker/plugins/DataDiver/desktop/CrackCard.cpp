#include "CrackCard.h"
#include "../DeviceLook.h"
#include "CrackView.h"
#include "../dive/DiveView.h"
#include "../overlay/Terminal.h"
#include "../platform/WorkArea.h"
#include <cstdio>

namespace {
	constexpr int kW = 236, kH = 190;
	constexpr int kPad = 12;
	constexpr int kDeleteArmMs = 2500;   // 「削除」を1回押してから、もう一度押せる時間

	enum class Button { None, Close, Enter, Reserve, Delete, Cancel };

	struct Rc { int l, t, r, b; bool In(int x, int y) const { return x >= l && x < r && y >= t && y < b; } };
	// ボタンの置き場所（小窓の中の座標）
	Rc RectOf(Button b) {
		switch (b) {
		case Button::Close:   return { kW - 28, 4, kW - 6, 26 };
		case Button::Enter:   return { kPad, 96, kW - kPad, 124 };
		case Button::Reserve: return { kPad, 130, kW / 2 - 3, 156 };
		case Button::Delete:  return { kW / 2 + 3, 130, kW - kPad, 156 };
		case Button::Cancel:  return { kPad, 160, kW - kPad, 184 };
		default:              return { 0, 0, 0, 0 };
		}
	}
	Button HitButton(int x, int y) {
		for (Button b : { Button::Close, Button::Enter, Button::Reserve, Button::Delete, Button::Cancel })
			if (RectOf(b).In(x, y)) return b;
		return Button::None;
	}

	void Fill(const DrawContext* dc, const Rc& r, float cr, float cg, float cb, float a) {
		if (r.r <= r.l || r.b <= r.t) return;
		RECT rc = { r.l, r.t, r.r, r.b };
		dc->FillRect(dc->impl, rc, cr, cg, cb, a);
	}
	void Text(const DrawContext* dc, const char* s, int x, int y, float r, float g, float b, float a) {
		if (dc->DrawTextColor) dc->DrawTextColor(dc->impl, s, x, y, r, g, b, a);
		else dc->DrawText(dc->impl, s, x, y);
	}
	void TextIn(const DrawContext* dc, const char* s, const Rc& r, float a) {
		const int w = dc->TextWidth ? dc->TextWidth(dc->impl, s) : 0;
		const int h = dc->TextHeight ? dc->TextHeight(dc->impl) : 18;
		Text(dc, s, (r.l + r.r - w) / 2, (r.t + r.b - h) / 2 - 1, 1.0f, 1.0f, 1.0f, a);
	}

	// 小窓の置き場所：選んで広がった亀裂の右（入らなければ左）、作業領域の中
	Placement PlacementFor(DDState* st, const Crack& c) {
		RECT cr{};
		CrackView::ScreenRect(st, c, cr);
		int sw = 1920, sh = 1080;
		if (st->host->surface->GetScreenSize) st->host->surface->GetScreenSize(st->host->host, &sw, &sh);
		const RECT wa = WorkArea::Get(sw, sh);
		const int cx = (cr.left + cr.right) / 2, cy = (cr.top + cr.bottom) / 2;
		const int half = (int)((cr.right - cr.left) * 0.8f);   // 選んだ時のサーフェスの半分（1.6倍）
		int x = cx + half - 10;
		if (x + kW > wa.right) x = cx - half + 10 - kW;
		RECT r{ x, cy - kH / 2, x + kW, cy - kH / 2 + kH };
		WorkArea::Clamp(r, wa);
		return Placement{ Anchor::TopLeft, (int)r.left, (int)r.top, kW, kH };
	}

	bool DeleteArmed(const DDState* st) {
		return st->deleteArmedUntilMs >= 0 && st->game.playMs < st->deleteArmedUntilMs;
	}
}

bool CrackCard::IsOpen(const DDState* st) { return st->cardId >= 0; }

void CrackCard::Show(DDState* st, uint32_t crackId) {
	const Crack* c = CrackSystem::Find(st->game.cracks, crackId);
	if (!c) return;
	const HostApi* h = st->host;
	st->cardCrackId = crackId;
	st->deleteArmedUntilMs = -1;
	if (st->cardId < 0) {
		st->cardId = h->surface->CreateSurface(h->host, kSurfCrackCard, PlacementFor(st, *c));
		h->surface->SetDraggable(h->host, st->cardId, 0);   // 小窓は操作の画面なのでオーバーレイ層（設計メモ 1章）
	}
	else {
		h->surface->MoveSurface(h->host, st->cardId, PlacementFor(st, *c));
	}
	h->surface->BringToFront(h->host, st->cardId);
}

void CrackCard::Hide(DDState* st) {
	if (st->cardId < 0) return;
	st->host->surface->DestroySurface(st->host->host, st->cardId);
	st->cardId = -1;
	st->deleteArmedUntilMs = -1;
}

void CrackCard::Draw(DDState* st, const DrawContext* dc) {
	const Crack* c = CrackSystem::Find(st->game.cracks, st->cardCrackId);
	if (!c) return;
	const Look::FontScope font(dc, st->fontBody);   // 小窓は端末の機能なので、端末の文字で
	float ca[3], cb[3];
	CrackView::LookColors(st, *c, ca, cb);

	int mx = -1, my = -1;
	const HostApi* h = st->host;
	const bool over = h->input->GetCursorLocal && h->input->GetCursorLocal(h->host, st->cardId, &mx, &my)
		&& h->surface->IsTopmostAt && h->surface->IsTopmostAt(h->host, st->cardId);
	const Button hover = over ? HitButton(mx, my) : Button::None;

	// 地と縁（縁は亀裂の2色）
	Fill(dc, { 0, 0, kW, kH }, 0.03f, 0.03f, 0.06f, 0.93f);
	Fill(dc, { 0, 0, 2, kH }, ca[0], ca[1], ca[2], 0.9f);
	Fill(dc, { kW - 2, 0, kW, kH }, cb[0], cb[1], cb[2], 0.9f);
	Fill(dc, { 0, 0, kW, 30 }, ca[0] * 0.25f, ca[1] * 0.25f, ca[2] * 0.25f, 0.9f);
	Fill(dc, { 0, 30, kW, 31 }, cb[0], cb[1], cb[2], 0.6f);

	char line[96];
	snprintf(line, sizeof(line), "亀裂 %s", CrackView::Code(st, *c).c_str());
	Text(dc, line, kPad, 6, ca[0], ca[1], ca[2], 1.0f);
	// ×
	{
		const Rc r = RectOf(Button::Close);
		if (hover == Button::Close) Fill(dc, r, 1.0f, 1.0f, 1.0f, 0.15f);
		TextIn(dc, "×", r, 0.9f);
	}

	// 中身
	const int tier = CrackView::TierOf(st, *c);   // 0〜4
	snprintf(line, sizeof(line), "深さ　%s", CrackView::DepthName(st, *c));
	Text(dc, line, kPad, 40, 0.9f, 0.95f, 1.0f, 0.95f);
	std::string stars = "レア度　";
	for (int i = 0; i < 5; ++i) stars += (i <= tier) ? "★" : "☆";
	Text(dc, stars.c_str(), kPad, 64, 0.9f, 0.95f, 1.0f, 0.85f);

	// ボタン
	auto button = [&](Button b, const char* label, bool enabled, const float* accent) {
		const Rc r = RectOf(b);
		const bool hot = enabled && hover == b;
		if (accent) Fill(dc, r, accent[0] * 0.35f, accent[1] * 0.35f, accent[2] * 0.35f, hot ? 1.0f : 0.8f);
		else        Fill(dc, r, 1.0f, 1.0f, 1.0f, hot ? 0.18f : 0.08f);
		if (hot) Fill(dc, { r.l, r.b - 2, r.r, r.b }, 1.0f, 1.0f, 1.0f, 0.8f);
		TextIn(dc, label, r, enabled ? 0.95f : 0.35f);
	};
	button(Button::Enter, "準備して入る", true, ca);
	const bool reserveOk = CrackSystem::ReserveFree(st->game.cracks) > 0;
	button(Button::Reserve, reserveOk ? "保管" : "保管は満杯", reserveOk, nullptr);
	const float red[3] = { 1.0f, 0.2f, 0.25f };
	button(Button::Delete, DeleteArmed(st) ? "もう一度" : "削除", true, DeleteArmed(st) ? red : nullptr);
	button(Button::Cancel, "閉じる", true, nullptr);
}

bool CrackCard::OnMouseDown(DDState* st) {
	if (st->cardId < 0) return false;
	const HostApi* h = st->host;
	if (!h->surface->IsTopmostAt || !h->surface->IsTopmostAt(h->host, st->cardId)) return false;
	int x = 0, y = 0;
	if (!h->input->GetCursorLocal || !h->input->GetCursorLocal(h->host, st->cardId, &x, &y)) return true;

	const Crack* c = CrackSystem::Find(st->game.cracks, st->cardCrackId);
	if (!c) { CrackView::Deselect(st); return true; }
	const uint32_t id = c->id;

	switch (HitButton(x, y)) {
	case Button::Enter:
		// 端末の準備の画面を開く（入るのはそこから）。亀裂は選んだまま、小窓だけ閉じる
		Terminal::OpenPrep(st, id);
		CrackCard::Hide(st);
		break;
	case Button::Reserve:
		DDAdvanceTime(st);
		if (CrackSystem::MoveToReserve(st->game.cracks, id)) {
			CrackView::Deselect(st);
			st->storeFadeId = id;   // 保管へしまわれる演出で消す
			CrackView::Sync(st);
			DDSaveGame(st);
			st->notice = "亀裂を保管しました";
			DDLog(L"desktop", L"亀裂を保管した");
		}
		break;
	case Button::Delete:
		DDAdvanceTime(st);
		if (DeleteArmed(st)) {
			CrackSystem::Remove(st->game.cracks, id);
			CrackView::Deselect(st);
			CrackView::Sync(st);
			DDSaveGame(st);
			DDLog(L"desktop", L"亀裂を削除した");
		}
		else {
			st->deleteArmedUntilMs = st->game.playMs + kDeleteArmMs;
		}
		break;
	case Button::Close:
	case Button::Cancel:
		CrackView::Deselect(st);
		break;
	default:
		break;
	}
	h->time->RequestUpdateAfter(h->host, 0);
	return true;
}

int CrackCard::NextWakeMs(const DDState* st) {
	if (!DeleteArmed(st)) return -1;
	return (int)(st->deleteArmedUntilMs - st->game.playMs);
}
