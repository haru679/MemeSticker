#include "ShopView.h"
#include "SurfaceDrag.h"
#include "../DeviceLook.h"
#include "../overlay/RestockView.h"
#include "CrackView.h"
#include <algorithm>
#include <cstdio>

namespace {
	using namespace Look;

	constexpr int kW = 320;
	constexpr int kSmallH = 112, kMediumH = 240;   // 小：客とレジだけ／中：陳列と売れた物（レシートに4件）も
	int HeightOf(const DDState* st) { return st->settings.shopMedium ? kMediumH : kSmallH; }
	// 既定の置き場所（左下、タスクバーの少し上）
	Placement DefaultOf(const DDState* st) { return Placement{ Anchor::BottomLeft, 24, 64, kW, HeightOf(st) }; }

	constexpr int kSignB = 26;                // 看板の帯の下（ここを掴んで動かす）
	// カウンターの天板の上（中の時は天板を広く取り、陳列の箱を置く）
	int CounterTop(const DDState* st) { return HeightOf(st) - (st->settings.shopMedium ? 64 : 30); }
	constexpr int kDoorL = 112, kDoorR = 196; // 鉄の扉（客はこの前に立つ）
	constexpr int kWinL = 214, kWinT = kSignB + 8, kWinW = 64, kWinH = 26;   // 高い所の小窓

	// 来店の見せ方の長さ（ms）
	constexpr int kAppearMs = 600, kReactMs = 1800, kFadeMs = 600;
	constexpr int kVisitMs = kAppearMs + kReactMs + kFadeMs;
	constexpr int kIdleTickMs = 400;          // 何も無い時の描き直し（サーバーの光・雨）

	const float kWall[3]    = { 0.075f, 0.07f, 0.085f };
	const float kJoint[3]   = { 0.09f, 0.085f, 0.10f };
	const float kSteel[3]   = { 0.13f, 0.13f, 0.15f };
	const float kSteelHi[3] = { 0.20f, 0.20f, 0.23f };
	const float kCounter[3] = { 0.17f, 0.14f, 0.12f };
	const float kCounterHi[3] = { 0.32f, 0.26f, 0.20f };
	const float kNeon[3]    = { 1.0f, 0.25f, 0.8f };
	const float kNeonCore[3] = { 1.0f, 0.75f, 0.93f };
	const float kGold[3]    = { 1.0f, 0.85f, 0.35f };
	const float kSaleText[3] = { 0.5f, 1.0f, 0.6f };

	const Rc kRestockBtn{ kW - 112, 5, kW - 62, 21 };
	const Rc kSizeBtn{ kW - 56, 5, kW - 34, 21 };   // 小 ⇔ 中
	const Rc kCloseBtn{ kW - 28, 5, kW - 6, 21 };

	bool CursorOnShop(const DDState* st, int& x, int& y) {
		const HostApi* h = st->host;
		if (st->shopId < 0 || !h->input->GetCursorLocal) return false;
		if (!h->input->GetCursorLocal(h->host, st->shopId, &x, &y)) return false;
		return !h->surface->IsTopmostAt || h->surface->IsTopmostAt(h->host, st->shopId);
	}

	float Smooth(float t) { t = (std::max)(0.0f, (std::min)(1.0f, t)); return t * t * (3.0f - 2.0f * t); }

	void FlatButton(const Pen& p, const Rc& r, const char* label) {
		const float face[3] = { 0.16f, 0.15f, 0.20f }, edge[3] = { 0.35f, 0.32f, 0.42f };
		p.Fill(r, face);
		p.Fill(Rc{ r.l, r.t, r.r, r.t + 1 }, edge); p.Fill(Rc{ r.l, r.b - 1, r.r, r.b }, edge);
		p.Fill(Rc{ r.l, r.t, r.l + 1, r.b }, edge); p.Fill(Rc{ r.r - 1, r.t, r.r, r.b }, edge);
		if (p.Hover(r)) p.Fill(r, kWhite, 0.12f);
		p.TextCenter(label, r, kInk);
	}

	// ネオンの文字：にじみ（外側ほど薄く）を重ねてから芯を描く
	void NeonText(const Pen& p, const char* s, int x, int y, const float* glow, const float* core) {
		for (int r = 2; r >= 1; --r)
			for (int dx = -r; dx <= r; dx += r)
				for (int dy = -r; dy <= r; dy += r)
					if (dx || dy) p.Text(s, x + dx, y + dy, glow, r == 2 ? 0.10f : 0.22f);
		p.Text(s, x, y, core);
	}

