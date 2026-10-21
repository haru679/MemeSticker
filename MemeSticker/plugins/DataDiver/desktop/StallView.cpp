#include "StallView.h"
#include "CrackView.h"
#include "SurfaceDrag.h"
#include <algorithm>
#include <cstdio>

namespace {
	constexpr int kW = 372, kH = 244;
	// 既定の置き場所（左下、タスクバーの少し上）
	const Placement kDefault = { Anchor::BottomLeft, 24, 64, kW, kH };

	constexpr int kAwnB = 34;                // 日よけの下（ここを掴んで動かす）
	constexpr int kShelfT = 38, kShelfB = 150;
	constexpr int kCounterB = 160;           // 台の前の縁
	constexpr int kFloorY = 238;             // 客の足元
	constexpr int kSlotW = 80, kSlotGap = 8, kSlotX0 = 14;

	// 来店の見せ方の長さ（ms）
	constexpr int kWalkMs = 900, kReactMs = 1500, kLeaveMs = 900;
	constexpr int kVisitMs = kWalkMs + kReactMs + kLeaveMs;

	struct Rc { int l, t, r, b; bool In(int x, int y) const { return x >= l && x < r && y >= t && y < b; } };

	const Rc kStockBtn{ kW - 122, 5, kW - 42, 29 };
	const Rc kCloseBtn{ kW - 36, 5, kW - 8, 29 };

	Rc SlotRc(int i) { const int x = kSlotX0 + i * (kSlotW + kSlotGap); return Rc{ x, kShelfT + 6, x + kSlotW, kShelfB - 4 }; }
	// 棚の中のボタン：－ 戻 ＋
	Rc SlotBtn(int i, int k) { const Rc s = SlotRc(i); const int w = 24, gap = 4; const int x = s.l + k * (w + gap); return Rc{ x, s.b - 26, x + w, s.b - 2 }; }

	void Fill(const DrawContext* dc, const Rc& r, float cr, float cg, float cb, float a) {
		if (r.r <= r.l || r.b <= r.t || a <= 0.0f) return;
		RECT rc = { r.l, r.t, r.r, r.b };
		dc->FillRect(dc->impl, rc, cr, cg, cb, a);
	}
	void FillC(const DrawContext* dc, const Rc& r, const float* c, float a) { Fill(dc, r, c[0], c[1], c[2], a); }
	int TextW(const DrawContext* dc, const char* s) { return dc->TextWidth ? dc->TextWidth(dc->impl, s) : 0; }
	int TextH(const DrawContext* dc) { return dc->TextHeight ? dc->TextHeight(dc->impl) : 20; }
	void Text(const DrawContext* dc, const char* s, int x, int y, float r, float g, float b, float a) {
		if (dc->DrawTextColor) dc->DrawTextColor(dc->impl, s, x, y, r, g, b, a);
		else dc->DrawText(dc->impl, s, x, y);
	}
	void TextIn(const DrawContext* dc, const char* s, const Rc& r, float cr, float cg, float cb, float a) {
		Text(dc, s, (r.l + r.r - TextW(dc, s)) / 2, (r.t + r.b - TextH(dc)) / 2, cr, cg, cb, a);
	}

	bool CursorOnStall(DDState* st, int& x, int& y) {
		const HostApi* h = st->host;
		if (st->stallId < 0 || !h->GetCursorLocal) return false;
		if (!h->GetCursorLocal(h->host, st->stallId, &x, &y)) return false;
		return !h->IsTopmostAt || h->IsTopmostAt(h->host, st->stallId);
	}

	// 平らなボタン（乗ると明るくなる）
	void Button(const DrawContext* dc, const Rc& r, const char* label, bool hot, bool enabled = true) {
		Fill(dc, r, 1.0f, 1.0f, 1.0f, enabled ? (hot ? 0.24f : 0.12f) : 0.05f);
		Fill(dc, Rc{ r.l, r.b - 2, r.r, r.b }, 0.0f, 0.0f, 0.0f, 0.35f);
		TextIn(dc, label, r, 1.0f, 1.0f, 1.0f, enabled ? 0.95f : 0.35f);
	}