	// 1px の線（ケーブル用。点を並べる）
	void Line(const Pen& p, int x0, int y0, int x1, int y1, const float* c) {
		const int n = (std::max)(std::abs(x1 - x0), std::abs(y1 - y0));
		for (int i = 0; i <= n; ++i) {
			const int x = x0 + (x1 - x0) * i / (n ? n : 1), y = y0 + (y1 - y0) * i / (n ? n : 1);
			p.Fill(Rc{ x, y, x + 2, y + 2 }, c);
		}
	}

	//--- 奥の部屋 -------------------------------------------------------------
	void DrawRoom(const DDState* st, const Pen& p, uint32_t tick) {
		const int kCounterT = CounterTop(st);
		p.Fill(Rc{ 0, kSignB, kW, kCounterT }, kWall);
		for (int y = kSignB + 6; y < kCounterT; y += 9) p.Fill(Rc{ 0, y, kW, y + 1 }, kJoint);   // 打ちっぱなしの目地
		for (int x : { 60, 150, 240 }) p.Fill(Rc{ x, kSignB, x + 1, kCounterT }, kJoint);

		// 高い所の小窓（鉄格子）：外の夜とネオンのにじみ、雨。ネオンはたまに瞬く
		const Rc win{ kWinL, kWinT, kWinL + kWinW, kWinT + kWinH };
		p.Fill(Rc{ win.l - 3, win.t - 3, win.r + 3, win.b + 3 }, kSteel);
		const float night[3] = { 0.03f, 0.05f, 0.09f };
		p.Fill(win, night);
		const bool flicker = CrackSystem::Mix(tick * 31u) % 9u == 0;
		p.Fill(Rc{ win.l + 4, win.t + 14, win.l + 30, win.t + 20 }, kNeon, flicker ? 0.15f : 0.45f);
		p.Fill(Rc{ win.l + 36, win.t + 6, win.l + 60, win.t + 10 }, kAccent, 0.35f);
		const float rain[3] = { 0.7f, 0.8f, 1.0f };
		for (int i = 0; i < 10; ++i) {
			const uint32_t k = CrackSystem::Mix(0x5Au + (uint32_t)i * 977u);
			const int rx = win.l + 1 + (int)(k % (uint32_t)(kWinW - 2));
			const int ry = win.t + (int)((k / 97u + tick * 3u) % (uint32_t)kWinH);
			p.Fill(Rc{ rx, ry, rx + 1, (std::min)(ry + 4, win.b) }, rain, 0.3f);
		}
		for (int k = 1; k < 4; ++k) p.Fill(Rc{ win.l + k * kWinW / 4, win.t, win.l + k * kWinW / 4 + 2, win.b }, kSteelHi);
		p.Fill(Rc{ win.l - 20, win.b + 3, win.r + 20, kCounterT }, kNeon, 0.025f);   // 小窓の光が壁に落ちる

		// 鉄の扉（客の後ろ）とのぞき穴
		p.Fill(Rc{ kDoorL, kSignB + 10, kDoorR, kCounterT }, kSteel);
		p.Fill(Rc{ kDoorL, kSignB + 10, kDoorR, kSignB + 11 }, kSteelHi);
		p.Fill(Rc{ kDoorL, kSignB + 10, kDoorL + 1, kCounterT }, kSteelHi);
		p.Fill(Rc{ kDoorL + 4, kSignB + 22, kDoorR - 4, kSignB + 24 }, kSteelHi, 0.6f);
		p.Fill(Rc{ kDoorL + 8, kSignB + 16, kDoorL + 20, kSignB + 20 }, kBlack);

		// サーバーの棚（左）：小さな光がまたたく
		const Rc rack{ 10, kSignB + 8, 56, kCounterT };
		const float rackFace[3] = { 0.10f, 0.10f, 0.12f }, slot[3] = { 0.06f, 0.06f, 0.07f };
		p.Fill(rack, rackFace);
		static const float kLed[3][3] = { { 0.3f, 1.0f, 0.5f }, { 0.25f, 0.92f, 1.0f }, { 1.0f, 0.6f, 0.2f } };
		int row = 0;
		for (int y = rack.t + 4; y < rack.b - 4; y += 7, ++row) {
			p.Fill(Rc{ rack.l + 3, y, rack.r - 3, y + 5 }, slot);
			for (int k = 0; k < 4; ++k) {
				const uint32_t m = CrackSystem::Mix((uint32_t)(row * 4 + k) * 2654435761u + tick / (1u + (uint32_t)k));
				if (m % 5u < 3u) p.Fill(Rc{ rack.l + 6 + k * 4, y + 2, rack.l + 8 + k * 4, y + 3 }, kLed[m % 3u]);
			}
		}
		// 天井から垂れたケーブル
		const float cable[3] = { 0.04f, 0.04f, 0.05f };
		Line(p, 70, kSignB, 74, kSignB + 18, cable); Line(p, 74, kSignB + 18, 66, kSignB + 30, cable);
		Line(p, 88, kSignB, 86, kSignB + 12, cable); Line(p, 86, kSignB + 12, 94, kSignB + 22, cable);
		(void)st;
	}

	//--- 客：人かロボットかも分からない影 --------------------------------------
	// 頭の形・光る点の並び・色・胸の印を look から選ぶ。輪郭はにじみ、横にノイズが走る
	void DrawGhost(const Pen& p, int x, int y, uint32_t look, float alpha, uint32_t tick) {
		static const char* kHeads[4][6] = {
			{ "..XXXX..", ".XXXXXX.", "XXXXXXXX", "XXXXXXXX", "XXXXXXXX", ".XXXXXX." },
			{ "XXXXXXXX", "XXXXXXXX", "XXXXXXXX", "XXXXXXXX", "XXXXXXXX", ".XXXXXX." },
			{ "...XX...", "..XXXX..", ".XXXXXX.", "XXXXXXXX", "XXXXXXXX", ".XXXXXX." },
			{ ".X....X.", ".XXXXXX.", "XXXXXXXX", "XXXXXXXX", "XXXXXXXX", ".XXXXXX." } };
		static const int kEyes[4][4][2] = {
			{ { 2, 3 }, { 5, 3 }, { -1, 0 }, { -1, 0 } }, { { 1, 2 }, { 2, 2 }, { 5, 2 }, { 6, 2 } },
			{ { 3, 3 }, { -1, 0 }, { -1, 0 }, { -1, 0 } }, { { 2, 2 }, { 5, 4 }, { 3, 3 }, { -1, 0 } } };
		static const float kTints[4][3] = { { 0.25f, 0.92f, 1.0f }, { 1.0f, 0.25f, 0.8f }, { 1.0f, 0.75f, 0.3f }, { 0.5f, 1.0f, 0.6f } };
		const int head = (int)(look % 4u), eyes = (int)((look >> 2) % 4u), tintI = (int)((look >> 4) % 4u);
		const float* tint = kTints[tintI];
		const float body[3] = { 0.015f, 0.015f, 0.02f };
		constexpr int u = 3;
		auto px = [&](int cx, int cy, const float* c, float a) {
			p.Fill(Rc{ x + cx * u, y + cy * u, x + (cx + 1) * u, y + (cy + 1) * u }, c, a * alpha);
		};
		for (int ry = 0; ry < 6; ++ry)
			for (int rx = 0; rx < 8; ++rx) if (kHeads[head][ry][rx] == 'X') px(rx + 3, ry, body, 1.0f);
		for (int ry = 7; ry < 17; ++ry) {
			const int w = (std::min)(14, 8 + (ry - 6)), l = (14 - w) / 2;
			for (int rx = l; rx < l + w; ++rx) px(rx, ry, body, 1.0f);
			px(l, ry, tint, 0.22f); px(l + w - 1, ry, tint, 0.22f);   // 逆光の縁
		}
		// 輪郭のにじみ（少しずつ変わる。形が定まらない）
		for (int i = 0; i < 22; ++i) {
			const uint32_t k = CrackSystem::Mix(look * 131u + (uint32_t)i * 7919u + tick / 2u);
			const int ry = (int)(k % 17u), side = (k >> 5) & 1u ? 1 : -1;
			const int rx = (side < 0 ? 2 : 11) + side * (int)((k >> 8) % 3u) - (side < 0 ? 0 : 1);
			px(rx, ry, body, (k >> 12) & 1u ? 0.35f : 0.6f);
		}
		// 横に走るノイズ
		for (int i = 0; i < 2; ++i) {
			const uint32_t k = CrackSystem::Mix(look + (uint32_t)i * 17u + tick);
			const int ry = (int)(k % 17u), off = (int)((k >> 6) % 5u) - 2;
			for (int rx = 3; rx < 11; ++rx) px(rx + off, ry, tint, 0.06f);
		}
		// 光る点（目かセンサーか分からない）と、胸の小さな印
		for (int e = 0; e < 4; ++e) {
			if (kEyes[eyes][e][0] < 0) continue;
			const int ex = kEyes[eyes][e][0] + 3, ey = kEyes[eyes][e][1];
			p.Fill(Rc{ x + ex * u - 2, y + ey * u - 2, x + (ex + 1) * u + 2, y + (ey + 1) * u + 2 }, tint, 0.18f * alpha);
			px(ex, ey, tint, 1.0f);
		}
		if ((look >> 6) & 1u) { px(6, 10, tint, 0.5f); px(7, 10, tint, 0.5f); px(6, 11, tint, 0.5f); }
		else { px(7, 10, tint, 0.5f); px(6, 11, tint, 0.5f); px(7, 11, tint, 0.5f); px(8, 11, tint, 0.5f); }
	}