	// 客：データの影のような小さな人（2px の点で描く）。look で色、walking で足を動かす
	void DrawCustomer(const DrawContext* dc, int cx, uint32_t look, bool walking, uint32_t frame) {
		static const float kColors[5][3] = {
			{ 0.35f, 0.85f, 0.95f }, { 0.95f, 0.45f, 0.85f }, { 0.55f, 0.95f, 0.55f }, { 0.98f, 0.78f, 0.35f }, { 0.70f, 0.62f, 1.00f } };
		const float* c = kColors[look % 5];
		const int u = 2;                       // 1点の大きさ
		const int top = kFloorY - 30 * u;
		auto px = [&](int x0, int y0, int x1, int y1, const float* col, float a) {
			FillC(dc, Rc{ cx + x0 * u, top + y0 * u, cx + x1 * u, top + y1 * u }, col, a);
		};
		const float white[3] = { 1.0f, 1.0f, 1.0f }, black[3] = { 0.0f, 0.0f, 0.0f };
		Fill(dc, Rc{ cx - 10 * u, kFloorY - 2, cx + 10 * u, kFloorY }, 0.0f, 0.0f, 0.0f, 0.25f);   // 影
		px(-5, 0, 5, 10, c, 0.9f);              // 頭
		px(-2, 3, 0, 5, white, 0.95f);          // 目
		px(2, 3, 4, 5, white, 0.95f);
		px(-7, 11, 7, 23, c, 0.75f);            // 体
		px(-7, 11, 7, 12, white, 0.18f);
		const int step = walking ? (int)(frame % 2) * 2 : 0;   // 足
		px(-5, 23, -2, 28 - step, c, 0.85f);
		px(2, 23, 5, 26 + step, c, 0.85f);
		if ((look >> 3) & 1) px(5, 15, 7, 17, black, 0.6f);   // 端が少し欠けている（データの影らしく）
	}

	float Smooth(float t) { t = (std::max)(0.0f, (std::min)(1.0f, t)); return t * t * (3.0f - 2.0f * t); }
	int SlotCenterX(int i) { const Rc s = SlotRc(i); return (s.l + s.r) / 2; }
}

bool StallView::IsShown(const DDState* st) { return st->stallId >= 0; }

void StallView::Show(DDState* st, bool show) {
	const HostApi* h = st->host;
	if (show && st->stallId < 0) {
		StallSim::EnsureSlots(st->game.stall, st->stallRules);
		st->stallId = h->CreateSurface(h->host, kSurfStall, SurfaceDrag::PlacementOf(st->settings.stall, kDefault));
		h->SetSurfaceLayer(h->host, st->stallId, MS_LAYER_DESKTOP);
		h->SetDraggable(h->host, st->stallId, 0);   // 動かすのは日よけだけ（ボタンを押して動かないように）
		st->stallRt.nextCustomerMs = -1;            // 出すたびに次の客を数え直す
		st->stallAnim.active = false;
	}
	else if (!show && st->stallId >= 0) {
		h->DestroySurface(h->host, st->stallId);
		st->stallId = -1;
		st->stallDragging = false;
		st->stallAnim.active = false;
		st->stallRt.nextCustomerMs = -1;
	}
	h->RequestUpdateAfter(h->host, 0);
}

void StallView::Toggle(DDState* st) {
	st->settings.stallVisible = !IsShown(st);
	Show(st, st->settings.stallVisible);
	DDSaveSettings(st);
}