	void Bubble(const Pen& p, int x, int y, const char* say, const float* col) {
		const int w = p.TextW(say) + 12, h = p.TextH() + 6;
		const float paper[3] = { 0.95f, 0.95f, 0.92f };
		p.Fill(Rc{ x, y, x + w, y + h }, paper);
		p.Fill(Rc{ x + 6, y + h, x + 10, y + h + 4 }, paper);
		p.Text(say, x + 6, y + 3, col);
	}


	// 中：天板に置いた陳列の箱。お店の在庫（4×3）をそのまま縮めて映す（1マス 12px）
	void DrawShowcase(DDState* st, const Pen& p, const Rc& box) {
		const float frame[3] = { 0.10f, 0.08f, 0.08f }, glass[3] = { 0.02f, 0.04f, 0.05f };
		const StashGrid& g = st->game.shopStock;
		constexpr int c = 12;
		p.Fill(box, frame);
		const Rc in{ box.l + 4, box.t + 4, box.l + 4 + g.w * c, box.t + 4 + g.h * c };
		p.Fill(in, glass);
		for (const GridItem& it : g.items) {
			const Grid::Cells cells = Grid::CellsOf(st->items, it.id, it.rot);
			float a[3], b[3];
			CrackView::RarityColors(st, it.rarity, a, b);
			for (int y = 0; y < cells.h; ++y)
				for (int x = 0; x < cells.w; ++x)
					if (cells.At(x, y)) p.Fill(Rc{ in.l + (it.x + x) * c + 1, in.t + (it.y + y) * c + 1, in.l + (it.x + x + 1) * c, in.t + (it.y + y + 1) * c },
						a, it.price > 0 ? 0.6f : 0.2f);   // 値札の無い物は暗い（売っていない）
			p.Fill(Rc{ in.l + it.x * c + 2, in.t + it.y * c + c - 4, in.l + it.x * c + 3 + it.rarity, in.t + it.y * c + c - 2 }, b);
		}
		p.Fill(Rc{ in.l, in.t, in.r, in.t + 4 }, kWhite, 0.08f);   // ガラスの照り
		p.UseBody();
		char line[32];
		snprintf(line, sizeof(line), "陳列 %d", Grid::Total(g));
		p.Text(line, box.r + 8, box.b - p.TextH(), kDim);
	}

	// 中：壁に留めたレシート。客の反応を新しい順に（売れなかった時も。物・★・値段・反応）。
	// 入るだけの行を出す（文字の高さはフォントで変わるので、範囲から行数を決める）
	// 売れた物のレシート（新しい順）。幅が狭いので反応の列は無く、安く売れた物は値段を青で出す
	void DrawReceipt(const DDState* st, const Pen& p, const Rc& r) {
		const float paper[3] = { 0.92f, 0.90f, 0.84f }, ink[3] = { 0.15f, 0.15f, 0.15f }, rule[3] = { 0.6f, 0.58f, 0.52f };
		const float blue[3] = { 0.1f, 0.4f, 0.6f };
		p.Fill(r, paper);
		for (int x = r.l; x < r.r; x += 4) p.Fill(Rc{ x, r.b, x + 2, r.b + 2 }, paper);   // 破った端
		p.UseBody();
		const int lh = p.TextH();
		p.Text("売れた物", r.l + 6, r.t + 2, ink);
		p.Fill(Rc{ r.l + 6, r.t + 3 + lh, r.r - 6, r.t + 4 + lh }, rule);
		int y = r.t + 6 + lh;
		const int rows = (std::max)(1, (r.b - 2 - y) / lh);
		// 列：名前 ／ ★ ／ 値段（右そろえ）
		const int starX = r.l + 6 + p.TextW(".mp3") + 4;
		const int priceR = r.r - 6;
		const auto& v = st->game.visits;
		int n = 0;
		for (int i = (int)v.size() - 1; i >= 0 && n < rows; --i) {
			const VisitRecord& s = v[(size_t)i];
			if (!s.Sold()) continue;   // 戻された物は端末のアーカイブで見る
			char a[16], st2[8], b[16];
			snprintf(a, sizeof(a), ".%s", s.id.c_str());
			snprintf(st2, sizeof(st2), "★%d", s.rarity);
			snprintf(b, sizeof(b), "%d", s.price);
			p.Text(a, r.l + 6, y, ink);
			p.Text(st2, starX, y, rule);
			p.Text(b, priceR - p.TextW(b), y, s.reaction == (int)StallSim::Reaction::Cheap ? blue : ink);
			y += lh;
			++n;
		}
		if (n == 0) p.Text("まだありません", r.l + 6, y, rule);
	}

	// 客が来たら：出していれば見せ方を始め、出していなければ記録だけ（裏で売れる）
	void OnVisit(DDState* st, const ShopSim::Visit& v) {
		if (st->shopId >= 0) {
			DDState::ShopAnim& an = st->shopAnim;
			an.active = true;
			an.startMs = st->game.playMs;
			an.visit = v;
			an.look = CrackSystem::Mix(st->shopRt.seed + 77u);
		}
		if (v.sold) st->restSel = -1;   // 売れて在庫の番号がずれるので、補充の窓の選びは外す
		DDSaveGame(st);
		DDLog(L"shop", v.sold ? L"客が買った" : L"客が値札を見て戻した");
	}

	bool HasPricedStock(const DDState* st) {
		for (const GridItem& it : st->game.shopStock.items) if (it.price > 0) return true;
		return false;
	}
}

bool ShopView::IsShown(const DDState* st) { return st->shopId >= 0; }

void ShopView::Show(DDState* st, bool show) {
	const HostApi* h = st->host;
	if (show && st->shopId < 0) {
		// デスクトップ層（亀裂・ウィジェットと同じくアプリの奥）。潜っている間は全画面の後ろに隠れるので、
		// 潜る時に消さなくてよい。消していても、値札の付いた在庫があれば裏で売れる
		st->shopId = h->surface->CreateSurface(h->host, kSurfShop, SurfaceDrag::PlacementOf(st->settings.shop, DefaultOf(st)));
		h->surface->SetSurfaceLayer(h->host, st->shopId, MS_LAYER_DESKTOP);
		h->surface->SetDraggable(h->host, st->shopId, 0);   // 動かすのは看板の帯だけ（ボタンを押して動かないように）
		st->shopAnim.active = false;
	}
	else if (!show && st->shopId >= 0) {
		h->surface->DestroySurface(h->host, st->shopId);
		st->shopId = -1;
		st->shopDragging = false;
		st->shopAnim.active = false;
	}
	h->time->RequestUpdateAfter(h->host, 0);
}

void ShopView::Toggle(DDState* st) {
	st->settings.shopVisible = !IsShown(st);
	Show(st, st->settings.shopVisible);
	DDSaveSettings(st);
}