void StallView::Draw(DDState* st, const DrawContext* dc) {
	int mx = -1, my = -1;
	if (!CursorOnStall(st, mx, my)) mx = my = -1;
	const int64_t now = st->game.playMs;

	// 台（棚の後ろの板と、前の縁）
	Fill(dc, Rc{ 0, kAwnB, kW, kCounterB }, 0.07f, 0.08f, 0.12f, 0.94f);
	Fill(dc, Rc{ 0, kShelfB, kW, kCounterB }, 0.20f, 0.22f, 0.30f, 0.98f);
	Fill(dc, Rc{ 0, kShelfB, kW, kShelfB + 1 }, 0.55f, 0.6f, 0.75f, 0.6f);
	Fill(dc, Rc{ 4, kCounterB, 10, kH - 4 }, 0.12f, 0.13f, 0.18f, 0.9f);       // 台の脚
	Fill(dc, Rc{ kW - 10, kCounterB, kW - 4, kH - 4 }, 0.12f, 0.13f, 0.18f, 0.9f);

	// 日よけ：縦の縞（紺と青緑）と、下の縁の波
	for (int x = 0, i = 0; x < kW; x += 14, ++i) {
		const bool dark = (i % 2) == 0;
		Fill(dc, Rc{ x, 0, (std::min)(kW, x + 14), kAwnB }, dark ? 0.10f : 0.0f, dark ? 0.12f : 0.42f, dark ? 0.24f : 0.5f, 0.97f);
		Fill(dc, Rc{ x + 2, kAwnB, (std::min)(kW, x + 12), kAwnB + 4 }, dark ? 0.10f : 0.0f, dark ? 0.12f : 0.42f, dark ? 0.24f : 0.5f, 0.97f);
	}
	Fill(dc, Rc{ 0, 0, kW, 2 }, 1.0f, 1.0f, 1.0f, 0.15f);
	{
		const Rc plaque{ 10, 5, 74, 29 };
		Fill(dc, plaque, 0.02f, 0.03f, 0.06f, 0.85f);
		TextIn(dc, "露店", plaque, 1.0f, 0.95f, 0.8f, 1.0f);
	}
	const bool anyEmpty = std::any_of(st->game.stall.begin(), st->game.stall.end(), [](const StallSlot& s) { return s.Empty(); });
	const bool canStock = anyEmpty && std::any_of(st->game.storage.items.begin(), st->game.storage.items.end(),
		[](const GridItem& it) { return !it.locked; });   // 鍵の付いた物は出さない
	Button(dc, kStockBtn, "品出し", canStock && kStockBtn.In(mx, my), canStock);
	Button(dc, kCloseBtn, "×", kCloseBtn.In(mx, my));

	// 棚
	for (int i = 0; i < (int)st->game.stall.size() && i < 4; ++i) {
		const StallSlot& s = st->game.stall[(size_t)i];
		const Rc r = SlotRc(i);
		Fill(dc, r, 0.0f, 0.0f, 0.0f, 0.35f);
		if (s.Empty()) {
			TextIn(dc, "空き", Rc{ r.l, r.t, r.r, r.b - 26 }, 0.6f, 0.65f, 0.75f, 0.6f);
			continue;
		}
		float ca[3], cb[3];
		CrackView::RarityColors(st, s.rarity, ca, cb);
		Fill(dc, Rc{ r.l, r.t, r.l + 2, r.b }, ca[0], ca[1], ca[2], 0.8f);
		Fill(dc, Rc{ r.r - 2, r.t, r.r, r.b }, cb[0], cb[1], cb[2], 0.8f);
		// 種類（拡張子）
		char ext[24];
		snprintf(ext, sizeof(ext), ".%s", s.id.c_str());
		TextIn(dc, ext, Rc{ r.l, r.t + 2, r.r, r.t + 28 }, 1.0f, 1.0f, 1.0f, 0.95f);
		// レア度：点の★（文字にしないので、どのフォントでも同じ形。◇ は亀裂の識別記号の頭に使う）
		for (int k = 0; k < 5; ++k) {
			const int dx = (r.l + r.r) / 2 - 22 + k * 9, dy = r.t + 31;
			const bool on = k < s.rarity;
			// 7×7 の星。各段は [左, 右) の区間を最大2つ（足の段は左右に分かれる）
			static const int kSpan[7][4] = {
				{ 3, 4, 0, 0 }, { 3, 4, 0, 0 }, { 0, 7, 0, 0 }, { 1, 6, 0, 0 },
				{ 2, 5, 0, 0 }, { 1, 3, 4, 6 }, { 0, 2, 5, 7 } };
			for (int row = 0; row < 7; ++row)
				for (int k = 0; k < 4; k += 2) {
					if (kSpan[row][k + 1] <= kSpan[row][k]) continue;
					Fill(dc, Rc{ dx + kSpan[row][k], dy + row, dx + kSpan[row][k + 1], dy + row + 1 },
						on ? ca[0] : 0.3f, on ? ca[1] : 0.32f, on ? ca[2] : 0.4f, on ? 1.0f : 0.6f);
				}
		}
		// 値札（最後に「高い」と言われたら赤い縁と印）
		const Rc tag{ r.l + 8, r.t + 44, r.r - 8, r.t + 68 };
		const bool high = s.reaction == (int)StallSim::Reaction::High;
		Fill(dc, tag, 0.95f, 0.93f, 0.86f, 0.95f);
		if (high) {
			Fill(dc, Rc{ tag.l, tag.t, tag.r, tag.t + 2 }, 0.9f, 0.2f, 0.25f, 1.0f);
			Fill(dc, Rc{ tag.l, tag.b - 2, tag.r, tag.b }, 0.9f, 0.2f, 0.25f, 1.0f);
		}
		char price[24];
		snprintf(price, sizeof(price), "%d", s.price);
		TextIn(dc, price, tag, high ? 0.75f : 0.1f, 0.1f, 0.12f, 1.0f);
		// － 戻 ＋
		const char* labels[3] = { "－", "戻", "＋" };
		for (int k = 0; k < 3; ++k) {
			const Rc b = SlotBtn(i, k);
			Button(dc, b, labels[k], b.In(mx, my));
		}
	}

	// 客
	const DDState::StallAnim& an = st->stallAnim;
	if (an.active) {
		const int64_t t = now - an.startMs;
		const int sx = SlotCenterX(an.visit.slot);
		const uint32_t frame = (uint32_t)(t / 150);
		int cx;
		bool walking = true;
		if (t < kWalkMs) cx = (int)(kW + 16 + (sx - (kW + 16)) * Smooth((float)t / kWalkMs));
		else if (t < kWalkMs + kReactMs) { cx = sx; walking = false; }
		else cx = (int)(sx + (-24 - sx) * Smooth((float)(t - kWalkMs - kReactMs) / kLeaveMs));
		DrawCustomer(dc, cx, an.look, walking, frame);

		// 手に取って反応する間：吹き出し。売れたら値段が浮かぶ
		if (t >= kWalkMs && t < kWalkMs + kReactMs) {
			const float u = (float)(t - kWalkMs) / kReactMs;
			const char* say = "いいね";
			float cr = 0.45f, cg = 0.92f, cbb = 1.0f;
			if (an.visit.reaction == StallSim::Reaction::Cheap) { say = "安い！"; cr = 0.55f; cg = 1.0f; cbb = 0.55f; }
			else if (an.visit.reaction == StallSim::Reaction::High) { say = "高い…"; cr = 1.0f; cg = 0.4f; cbb = 0.45f; }
			const int bw = TextW(dc, say) + 14, bh = TextH(dc) + 4;
			const Rc bubble{ cx - bw / 2, kFloorY - 62 - bh - 6, cx + bw / 2, kFloorY - 62 - 6 };
			Fill(dc, bubble, 0.02f, 0.03f, 0.06f, 0.92f);
			Fill(dc, Rc{ bubble.l, bubble.b - 2, bubble.r, bubble.b }, cr, cg, cbb, 0.9f);
			Fill(dc, Rc{ cx - 2, bubble.b, cx + 2, bubble.b + 4 }, 0.02f, 0.03f, 0.06f, 0.92f);
			TextIn(dc, say, bubble, cr, cg, cbb, 1.0f);
			if (an.visit.sold) {
				char gain[24];
				snprintf(gain, sizeof(gain), "+%d", an.visit.price);
				const Rc sr = SlotRc(an.visit.slot);
				const int gy = sr.t + 44 - (int)(24 * u);
				Text(dc, gain, (sr.l + sr.r - TextW(dc, gain)) / 2, gy, 1.0f, 0.85f, 0.35f, 1.0f - u * u);
			}
		}
	}
}