void ShopView::Draw(DDState* st, const DrawContext* dc) {
	Pen p{ dc };
	int mx = -1, my = -1;
	if (!CursorOnShop(st, mx, my)) mx = my = -1;
	p.mx = mx; p.my = my;
	p.bodyFont = st->fontShopSmall;
	p.headFont = st->fontShopSign;
	const int64_t now = st->game.playMs;
	const uint32_t tick = (uint32_t)(now / kIdleTickMs);
	const int kH = HeightOf(st), kCounterT = CounterTop(st);

	DrawRoom(st, p, tick);

	// 客（扉の前）
	const DDState::ShopAnim& an = st->shopAnim;
	const int gx = (kDoorL + kDoorR) / 2 - 21, gy = kCounterT - 51;
	if (an.active) {
		const int64_t t = now - an.startMs;
		float alpha = 1.0f;
		if (t < kAppearMs) alpha = Smooth((float)t / kAppearMs);
		else if (t >= kAppearMs + kReactMs) alpha = 1.0f - Smooth((float)(t - kAppearMs - kReactMs) / kFadeMs);
		DrawGhost(p, gx, gy, an.look, alpha, (uint32_t)(now / 120));
	}

	// 手前のカウンター（卓上の灯りの照り返し）とレジの画面
	p.Fill(Rc{ 0, kCounterT, kW, kH }, kCounter);
	p.Fill(Rc{ 0, kCounterT, kW, kCounterT + 2 }, kCounterHi);
	p.Fill(Rc{ 0, kCounterT - 30, 120, kCounterT }, kGold, 0.03f);
	{
		const Rc reg{ 160, kCounterT + 5, kW - 8, kCounterT + 25 };
		p.Fill(reg, Look::kBlack);
		const float edge[3] = { 0.3f, 0.3f, 0.34f };
		p.Fill(Rc{ reg.l, reg.t, reg.r, reg.t + 1 }, edge); p.Fill(Rc{ reg.l, reg.b - 1, reg.r, reg.b }, edge);
		p.UseBody();
		char line[96];
		// 最後に売れた物（売れなかった反応は飛ばす）
		const VisitRecord* sold = nullptr;
		for (int i = (int)st->game.visits.size() - 1; i >= 0 && !sold; --i)
			if (st->game.visits[(size_t)i].Sold()) sold = &st->game.visits[(size_t)i];
		if (sold) snprintf(line, sizeof(line), "売れた .%s ★%d %d", sold->id.c_str(), sold->rarity, sold->price);
		else snprintf(line, sizeof(line), "まだ売れていません");
		p.Text(line, reg.l + 6, (reg.t + reg.b - p.TextH()) / 2, kSaleText);
	}

	if (st->settings.shopMedium) {
		DrawShowcase(st, p, Rc{ 40, kCounterT + 8, 40 + 4 * 12 + 8, kCounterT + 8 + 3 * 12 + 8 });
		// 扉の右、小窓の下から天板の少し上まで（扉ともレジの画面とも重ならない）
		DrawReceipt(st, p, Rc{ kDoorR + 8, kWinT + kWinH + 8, kW - 8, kCounterT - 8 });
	}

	// 反応の吹き出しと、売れた時に浮かぶ金額
	if (an.active) {
		const int64_t t = now - an.startMs;
		if (t >= kAppearMs && t < kAppearMs + kReactMs) {
			const float u = (float)(t - kAppearMs) / kReactMs;
			const char* say = "いいね";
			const float green[3] = { 0.1f, 0.45f, 0.2f }, blue[3] = { 0.1f, 0.4f, 0.6f };
			const float* col = green;
			if (an.visit.reaction == StallSim::Reaction::Cheap) { say = "安い！"; col = blue; }
			else if (an.visit.reaction == StallSim::Reaction::High) { say = "高い…"; col = kRed; }
			p.UseBody();
			// 中の時は右の壁にレシートがあるので、吹き出しは客の左に出す
			const int bx = st->settings.shopMedium ? gx - (p.TextW(say) + 12) + 6 : gx + 46;
			Bubble(p, bx, (std::max)(kSignB + 4, gy - 18), say, col);
			if (an.visit.sold) {
				char gain[24];
				snprintf(gain, sizeof(gain), "+%d", an.visit.item.price);
				p.Text(gain, 170, kCounterT - 6 - (int)(18 * u), kGold, 1.0f - u * u);
			}
		}
	}

	// 看板の帯（最後に描いて、上に重ねる）
	p.Fill(Rc{ 0, 0, kW, kSignB }, Look::kBlack);
	const float line[3] = { 0.25f, 0.2f, 0.3f };
	p.Fill(Rc{ 0, kSignB - 1, kW, kSignB }, line);
	p.UseHead();
	NeonText(p, "お店", 10, (kSignB - p.TextH()) / 2, kNeon, kNeonCore);
	const int nameR = 10 + p.TextW("お店");
	p.UseBody();
	const bool open = HasPricedStock(st);
	p.Text(open ? "営業中" : "準備中", nameR + 10, (kSignB - p.TextH()) / 2 + 1, open ? kAccent : kDim);
	FlatButton(p, kRestockBtn, "補充");
	FlatButton(p, kSizeBtn, st->settings.shopMedium ? "小" : "中");
	FlatButton(p, kCloseBtn, "×");
}

bool ShopView::OnMouseDown(DDState* st) {
	int x = 0, y = 0;
	if (!CursorOnShop(st, x, y)) return false;
	const HostApi* h = st->host;
	if (kCloseBtn.In(x, y)) {
		st->settings.shopVisible = false;
		Show(st, false);
		DDSaveSettings(st);
		return true;
	}
	if (kRestockBtn.In(x, y)) RestockView::Open(st);
	else if (kSizeBtn.In(x, y)) {
		// 小 ⇔ 中。置き場所の基準はそのまま、高さだけ変える
		st->settings.shopMedium = !st->settings.shopMedium;
		h->surface->MoveSurface(h->host, st->shopId, SurfaceDrag::PlacementOf(st->settings.shop, DefaultOf(st)));
		DDSaveSettings(st);
	}
	else if (y < kSignB) {
		st->shopDragging = true;   // 看板の帯を掴んだら動かす
		st->shopGrabX = x;
		st->shopGrabY = y;
	}
	h->time->RequestUpdateAfter(h->host, 0);
	return true;
}

void ShopView::OnMouseUp(DDState* st) {
	if (st->shopId < 0 || !st->shopDragging) return;
	st->shopDragging = false;
	st->checkShopPos = true;   // 位置を読むのは次の OnUpdate（動かし終えた後）
	st->host->time->RequestUpdateAfter(st->host->host, 0);
}

void ShopView::Update(DDState* st) {
	const HostApi* h = st->host;
	if (st->shopId >= 0) {
		if (st->shopDragging) SurfaceDrag::Follow(h, st->shopId, st->shopGrabX, st->shopGrabY);
		if (st->checkShopPos) {
			st->checkShopPos = false;
			if (SurfaceDrag::Record(h, st->shopId, st->settings.shop, DefaultOf(st))) {
				DDSaveSettings(st);
				DDLog(L"shop", L"お店の置き場所を記録した");
			}
		}
		// 来店の見せ方が終わったら次の客を待つ（見せている間は次の客を来させない）
		DDState::ShopAnim& an = st->shopAnim;
		if (an.active && st->game.playMs - an.startMs >= kVisitMs) an.active = false;
		if (an.active) return;
	}
	// 客は、お店を消していても来る（値札の付いた在庫がある間。無ければ時刻だけ先へ送る）
	const ShopSim::Visit v = ShopSim::Advance(st->game.shopStock, st->shopRt, st->shopRules, st->items, st->game.playMs,
		st->game.money, st->game.priceRecords, st->game.visits);
	if (v.happened) OnVisit(st, v);
}

int ShopView::NextWakeMs(const DDState* st) {
	long long best = -1;
	if (st->shopId >= 0) {
		if (st->shopDragging || st->shopAnim.active) return 33;
		best = kIdleTickMs - st->game.playMs % kIdleTickMs;   // サーバーの光・雨
	}
	// 次の客（消していても、値札の付いた在庫があれば起きる）
	if (st->shopId >= 0 || HasPricedStock(st)) {
		if (st->shopRt.nextCustomerMs < 0) return 0;
		const long long rest = (std::max)((int64_t)0, st->shopRt.nextCustomerMs - st->game.playMs);
		best = best < 0 ? rest : (std::min)(best, rest);
	}
	return (int)(std::min)(best, (long long)60000);
}

void ShopView::CustomerNow(DDState* st) {
	st->shopRt.nextCustomerMs = st->game.playMs;
	st->host->time->RequestUpdateAfter(st->host->host, 0);
}