bool StallView::OnMouseDown(DDState* st) {
	int x = 0, y = 0;
	if (!CursorOnStall(st, x, y)) return false;
	const HostApi* h = st->host;
	bool changed = false;
	if (kCloseBtn.In(x, y)) {
		st->settings.stallVisible = false;
		Show(st, false);
		DDSaveSettings(st);
		return true;
	}
	if (kStockBtn.In(x, y)) {
		DDAdvanceTime(st);
		const int n = StallSim::Stock(st->game.stall, st->game.storage, st->items, st->stallRules);
		changed = n > 0;
		if (changed) DDLog(L"stall", L"品出しした");
	}
	else if (y < kAwnB) {
		st->stallDragging = true;   // 日よけを掴んだら動かす
		st->stallGrabX = x;
		st->stallGrabY = y;
	}
	else {
		for (int i = 0; i < (int)st->game.stall.size() && i < 4; ++i) {
			if (st->game.stall[(size_t)i].Empty()) continue;
			if (SlotBtn(i, 0).In(x, y)) changed = StallSim::AdjustPrice(st->game.stall, i, -1, st->stallRules);
			else if (SlotBtn(i, 2).In(x, y)) changed = StallSim::AdjustPrice(st->game.stall, i, +1, st->stallRules);
			else if (SlotBtn(i, 1).In(x, y)) changed = StallSim::Withdraw(st->game.stall, i, st->game.storage, st->items);
			else continue;
			break;
		}
	}
	if (changed) DDSaveGame(st);
	h->RequestUpdateAfter(h->host, 0);
	return true;
}

void StallView::OnMouseUp(DDState* st) {
	if (st->stallId < 0 || !st->stallDragging) return;
	st->stallDragging = false;
	st->checkStallPos = true;   // 位置を読むのは次の OnUpdate（動かし終えた後）
	st->host->RequestUpdateAfter(st->host->host, 0);
}

void StallView::Update(DDState* st) {
	const HostApi* h = st->host;
	if (st->stallId < 0) return;
	if (st->stallDragging) SurfaceDrag::Follow(h, st->stallId, st->stallGrabX, st->stallGrabY);
	if (st->checkStallPos) {
		st->checkStallPos = false;
		if (SurfaceDrag::Record(h, st->stallId, st->settings.stall, kDefault)) {
			DDSaveSettings(st);
			DDLog(L"stall", L"露店の置き場所を記録した");
		}
	}

	// 来店の見せ方が終わったら次の客を待つ（見せている間は次の客を来させない）
	DDState::StallAnim& an = st->stallAnim;
	if (an.active && st->game.playMs - an.startMs >= kVisitMs) an.active = false;
	if (an.active) return;

	const StallSim::Visit v = StallSim::Advance(st->game.stall, st->stallRt, st->stallRules, st->items,
		st->game.playMs, st->game.money);
	if (!v.happened) return;
	an.active = true;
	an.startMs = st->game.playMs;
	an.visit = v;
	an.look = CrackSystem::Mix(st->stallRt.seed + 77u);
	DDSaveGame(st);   // 売れた・反応が残った
	DDLog(L"stall", v.sold ? L"客が買った" : L"客が値札を見て戻した");
}

int StallView::NextWakeMs(const DDState* st) {
	if (st->stallId < 0) return -1;
	if (st->stallDragging || st->stallAnim.active) return 33;
	if (st->stallRt.nextCustomerMs < 0) return 0;
	const int64_t rest = st->stallRt.nextCustomerMs - st->game.playMs;
	return rest > 0 ? (int)(std::min)(rest, (int64_t)60000) : 0;
}

int StallView::HitTest(const HitTestContext* hc) { return hc->ly < kCounterB + 4 ? 1 : 0; }

void StallView::CustomerNow(DDState* st) {
	if (st->stallId < 0) return;
	st->stallRt.nextCustomerMs = st->game.playMs;
	st->host->RequestUpdateAfter(st->host->host, 0);
}
