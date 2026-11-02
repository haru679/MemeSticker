#include "DiveView.h"
#include "../DeviceLook.h"
#include "../desktop/CrackView.h"
#include "../desktop/CrackCard.h"
#include "../platform/SaveFile.h"
#include "../logic/dive/Loot.h"
#include "../overlay/Terminal.h"
#include "../overlay/StorageView.h"
#include "../overlay/RestockView.h"
#include "../overlay/GridPainter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
	using Mode = DDState::Dive::Mode;

	constexpr double kMaxDeltaMs = 100.0;   // 止まっていた後に大きな経過が来ても、演出と部屋を飛ばさない
	constexpr int    kMaxStepsPerUpdate = 6;
	constexpr int    kFastFrameMs = 40;     // 演出中の見た目のコマ（ふだんの亀裂より速くちらつかせる）

	// 確認用の仮の亀裂の番号（本物の亀裂の番号とぶつからない大きな値）
	constexpr uint32_t kPreviewCrackId = 0xFFFFFF00u;

	//--------------------------------------------------------
	// 描く道具
	//--------------------------------------------------------
	void Fill(const DrawContext* dc, int l, int t, int r, int b, float cr, float cg, float cb, float a) {
		if (r <= l || b <= t || a <= 0.0f) return;
		RECT rc = { l, t, r, b };
		dc->FillRect(dc->impl, rc, cr, cg, cb, a);
	}
	void FillC(const DrawContext* dc, int l, int t, int r, int b, const float* c, float a) {
		Fill(dc, l, t, r, b, c[0], c[1], c[2], a);
	}
	void Black(const DrawContext* dc, float a) { Fill(dc, 0, 0, dc->width, dc->height, 0.0f, 0.0f, 0.0f, a); }

	// 白い光の玉に色を掛けて、光を足す
	void Glow(const DDState* st, const DrawContext* dc, int cx, int cy, int w, int h,
		float r, float g, float b, float a) {
		if (st->glowTex <= 0 || !dc->DrawImageEx || a <= 0.0f || w <= 0 || h <= 0) return;
		dc->DrawImageEx(dc->impl, Placement{ Anchor::TopLeft, cx - w / 2, cy - h / 2, w, h },
			st->glowTex, 0, r, g, b, a, MS_BLEND_ADD);
	}


	void TextCenter(const DrawContext* dc, const char* s, int cx, int y, float a) {
		const int w = dc->TextWidth ? dc->TextWidth(dc->impl, s) : 0;
		if (dc->DrawTextColor) dc->DrawTextColor(dc->impl, s, cx - w / 2, y, 1.0f, 1.0f, 1.0f, a);
		else dc->DrawText(dc->impl, s, cx - w / 2, y);
	}

	float Smooth(float t) { t = (std::max)(0.0f, (std::min)(1.0f, t)); return t * t * (3.0f - 2.0f * t); }
	float Lerp(float a, float b, float t) { return a + (b - a) * t; }

	//--------------------------------------------------------
	// 状態の切り替え
	//--------------------------------------------------------
	void SetCursor(DDState* st, bool visible) {
		DDState::Dive& d = st->dive;
		if (d.cursorHidden == !visible) return;
		d.cursorHidden = !visible;
		if (st->host->input->SetCursorVisible) st->host->input->SetCursorVisible(st->host->host, visible ? 1 : 0);
	}

	// 遊んでいる画面のサーフェス（疑似フルスクリーンが使えればそちら）
	int PlayId(const DDState* st) {
		const DDState::Dive& d = st->dive;
		return (d.fullId >= 0) ? d.fullId : d.surfId;
	}

	// 部屋で遊んでいて、カーソルの下が自分の画面の時だけカーソルを消す
	// （ランチャーなどが手前に出たら、その上ではカーソルを出す）
	void UpdateCursor(DDState* st) {
		const DDState::Dive& d = st->dive;
		const int id = PlayId(st);
		const bool play = d.mode == Mode::Room && !d.paused && !d.memOpen && id >= 0;
		const bool over = play && st->host->surface->IsTopmostAt && st->host->surface->IsTopmostAt(st->host->host, id);
		SetCursor(st, !over);
	}

	//--------------------------------------------------------
	// サーフェス
	//   演出（透明な所が要る段）はオーバーレイ、遊ぶ画面は疑似フルスクリーン（基盤の層）。
	//   切り替えの瞬間にデスクトップが一瞬見えないよう、黒い所で「次の面を先に出してから、前の面を消す」。
	//   疑似フルスクリーンが使えない基盤では、オーバーレイ1枚で通す（前面から外れたらデスクトップ層へ下げる）
	//--------------------------------------------------------
	Placement FullScreenPlacement(const DDState* st) {
		int sw = 1920, sh = 1080;
		if (st->host->surface->GetScreenSize) st->host->surface->GetScreenSize(st->host->host, &sw, &sh);
		return Placement{ Anchor::TopLeft, 0, 0, sw, sh };
	}

	void CreateOver(DDState* st) {
		DDState::Dive& d = st->dive;
		if (d.surfId >= 0) return;
		const HostApi* h = st->host;
		d.surfId = h->surface->CreateSurface(h->host, kSurfDive, FullScreenPlacement(st));
		h->surface->SetDraggable(h->host, d.surfId, 0);
		h->surface->BringToFront(h->host, d.surfId);
	}
	void DestroyOver(DDState* st) {
		DDState::Dive& d = st->dive;
		if (d.surfId < 0) return;
		st->host->surface->DestroySurface(st->host->host, d.surfId);
		d.surfId = -1;
	}

	// 疑似フルスクリーンの面を出して前面を取る。基盤に無ければ false（以後はオーバーレイ1枚で通す）
	bool CreateFull(DDState* st) {
		DDState::Dive& d = st->dive;
		if (d.fullId >= 0) return true;
		if (!d.useFull) return false;
		const HostApi* h = st->host;
		const int id = h->surface->CreateSurface(h->host, kSurfDiveFull, FullScreenPlacement(st));
		h->surface->SetDraggable(h->host, id, 0);
		if (!h->surface->SetSurfaceLayer(h->host, id, MS_LAYER_FULLSCREEN)) {
			h->surface->DestroySurface(h->host, id);
			d.useFull = false;
			DDLog(L"dive", L"疑似フルスクリーンの層が無い基盤。オーバーレイで続ける");
			return false;
		}
		d.fullId = id;
		if (h->input->TakeKeyboardFocus) h->input->TakeKeyboardFocus(h->host, id);
		return true;
	}
	void DestroyFull(DDState* st) {
		DDState::Dive& d = st->dive;
		if (d.fullId < 0) return;
		st->host->surface->DestroySurface(st->host->host, d.fullId);   // 層が空になると、基盤がウィンドウをしまう
		d.fullId = -1;
	}

	// オーバーレイ1枚の時：前面から外れたらデスクトップ層へ下がり、他のアプリが手前に出られるようにする
	void GoBehind(DDState* st) {
		DDState::Dive& d = st->dive;
		if (d.fullId >= 0 || d.behind || d.surfId < 0) return;
		d.behind = true;
		st->host->surface->SetSurfaceLayer(st->host->host, d.surfId, MS_LAYER_DESKTOP);
	}
	// 遊ぶ画面を手前に戻して前面を取る
	void ComeFront(DDState* st) {
		DDState::Dive& d = st->dive;
		const HostApi* h = st->host;
		if (d.fullId < 0 && d.surfId >= 0) {
			if (d.behind) {
				d.behind = false;
				h->surface->SetSurfaceLayer(h->host, d.surfId, MS_LAYER_OVERLAY);
			}
			h->surface->BringToFront(h->host, d.surfId);
		}
		const int id = PlayId(st);
		if (id >= 0 && h->input->TakeKeyboardFocus) h->input->TakeKeyboardFocus(h->host, id);
	}

	// lostFocus：別のアプリへ移った（Esc で止めた時は false）
	void Pause(DDState* st, bool lostFocus) {
		DDState::Dive& d = st->dive;
		d.paused = true;
		d.input.Clear();                              // 押しっぱなしのキーを残さない
		if (lostFocus) GoBehind(st);                  // 疑似フルスクリーンなら、ウィンドウが普通に奥へ回る
		UpdateCursor(st);
		st->host->time->SetContinuous(st->host->host, 0);   // 止まっている間は回さない（クリックかキーで起きる）
		DDLog(L"dive", lostFocus ? L"ポーズ（前面から外れた）" : L"ポーズ");
	}

	void Resume(DDState* st) {
		DDState::Dive& d = st->dive;
		ComeFront(st);
		d.paused = false;
		d.input.Clear();
		UpdateCursor(st);
		st->host->time->SetContinuous(st->host->host, 1);
		DDLog(L"dive", L"再開");
	}

	//--------------------------------------------------------
	// 潜行中の携帯メモリ（Tab で開く）
	//   その場で並べ替え・回す・捨てるだけ（ストレージは無い）。開いている間は部屋の時間を止め、カーソルを出す。
	//   描き方と掴む時の計算はストレージの窓と同じ（GridPainter）。文字は端末のフォント
	//--------------------------------------------------------
	constexpr int kMemTitleH = 30;
	constexpr double kMemMessageMs = 2500;

	struct MemLayout {
		Look::Rc frame{}, grid{}, trash{}, close{};
		int labelY = 0, infoY = 0;
	};

	MemLayout MemLayoutOf(const DDState* st, int W, int H) {
		using GridPainter::kCell;
		const StashGrid& m = st->dive.room.memory;
		const int gw = m.w * kCell, gh = m.h * kCell;
		const int pw = (std::max)(gw + 32, 380), ph = kMemTitleH + 32 + gh + 12 + 26 + 10 + 22 + 12;
		MemLayout L;
		L.frame = Look::Rc{ (W - pw) / 2, (H - ph) / 2, (W - pw) / 2 + pw, (H - ph) / 2 + ph };
		L.labelY = L.frame.t + kMemTitleH + 8;
		L.grid = Look::Rc{ L.frame.l + 16, L.frame.t + kMemTitleH + 32, L.frame.l + 16 + gw, L.frame.t + kMemTitleH + 32 + gh };
		const int by = L.grid.b + 12;
		L.trash = Look::Rc{ L.frame.r - 16 - 96, by, L.frame.r - 16, by + 26 };
		L.infoY = by + 26 + 10;
		L.close = Look::Rc{ L.frame.r - 30, L.frame.t + 4, L.frame.r - 6, L.frame.t + kMemTitleH - 4 };
		return L;
	}

	MemLayout MemLayoutNow(const DDState* st) {
		int sw = 1920, sh = 1080;
		if (st->host->surface->GetScreenSize) st->host->surface->GetScreenSize(st->host->host, &sw, &sh);
		return MemLayoutOf(st, sw, sh);
	}

	void MemSay(DDState* st, const char* text) {
		DDState::Dive& d = st->dive;
		d.memMessage = text;
		d.memMessageUntilMs = d.memClockMs + kMemMessageMs;
	}

	void MemCursor(const DDState* st, int& x, int& y) {
		x = y = -1;
		const int id = PlayId(st);
		if (id >= 0 && st->host->input->GetCursorLocal) st->host->input->GetCursorLocal(st->host->host, id, &x, &y);
	}

	void OpenMemory(DDState* st) {
		DDState::Dive& d = st->dive;
		d.memOpen = true;
		d.memClockMs = 0;
		d.memMessageUntilMs = -1;
		d.input.Clear();   // 押しっぱなしの移動を残さない
		UpdateCursor(st);
	}

	void CloseMemory(DDState* st) {
		DDState::Dive& d = st->dive;
		if (d.memHeld.active) GridPainter::Return(st, d.room.memory, d.memHeld);
		d.memOpen = false;
		d.input.Clear();
		UpdateCursor(st);
	}

	void MemMouseDown(DDState* st) {
		DDState::Dive& d = st->dive;
		const MemLayout L = MemLayoutNow(st);
		int x = 0, y = 0;
		MemCursor(st, x, y);
		if (L.close.In(x, y)) { CloseMemory(st); return; }
		if (!d.memHeld.active) GridPainter::Pick(st, d.room.memory, L.grid, 0, x, y, d.memHeld);
	}

	void MemMouseUp(DDState* st) {
		DDState::Dive& d = st->dive;
		if (!d.memHeld.active) return;
		const MemLayout L = MemLayoutNow(st);
		int x = 0, y = 0;
		MemCursor(st, x, y);
		if (L.trash.In(x, y)) {
			char m[96];
			snprintf(m, sizeof(m), "捨てました：.%s %s", d.memHeld.item.id.c_str(), GridPainter::StarsOf(d.memHeld.item.rarity).c_str());
			MemSay(st, m);
			d.memHeld.active = false;
			return;
		}
		if (L.grid.In(x, y)) {
			GridItem it = d.memHeld.item;
			GridPainter::DropCell(L.grid, x, y, d.memHeld, it.x, it.y);
			if (Grid::Place(d.room.memory, st->items, it) >= 0) { d.memHeld.active = false; return; }
		}
		GridPainter::Return(st, d.room.memory, d.memHeld);
	}

	void DrawMemory(DDState* st, const DrawContext* dc) {
		DDState::Dive& d = st->dive;
		const MemLayout L = MemLayoutOf(st, dc->width, dc->height);
		Black(dc, 0.55f);
		Look::Pen p{ dc };
		MemCursor(st, p.mx, p.my);
		p.bodyFont = st->fontBody;
		p.headFont = st->fontHead;
		p.UseBody();
		GridPainter::Window(p, L.frame, kMemTitleH, "携帯メモリ", L.close);
		const StashGrid& m = d.room.memory;
		char line[128];
		snprintf(line, sizeof(line), "空き %d / %d マス", Grid::FreeCells(m, st->items), m.w * m.h);
		p.Text(line, L.grid.l, L.labelY, Look::kDim);
		int hot = -1, cx = 0, cy = 0;
		if (!d.memHeld.active && GridPainter::CellIn(L.grid, p.mx, p.my, cx, cy)) hot = Grid::ItemAt(m, st->items, cx, cy);
		GridPainter::GridBase(p, L.grid, m.w, m.h);
		GridPainter::Items(st, p, m, L.grid, hot);
		GridPainter::Trash(p, L.trash, d.memHeld);
		// 下の行：知らせ・掴んでいる物・カーソルの下の物・操作の案内
		const GridItem* info = d.memHeld.active ? &d.memHeld.item : (hot >= 0 ? &m.items[(size_t)hot] : nullptr);
		if (d.memMessageUntilMs >= 0 && d.memClockMs < d.memMessageUntilMs) p.Text(d.memMessage.c_str(), L.grid.l, L.infoY, Look::kAccent);
		else if (info) {
			const ItemDef* def = st->items.Find(info->id);
			snprintf(line, sizeof(line), "%s .%s　%s", def ? def->name.c_str() : info->id.c_str(), info->id.c_str(),
				GridPainter::StarsOf(info->rarity).c_str());
			p.Text(line, L.grid.l, L.infoY, Look::kInk);
		}
		else p.Text("Tab：閉じる　掴んで右クリック：回す", L.grid.l, L.infoY, Look::kDim);
		if (d.memHeld.active) {
			if (L.grid.In(p.mx, p.my)) {
				int tx = 0, ty = 0;
				GridPainter::DropCell(L.grid, p.mx, p.my, d.memHeld, tx, ty);
				GridPainter::DropPreview(st, p, m, L.grid, d.memHeld.item, tx, ty);
			}
			GridPainter::Item(st, p, d.memHeld.item, p.mx - d.memHeld.grabX, p.my - d.memHeld.grabY, 0.85f, true);
		}
		GridPainter::Scanlines(p, Look::Rc{ L.frame.l + 2, L.frame.t + kMemTitleH + 2, L.frame.r - 2, L.frame.b - 2 });
	}

	void StartExit(DDState* st) {
		DDState::Dive& d = st->dive;
		if (d.memOpen) CloseMemory(st);
		d.mode = Mode::Exiting;
		d.elapsedMs = 0;
		d.paused = false;
		d.input.Clear();
		if (d.behind) ComeFront(st);   // 戻る演出は手前で見せる
		SetCursor(st, true);
		st->host->time->SetContinuous(st->host->host, 1);
	}

	void Finish(DDState* st) {
		DDState::Dive& d = st->dive;
		DestroyFull(st);
		DestroyOver(st);
		d.mode = Mode::None;
		d.behind = false;
		SetCursor(st, true);
		st->host->time->SetContinuous(st->host->host, 0);

		// 入った亀裂は、戻ったら塞がる（演出の確認の時は消さない）
		st->hideCrack = false;
		st->game.cracks.protectedId = 0;
		if (d.hasCrack && !d.preview) {
			DDAdvanceTime(st);
			CrackSystem::Remove(st->game.cracks, d.crack.id);
			// 拾った物は携帯メモリに入っている（潜っている間の写しを書き戻す）。拾った物があればストレージの窓を開く
			st->game.memory = d.room.memory;
			DDSaveGame(st);
			if (!d.room.bag.empty()) StorageView::Open(st);
			DDLog(L"dive", L"戻った。亀裂が塞がり、拾った物は携帯メモリに入った");
		}
		else {
			DDLog(L"dive", L"戻った（演出の確認）");
		}
		CrackView::Sync(st);
	}

	// 段の進み具合に合わせて、面を出し入れする（Update から毎回呼ぶ）
	void SyncSurfaces(DDState* st) {
		DDState::Dive& d = st->dive;
		if (d.mode == Mode::Entering) {
			const auto p = Transition::EnterAt(d.timings, d.elapsedMs).phase;
			// 黒になったら、奥に遊ぶ画面を出しておく → 端末の段でオーバーレイを消す
			if (p >= Transition::Enter::Black) CreateFull(st);
			if (p >= Transition::Enter::Boot && d.fullId >= 0) DestroyOver(st);
		}
		else if (d.mode == Mode::Exiting) {
			const auto p = Transition::ExitAt(d.timings, d.elapsedMs).phase;
			// 黒の一呼吸で、手前にオーバーレイを出しておく → 黒が裂ける段で遊ぶ画面をしまう
			if (p >= Transition::Exit::Hold && d.fullId >= 0) CreateOver(st);
			if (p >= Transition::Exit::Reveal) DestroyFull(st);
		}
	}

	//--------------------------------------------------------
	// 部屋
	//--------------------------------------------------------
	DiveCommand CommandFrom(const InputState& in) {
		DiveCommand c;
		if (in.IsDown('A') || in.IsDown(VK_LEFT))  c.moveX -= 1;
		if (in.IsDown('D') || in.IsDown(VK_RIGHT)) c.moveX += 1;
		if (in.IsDown('W') || in.IsDown(VK_UP))    c.moveY -= 1;
		if (in.IsDown('S') || in.IsDown(VK_DOWN))  c.moveY += 1;
		return c;
	}

	void DrawRoom(DDState* st, const DrawContext* dc) {
		const DDState::Dive& d = st->dive;
		const BonusRoom& r = d.room;
		const int W = dc->width, H = dc->height;
		float camX = 0, camY = 0;
		BonusRoomSim::Camera(r, W, H, camX, camY);
		auto sx = [&](float x) { return (int)std::floor(x - camX); };
		auto sy = [&](float y) { return (int)std::floor(y - camY); };
		const uint32_t tick = (uint32_t)(d.room.steps / 4);   // 部屋の中のちらつき（約15コマ/秒）

		// 背景と方眼（カメラが動いているのが分かるように）
		Fill(dc, 0, 0, W, H, 0.015f, 0.02f, 0.035f, 1.0f);
		constexpr int kGrid = 80;
		for (int gx = (int)(camX / kGrid) * kGrid; gx < camX + W + kGrid; gx += kGrid)
			FillC(dc, sx((float)gx), 0, sx((float)gx) + 1, H, d.colB, 0.07f);
		for (int gy = (int)(camY / kGrid) * kGrid; gy < camY + H + kGrid; gy += kGrid)
			FillC(dc, 0, sy((float)gy), W, sy((float)gy) + 1, d.colB, 0.07f);

		// 漂うデータの欠片（位置は部屋ごとに決まっていて、色だけちらつく）
		for (int i = 0; i < 90; ++i) {
			const uint32_t k = CrackSystem::Mix(0x51u + (uint32_t)i * 7919u);
			const float x = (float)(k % (uint32_t)r.worldW);
			const float y = (float)((k >> 12) % (uint32_t)r.worldH);
			const int s = 4 + (int)((k >> 20) % 22);
			const bool lit = (CrackSystem::Mix(k + tick * 131u) % 11u) == 0;
			const float* c = ((k >> 28) & 1) ? d.colA : d.colB;
			FillC(dc, sx(x), sy(y), sx(x) + s, sy(y) + s / 2 + 2, c, lit ? 0.55f : 0.14f);
		}

		// 壁（部屋の端）
		const int l = sx(0), t = sy(0), rr = sx(r.worldW), b = sy(r.worldH);
		FillC(dc, l - 4, t - 4, rr + 4, t, d.colA, 0.8f);
		FillC(dc, l - 4, b, rr + 4, b + 4, d.colA, 0.8f);
		FillC(dc, l - 4, t, l, b, d.colA, 0.8f);
		FillC(dc, rr, t, rr + 4, b, d.colA, 0.8f);

		// 出口：脈打つ光
		{
			const float pulse = 0.6f + 0.4f * std::sin((float)d.elapsedMs / 300.0f);
			const int ex = sx(r.exitX), ey = sy(r.exitY);
			const int ew = (int)r.exitW, eh = (int)r.exitH;
			Glow(st, dc, ex + ew / 2, ey + eh / 2, ew * 4, eh * 2, 0.7f, 1.0f, 0.85f, 0.35f * pulse);
			Fill(dc, ex, ey, ex + ew, ey + eh, 0.6f, 1.0f, 0.8f, 0.18f * pulse);
			Fill(dc, ex, ey, ex + ew, ey + 2, 0.9f, 1.0f, 0.95f, 0.9f);
			Fill(dc, ex, ey + eh - 2, ex + ew, ey + eh, 0.9f, 1.0f, 0.95f, 0.9f);
			Fill(dc, ex, ey, ex + 2, ey + eh, 0.9f, 1.0f, 0.95f, 0.9f);
			Fill(dc, ex + ew - 2, ey, ex + ew, ey + eh, 0.9f, 1.0f, 0.95f, 0.9f);
			TextCenter(dc, "出口", ex + ew / 2, ey - 28, 0.9f);
		}

		// 落ちている素材：ファイルの形（角が折れた四角）に拡張子。レア度の色で、ゆっくり上下する
		for (const Pickup& p : r.pickups) {
			if (p.taken || p.item < 0 || p.item >= (int)st->items.defs.size()) continue;
			const ItemDef& def = st->items.defs[(size_t)p.item];
			float rc[3], rb[3];
			CrackView::RarityColors(st, p.rarity, rc, rb);
			const float bob = 4.0f * std::sin((float)d.elapsedMs / 400.0f + p.x * 0.01f);
			const int x = sx(p.x), y = sy(p.y + bob);
			if (x < -60 || x > W + 60 || y < -60 || y > H + 60) continue;
			Glow(st, dc, x, y, 90, 90, rc[0], rc[1], rc[2], 0.35f);
			FillC(dc, x - 12, y - 15, x + 12, y + 15, rc, 0.85f);           // 紙
			Fill(dc, x - 10, y - 13, x + 10, y + 13, 0.05f, 0.05f, 0.09f, 0.9f);
			FillC(dc, x + 4, y - 15, x + 12, y - 7, rb, 0.95f);             // 折れた角
			FillC(dc, x - 7, y - 6, x + 4, y - 5, rc, 0.7f);                // 中の行
			FillC(dc, x - 7, y - 2, x + 7, y - 1, rc, 0.5f);
			FillC(dc, x - 7, y + 2, x + 2, y + 3, rc, 0.5f);
			char ext[16];
			snprintf(ext, sizeof(ext), ".%s", def.id.c_str());
			const int tw = dc->TextWidth ? dc->TextWidth(dc->impl, ext) : 0;
			if (dc->DrawTextColor) dc->DrawTextColor(dc->impl, ext, x - tw / 2, y + 17, rc[0], rc[1], rc[2], 0.9f);
		}

		// プレイヤー：白い四角に、縁の色のずれ
		{
			const int px = sx(r.px), py = sy(r.py), hs = (int)r.half;
			Glow(st, dc, px, py, hs * 8, hs * 8, 0.85f, 0.92f, 1.0f, 0.3f);   // 光は亀裂の色に寄せない
			FillC(dc, px - hs - 2, py - hs, px + hs - 2, py + hs, d.colA, 0.8f);
			FillC(dc, px - hs + 2, py - hs, px + hs + 2, py + hs, d.colB, 0.7f);
			Fill(dc, px - hs, py - hs, px + hs, py + hs, 0.95f, 0.97f, 1.0f, 1.0f);
		}

		// 案内
		const int lh = (dc->TextHeight ? dc->TextHeight(dc->impl) : 20) + 6;
		if (dc->DrawTextColor) {
			dc->DrawTextColor(dc->impl, "ボーナス部屋（仮）", 24, 20, 1.0f, 1.0f, 1.0f, 0.9f);
			dc->DrawTextColor(dc->impl, "WASD・矢印：動く　光る出口に入ると戻る　Tab：携帯メモリ　Esc：ポーズ", 24, 20 + lh, 1.0f, 1.0f, 1.0f, 0.6f);
			if (d.preview)
				dc->DrawTextColor(dc->impl, "（演出の確認：少しすると自動で戻る）", 24, 20 + 2 * lh, 1.0f, 0.9f, 0.5f, 0.8f);
			// 拾った数（右上）と、拾った時の知らせ
			char bag[96];
			int left = 0;
			for (const Pickup& p : r.pickups) if (!p.taken) ++left;
			const int freeCells = r.catalog ? Grid::FreeCells(r.memory, *r.catalog) : 0;
			if (r.catalog) snprintf(bag, sizeof(bag), "回収 %d　残り %d　メモリ空き %d", (int)r.bag.size(), left, freeCells);
			else snprintf(bag, sizeof(bag), "回収 %d　残り %d", (int)r.bag.size(), left);
			const int bw = dc->TextWidth ? dc->TextWidth(dc->impl, bag) : 0;
			dc->DrawTextColor(dc->impl, bag, W - 24 - bw, 20, 1.0f, 1.0f, 1.0f, 0.9f);
			// 携帯メモリがいっぱいで拾えない（拾った知らせより前に出す）
			if (r.lastFullStep >= 0 && r.steps - r.lastFullStep < 60) {
				const char* full = "携帯メモリがいっぱい：拾えない";
				const int fw = dc->TextWidth ? dc->TextWidth(dc->impl, full) : 0;
				dc->DrawTextColor(dc->impl, full, W - 24 - fw, 20 + lh * 2, 1.0f, 0.4f, 0.45f, 1.0f);
			}
			const long since = r.steps - r.lastPickStep;
			if (r.lastPickStep >= 0 && since < 90 && !r.bag.empty()) {
				const BagItem last = r.bag.back();
				if (last.item >= 0 && last.item < (int)st->items.defs.size()) {
					const ItemDef& def = st->items.defs[(size_t)last.item];
					std::string stars;
					for (int i = 0; i < last.rarity; ++i) stars += "★";
					char msg[128];
					snprintf(msg, sizeof(msg), "＋ %s（.%s）%s", def.name.c_str(), def.id.c_str(), stars.c_str());
					float rc[3], rb[3];
					CrackView::RarityColors(st, last.rarity, rc, rb);
					const int mw = dc->TextWidth ? dc->TextWidth(dc->impl, msg) : 0;
					const float a = since < 60 ? 1.0f : 1.0f - (since - 60) / 30.0f;
					dc->DrawTextColor(dc->impl, msg, W - 24 - mw, 20 + lh, rc[0], rc[1], rc[2], a);
				}
			}
		}

		if (d.memOpen) DrawMemory(st, dc);

		if (d.paused) {
			Black(dc, 0.6f);
			TextCenter(dc, "ポーズ中", W / 2, H / 2 - lh, 1.0f);
			TextCenter(dc, d.behind ? "この画面をクリックで戻る" : "クリックか Esc で再開", W / 2, H / 2 + 4, 0.75f);
		}
	}

	//--------------------------------------------------------
	// 入る演出
	//--------------------------------------------------------
	// 画面を横切る乱れの帯
	void Bands(DDState* st, const DrawContext* dc, uint32_t frame, int count, float strength) {
		const DDState::Dive& d = st->dive;
		const int W = dc->width, H = dc->height;
		for (int i = 0; i < count; ++i) {
			const uint32_t k = CrackSystem::Mix(0xB4u + (uint32_t)i * 977u + frame * 131u);
			const int y = (int)(k % (uint32_t)(H > 0 ? H : 1));
			const int bh = 3 + (int)((k >> 8) % 36);
			const int off = (int)((k >> 16) % 240) - 120;
			const float a = (0.45f + (float)((k >> 24) % 45) / 100.0f) * strength;
			switch ((k >> 28) % 4) {
			case 0:  FillC(dc, off, y, W + off, y + bh, d.colA, a); break;
			case 1:  FillC(dc, off, y, W + off, y + bh, d.colB, a); break;
			case 2:  Fill(dc, off, y, W + off, y + bh, 0.0f, 0.0f, 0.0f, a); break;
			default: Fill(dc, off, y, W + off, y + bh, 1.0f, 1.0f, 1.0f, a * 0.6f); break;
			}
			// 色のずれ：帯の上下に縁の色の細い線
			FillC(dc, off - 6, y - 2, W + off - 6, y, d.colA, a * 0.8f);
			FillC(dc, off + 6, y + bh, W + off + 6, y + bh + 2, d.colB, a * 0.8f);
		}
		for (int y = 0; y < H; y += 3) Fill(dc, 0, y, W, y + 1, 1.0f, 1.0f, 1.0f, 0.06f * strength);
	}

	// 裂け目の広がり（e：0 = ふだんの亀裂 / 1 = 画面を覆う）
	void TearAt(DDState* st, const DrawContext* dc, float e, uint32_t tick, float alpha) {
		const DDState::Dive& d = st->dive;
		const int W = dc->width, H = dc->height;
		const float cx0 = (d.crackRect.left + d.crackRect.right) * 0.5f;
		const float cy0 = (d.crackRect.top + d.crackRect.bottom) * 0.5f;
		// 画面の端・四隅まで必ず覆う大きさ（いちばん細い亀裂・横のずれの分も見込む）
		const float pct = d.timings.tearWidenPct / 100.0f;
		const float widenMax = (std::max)(2.0f, (W * 0.5f + 240.0f) / 7.0f * pct);
		const float tallMax = (std::max)(1.5f, (H + 240.0f) / 76.0f * pct);

		CrackView::CrackFx fx;
		fx.tick = tick;
		fx.alpha = alpha;
		fx.widen = Lerp(d.startWiden, widenMax, e);
		fx.tall = Lerp(d.startTall, tallMax, std::sqrt(e));    // 縦は先に伸び、横は後から一気に開く
		fx.square = Smooth((e - 0.5f) / 0.5f);                 // 開き切る前に上下も太くして、四隅を残さない
		fx.slice = 1.0f + 7.0f * e;
		fx.split = 3 + (int)(14.0f * e);
		fx.glow = Lerp(d.startGlow, 3.0f, e);
		fx.forceGlitch = (tick % 2u) == 0;
		fx.extraNoise = (int)(25.0f * e);
		CrackView::Paint(st, d.crack, dc, (int)Lerp(cx0, W * 0.5f, e), (int)Lerp(cy0, H * 0.5f, e), fx);
	}

	// 裂け目の奥へ吸い込まれる：真ん中から手前へ、データの筋が速くなりながら流れてくる。
	// 奥の光がだんだん強くなり、最後に白く飛ぶ（t：0〜1）
	void Rush(DDState* st, const DrawContext* dc, float t, float ms) {
		const DDState::Dive& d = st->dive;
		const int W = dc->width, H = dc->height;
		const float cx = W * 0.5f, cy = H * 0.5f;
		const float maxR = std::sqrt(cx * cx + cy * cy);
		Fill(dc, 0, 0, W, H, 0.01f, 0.005f, 0.03f, 1.0f);   // 裂け目の中（ほぼ黒）

		// 奥の光：だんだん大きく、強く
		const float g = 0.2f + 0.8f * t * t;
		Glow(st, dc, (int)cx, (int)cy, (int)(W * 0.3f * (0.5f + g)), (int)(H * 0.5f * (0.5f + g)), d.colA[0], d.colA[1], d.colA[2], 0.5f * g);
		Glow(st, dc, (int)cx, (int)cy, (int)(W * 0.12f * (0.5f + g)), (int)(H * 0.2f * (0.5f + g)), 1.0f, 1.0f, 1.0f, 0.5f * g);

		// データの筋：遠く（真ん中）から近く（外）へ。速さは時間とともに上がる
		// 最初はゆっくり漂い、だんだん速くなる。経過時間に速さを掛けると途中で巻き戻るので、
		// 進んだ量（速さの積分）で決める
		const float sec = ms / 1000.0f;
		const float travel = 0.25f * sec + 1.4f * sec * t * t;
		for (int i = 0; i < 160; ++i) {
			const uint32_t k = CrackSystem::Mix(0xD1u + (uint32_t)i * 2654435761u);
			const float ang = (float)(k % 6283u) / 1000.0f;
			const float z = std::fmod((float)((k >> 13) % 1000u) / 1000.0f + travel * (0.7f + (float)((k >> 23) % 60u) / 100.0f), 1.0f);
			const float r = z * z * maxR;                  // 近づくほど速く外へ
			const float len = 6.0f + 120.0f * z * z * (0.3f + t);
			const float dx = std::cos(ang), dy = std::sin(ang);
			const float* c = (i % 3 == 0) ? d.colA : d.colB;
			const bool white = (i % 7 == 0);
			const int sz = 1 + (int)(z * 3.0f);
			const float a = (0.25f + 0.75f * z) * (white ? 0.9f : 0.75f);
			// 筋を点の並びで描く（四角しか描けないので、斜めは点で）
			const int dots = 3 + (int)(z * 6.0f);
			for (int j = 0; j < dots; ++j) {
				const float rr = r - len * j / dots;
				if (rr < 0) break;
				const int x = (int)(cx + dx * rr), y = (int)(cy + dy * rr);
				const float fade = 1.0f - (float)j / dots;
				if (white) Fill(dc, x, y, x + sz, y + sz, 1.0f, 1.0f, 1.0f, a * fade);
				else FillC(dc, x, y, x + sz, y + sz, c, a * fade);
			}
		}

		// 流れていく文字の欠片（壊れたデータ）
		if (dc->DrawTextColor) {
			const uint32_t frame = (uint32_t)(ms / 90.0f);
			char buf[24];
			for (int i = 0; i < 10; ++i) {
				const uint32_t k = CrackSystem::Mix(0x7Eu + (uint32_t)i * 97u + frame * 131u);
				const int x = (int)(k % (uint32_t)W), y = (int)((k >> 11) % (uint32_t)H);
				snprintf(buf, sizeof(buf), "%04X %04X", (unsigned)(k >> 16) & 0xFFFFu, (unsigned)(k & 0xFFFFu));
				const float* c = (k >> 31) ? d.colA : d.colB;
				dc->DrawTextColor(dc->impl, buf, x, y, c[0], c[1], c[2], 0.25f + 0.35f * t);
			}
		}

		// たまに一瞬の乱れの帯
		if ((CrackSystem::Mix((uint32_t)(ms / 40.0f) * 31u) % 5u) == 0)
			Bands(st, dc, (uint32_t)(ms / 40.0f), 3, 0.6f);

		// 終わり際に白く飛ぶ
		if (t > 0.8f) Fill(dc, 0, 0, W, H, 1.0f, 1.0f, 1.0f, Smooth((t - 0.8f) / 0.2f) * 0.85f);
	}

	// UTF-8 の先頭から n 文字分のバイト数（打ち込み途中の文字を、文字の切れ目で切るため）
	size_t Utf8Prefix(const char* s, int n) {
		size_t i = 0;
		int chars = 0;
		while (s[i] && chars < n) {
			const unsigned char c = (unsigned char)s[i];
			i += (c < 0x80) ? 1 : (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : 4;
			++chars;
		}
		return i;
	}

	// 回収屋の端末が立ち上がる：黒の上に文字が打ち込まれ、接続の棒が伸びる。
	// 「潜行を開始」が出たら少し待ち、最後に文字が乱れて消え、テレビの電源が入る段へ渡す（t：0〜1）。
	// 文字の出る時刻は ms で決める（段を長くしても打ち込みの速さは変わらず、最後の待ちが伸びる）
	void Boot(DDState* st, const DrawContext* dc, float t) {
		const DDState::Dive& d = st->dive;
		const int W = dc->width, H = dc->height;
		Black(dc, 1.0f);
		if (!dc->DrawTextColor) return;
		const Look::FontScope font(dc, st->fontHead);   // 回収屋の端末が立ち上がる所なので、端末の文字で
		const float len = (float)(std::max)(1, d.timings.bootMs);
		const float ms = t * len;
		const int lh = (dc->TextHeight ? dc->TextHeight(dc->impl) : 20) + 10;
		const uint32_t frame = (uint32_t)(d.elapsedMs / kFastFrameMs);
		constexpr float kTypeMs = 180.0f;            // 1行を打ち終わるまで
		constexpr float kBarFrom = 600.0f, kBarMs = 340.0f;   // 接続の棒が伸びる時刻と長さ

		char crackLine[96], depthLine[96];
		if (d.hasCrack) snprintf(crackLine, sizeof(crackLine), "> 亀裂 %s に接続 ............ OK", CrackView::Code(st, d.crack).c_str());
		else            snprintf(crackLine, sizeof(crackLine), "> 亀裂 #TEST に接続 ............ OK");
		snprintf(depthLine, sizeof(depthLine), "> 推定深度 %s　回収領域を展開",
			d.hasCrack ? CrackView::DepthName(st, d.crack) : "不明");
		struct Line { const char* text; float atMs; bool accent; };
		const Line lines[] = {
			{ "DATA DIVER // 回収端末", 0.0f,   true },
			{ crackLine,                145.0f, false },
			{ depthLine,                360.0f, false },
			{ "> 接続",                 575.0f, false },
			{ "> 潜行を開始",           960.0f, true },
		};
		const int x0 = W / 2 - 300, y0 = H / 2 - 3 * lh;
		const float fade = ms > len - 120.0f ? (len - ms) / 120.0f : 1.0f;   // 終わり際に消える
		int y = y0;
		for (const Line& ln : lines) {
			if (ms < ln.atMs) break;
			const int typed = (int)((ms - ln.atMs) / kTypeMs * 40.0f);
			const size_t n = Utf8Prefix(ln.text, typed);
			char buf[128];
			const size_t m = (std::min)(n, sizeof(buf) - 1);
			memcpy(buf, ln.text, m);
			buf[m] = '\0';
			// たまに行が横に跳ねる（乱れ）
			const uint32_t k = CrackSystem::Mix((uint32_t)y * 31u + frame * 7u);
			const int jx = (k % 17u == 0) ? (int)(k % 13u) - 6 : 0;
			const float* c = ln.accent ? d.colA : nullptr;
			if (c) dc->DrawTextColor(dc->impl, buf, x0 + jx, y, c[0], c[1], c[2], 0.95f * fade);
			else   dc->DrawTextColor(dc->impl, buf, x0 + jx, y, 0.85f, 0.92f, 1.0f, 0.85f * fade);
			// 打ち込み中の行の後ろに、点滅するカーソル
			if (ln.text[n] != '\0' || (frame / 6u) % 2u == 0) {
				const int cw = dc->TextWidth ? dc->TextWidth(dc->impl, buf) : 0;
				Fill(dc, x0 + jx + cw + 4, y + 2, x0 + jx + cw + 14, y + lh - 8, 0.85f, 0.92f, 1.0f, 0.8f * fade);
			}
			y += lh;
		}
		// 接続の棒（「> 接続」の行の右）。目盛りは細かく
		if (ms >= kBarFrom) {
			const float p = Smooth((ms - kBarFrom) / kBarMs);
			const int bx = x0 + 110, by = y0 + 3 * lh + 4, bw = 420, bh = lh - 14;
			FillC(dc, bx - 2, by - 2, bx + bw + 2, by, d.colB, 0.6f * fade);
			FillC(dc, bx - 2, by + bh, bx + bw + 2, by + bh + 2, d.colB, 0.6f * fade);
			// 目盛りの色は、左の縁の色から右の縁の色へ滑らかに移す（2色を交互に並べない）。
			// 伸びている先の1目盛りだけ白く光らせ、伸びているのが分かるようにする
			constexpr int kCells = 24;
			const int filled = (int)(kCells * p);
			for (int i = 0; i < filled; ++i) {
				const int cx0 = bx + i * bw / kCells, cx1 = bx + (i + 1) * bw / kCells;
				const float u = (float)i / (kCells - 1);
				const float k = 0.75f + 0.25f * u;   // 先へ行くほど少し明るく
				const float c[3] = { Lerp(d.colA[0], d.colB[0], u) * k, Lerp(d.colA[1], d.colB[1], u) * k, Lerp(d.colA[2], d.colB[2], u) * k };
				FillC(dc, cx0 + 1, by + 2, cx1 - 1, by + bh - 2, c, 0.9f * fade);
				if (i == filled - 1 && p < 1.0f) Fill(dc, cx0 + 1, by + 2, cx1 - 1, by + bh - 2, 1.0f, 1.0f, 1.0f, 0.7f * fade);
			}
			// 満ちたら、棒全体に光が一度走る
			if (p >= 1.0f) {
				const float since = ms - (kBarFrom + kBarMs);
				if (since < 300.0f) {
					const int sx = bx + (int)(bw * since / 300.0f);
					Glow(st, dc, sx, by + bh / 2, 80, bh * 3, 1.0f, 1.0f, 1.0f, 0.5f * fade);
				}
			}
			char pct[16];
			snprintf(pct, sizeof(pct), "%3d%%", (int)(p * 100.0f + 0.5f));
			dc->DrawTextColor(dc->impl, pct, bx + bw + 16, y0 + 3 * lh, 1.0f, 1.0f, 1.0f, 0.9f * fade);
		}
		// 走査線と、たまの乱れ。終わり際は乱れが増える
		for (int yy = 0; yy < H; yy += 3) Fill(dc, 0, yy, W, yy + 1, 1.0f, 1.0f, 1.0f, 0.035f);
		const float glitch = ms > len - 180.0f ? (ms - (len - 180.0f)) / 180.0f : 0.0f;
		if (glitch > 0.0f || (CrackSystem::Mix(frame * 131u) % 9u) == 0)
			Bands(st, dc, frame, 2 + (int)(10.0f * glitch), 0.4f + 0.6f * glitch);
	}

	void DrawEnter(DDState* st, const DrawContext* dc) {
		DDState::Dive& d = st->dive;
		const int W = dc->width, H = dc->height;
		const auto at = Transition::EnterAt(d.timings, d.elapsedMs);
		const uint32_t tick = (uint32_t)(d.elapsedMs / kFastFrameMs) + 7u;
		const float t = at.t;

		switch (at.phase) {
		case Transition::Enter::Twitch: {
			// びくっとする（2回）：コマが止まったように大きくずれ、色のずれが開く。間は一瞬静まる。
			// 2回目の方が強い（裂ける前の溜め）
			const bool first = t < 0.35f, calm = t >= 0.35f && t < 0.62f;
			const float u = first ? t / 0.35f : (calm ? 0.0f : (t - 0.62f) / 0.38f);
			const float power = first ? 1.0f : 1.6f;
			CrackView::CrackFx fx;
			fx.tick = calm ? 0u : (uint32_t)(d.elapsedMs / 60.0);   // 遅いコマ（止まって見える）
			fx.forceGlitch = !calm;
			fx.split = calm ? 1 : 4 + (int)(6.0f * power * std::sin(3.14159f * u));
			fx.slice = calm ? 0.0f : 1.6f * power;
			fx.widen = d.startWiden * (calm ? 0.92f : 1.0f + 0.08f * power * std::sin(3.14159f * u));
			fx.tall = d.startTall;
			fx.glow = calm ? 0.6f : (std::max)(1.6f, d.startGlow) * power;
			fx.extraNoise = calm ? 0 : (int)(4 * power);
			const int cx = (d.crackRect.left + d.crackRect.right) / 2;
			const int cy = (d.crackRect.top + d.crackRect.bottom) / 2;
			CrackView::Paint(st, d.crack, dc, cx, cy, fx);
			break;
		}
		case Transition::Enter::Tear: {
			// 裂けて広がる。少し前の大きさを残像として薄く引きずる
			const float e = t * t;
			const float e1 = (std::max)(0.0f, t - 0.15f), e2 = (std::max)(0.0f, t - 0.30f);
			TearAt(st, dc, e2 * e2, tick - 2u, 0.18f);
			TearAt(st, dc, e1 * e1, tick - 1u, 0.32f);
			TearAt(st, dc, e, tick, 1.0f);
			break;
		}
		case Transition::Enter::Rush:
			Rush(st, dc, t, (float)d.elapsedMs);
			break;
		case Transition::Enter::Bands:
			// 画面を横切る乱れ。後ろでは黒が満ちていく
			Rush(st, dc, 1.0f, (float)d.elapsedMs);
			Black(dc, 0.35f + 0.6f * t);
			Bands(st, dc, tick, d.timings.bandCount, 1.0f);
			break;
		case Transition::Enter::Black:
			Black(dc, 1.0f);
			break;
		case Transition::Enter::Boot:
			Boot(st, dc, t);
			break;
		case Transition::Enter::CrtOn:
		case Transition::Enter::Done: {
			// 古いテレビの電源を入れる：真ん中に横線が伸び → 上下に開いて映る
			// 横線が伸びる（0〜0.25）→ 伸び切ったまま少し光って待つ（〜0.6）→ 縦に開く（〜1）
			DrawRoom(st, dc);
			if (t < 0.6f) {
				const float u = Smooth(t / 0.25f);
				const float hold = t < 0.25f ? 0.0f : (t - 0.25f) / 0.35f;
				const float hum = 0.85f + 0.15f * std::sin((float)d.elapsedMs / 45.0f);   // 待っている間、細かく明滅する
				Black(dc, 1.0f);
				const int lw = (int)(W * u);
				const int th = 1 + (int)(hold * 1.5f);   // 待つ間に少しだけ太る（開く前の溜め）
				Fill(dc, W / 2 - lw / 2, H / 2 - th, W / 2 + lw / 2, H / 2 + th, 1.0f, 1.0f, 1.0f, t < 0.25f ? 1.0f : hum);
				Glow(st, dc, W / 2, H / 2, lw + 40, 70 + (int)(40.0f * hold), 1.0f, 1.0f, 1.0f, 0.6f * (t < 0.25f ? 1.0f : hum));
			}
			else {
				const float u = 1.0f - std::pow(1.0f - (t - 0.6f) / 0.4f, 3.0f);
				const int open = (std::max)(2, (int)(H * u));
				const int top = H / 2 - open / 2, bot = top + open;
				Fill(dc, 0, 0, W, top, 0.0f, 0.0f, 0.0f, 1.0f);
				Fill(dc, 0, bot, W, H, 0.0f, 0.0f, 0.0f, 1.0f);
				Fill(dc, 0, top, W, bot, 1.0f, 1.0f, 1.0f, 0.7f * (1.0f - u));   // 映り始めは白っぽい
				Fill(dc, 0, top, W, top + 2, 1.0f, 1.0f, 1.0f, 1.0f - u);
				Fill(dc, 0, bot - 2, W, bot, 1.0f, 1.0f, 1.0f, 1.0f - u);
			}
			break;
		}
		}
	}

	//--------------------------------------------------------
	// 戻る演出：古いテレビの電源を切る
	//--------------------------------------------------------
	// 黒が真ん中から縦に裂けて、デスクトップが見えてくる（入る時の裂け目の逆。t：0〜1）
	void Reveal(DDState* st, const DrawContext* dc, float t) {
		const DDState::Dive& d = st->dive;
		const int W = dc->width, H = dc->height;
		const float e = Smooth(t);
		constexpr int kBands = 28;
		const int bandH = (H + kBands - 1) / kBands;
		const uint32_t frame = (uint32_t)(d.elapsedMs / kFastFrameMs);
		for (int i = 0; i < kBands; ++i) {
			const int y0 = i * bandH, y1 = (std::min)(H, y0 + bandH);
			const float v = (i + 0.5f) / kBands;
			const float taper = std::pow(std::sin(3.14159f * v), 0.6f);
			const uint32_t k = CrackSystem::Mix(0x3Cu + (uint32_t)i * 53u);
			const uint32_t kk = CrackSystem::Mix(k + frame * 17u);
			// 開き始めは割れ目の形、開き切る頃には上下まで同じ幅に
			const float shape = Lerp(taper, 1.0f, e * e);
			const int jag = (int)((k % 21u) - 10) + (int)((kk % 7u) - 3);   // 段ごとのガタつき
			const int half = (int)((W * 0.5f + 60.0f) * e * shape) + (e > 0.02f ? jag : 0);
			const int mid = W / 2 + (int)((k >> 8) % 13u) - 6;
			const int l = mid - (std::max)(0, half), r = mid + (std::max)(0, half);
			Fill(dc, 0, y0, l, y1, 0.0f, 0.0f, 0.0f, 1.0f);
			Fill(dc, r, y0, W, y1, 0.0f, 0.0f, 0.0f, 1.0f);
			if (half > 0) {
				FillC(dc, l - 3, y0, l, y1, d.colA, 0.85f * (1.0f - e));
				FillC(dc, r, y0, r + 3, y1, d.colB, 0.75f * (1.0f - e));
			}
		}
		// 開いた裂け目の周りに光
		Glow(st, dc, W / 2, H / 2, (int)(W * (0.2f + e)), H, d.colA[0], d.colA[1], d.colA[2], 0.35f * (1.0f - e));
		Bands(st, dc, frame, d.timings.bandCount / 3, (1.0f - e) * 0.5f);
	}

	// 回収を終えて、接続が乱れ始める：部屋の上に「回収完了」、周りから暗くなり、乱れが増えていく
	void Eject(DDState* st, const DrawContext* dc, float t) {
		const DDState::Dive& d = st->dive;
		const int W = dc->width, H = dc->height;
		DrawRoom(st, dc);
		// 周りから暗く（四辺に濃い黒の帯を重ねる）
		const int edge = (int)(H * 0.35f * Smooth(t));
		for (int i = 0; i < 6; ++i) {
			const int w = edge * (6 - i) / 6;
			const float a = 0.12f * Smooth(t);
			Fill(dc, 0, 0, W, w, 0.0f, 0.0f, 0.0f, a);
			Fill(dc, 0, H - w, W, H, 0.0f, 0.0f, 0.0f, a);
			Fill(dc, 0, 0, w * W / H, H, 0.0f, 0.0f, 0.0f, a);
			Fill(dc, W - w * W / H, 0, W, H, 0.0f, 0.0f, 0.0f, a);
		}
		// 真ん中の帯に文字（端末からの回収の報告なので、端末の文字で。上の部屋の表示は基盤の文字のまま）
		const Look::FontScope font(dc, st->fontHead);
		const int lh = (dc->TextHeight ? dc->TextHeight(dc->impl) : 20) + 6;
		const float in = Smooth(t / 0.25f);
		const int bandH = (int)(lh * 3 * in);
		Fill(dc, 0, H / 2 - bandH / 2, W, H / 2 + bandH / 2, 0.0f, 0.0f, 0.0f, 0.75f);
		FillC(dc, 0, H / 2 - bandH / 2, W, H / 2 - bandH / 2 + 2, d.colA, 0.8f * in);
		FillC(dc, 0, H / 2 + bandH / 2 - 2, W, H / 2 + bandH / 2, d.colB, 0.8f * in);
		if (in > 0.6f) {
			char head[64];
			if (d.preview) snprintf(head, sizeof(head), "演出の確認");
			else snprintf(head, sizeof(head), "回収完了　素材 %d 個", (int)d.room.bag.size());
			TextCenter(dc, head, W / 2, H / 2 - lh + 2, 1.0f);
			const uint32_t frame = (uint32_t)(d.elapsedMs / kFastFrameMs);
			const bool blink = (frame / 5u) % 2u == 0;
			TextCenter(dc, "接続を切断します", W / 2, H / 2 + 4, blink ? 0.8f : 0.45f);
		}
		// 乱れの帯が増えていく
		const uint32_t frame = (uint32_t)(d.elapsedMs / kFastFrameMs);
		Bands(st, dc, frame, (int)(d.timings.bandCount * t), 0.3f + 0.7f * t);
	}

	// 入った亀裂が、元の場所で閉じて消える（デスクトップの上。t：0〜1）
	void Seal(DDState* st, const DrawContext* dc, float t) {
		const DDState::Dive& d = st->dive;
		const int cx = (d.crackRect.left + d.crackRect.right) / 2;
		const int cy = (d.crackRect.top + d.crackRect.bottom) / 2;
		const float close = Smooth(t / 0.8f);   // 0.8 までに閉じ切る
		if (t < 0.8f) {
			CrackView::CrackFx fx;
			fx.tick = (uint32_t)(d.elapsedMs / kFastFrameMs);
			fx.widen = Lerp(1.3f, 0.05f, close);
			fx.tall = Lerp(1.15f, 0.7f, close);
			fx.glow = Lerp(2.0f, 0.5f, close);
			fx.alpha = 1.0f - 0.4f * close;
			fx.forceGlitch = (fx.tick % 3u) == 0;
			fx.split = 2 + (int)(5.0f * (1.0f - close));
			CrackView::Paint(st, d.crack, dc, cx, cy, fx);
		}
		// 閉じた瞬間に、細い光の線が縦に走って消える
		const float flash = t < 0.7f ? 0.0f : (t < 0.8f ? (t - 0.7f) / 0.1f : 1.0f - (t - 0.8f) / 0.2f);
		if (flash > 0.0f) {
			const int h = 60 + (int)(60.0f * flash);
			Fill(dc, cx - 1, cy - h, cx + 1, cy + h, 1.0f, 1.0f, 1.0f, flash);
			Glow(st, dc, cx, cy, 60, h * 3, d.colA[0], d.colA[1], d.colA[2], 0.6f * flash);
		}
	}

	void DrawExit(DDState* st, const DrawContext* dc) {
		DDState::Dive& d = st->dive;
		const int W = dc->width, H = dc->height;
		const auto at = Transition::ExitAt(d.timings, d.elapsedMs);
		const float t = at.t;

		if (at.phase == Transition::Exit::Eject) {
			Eject(st, dc, t);
		}
		else if (at.phase == Transition::Exit::CrtOff) {
			if (t < 0.55f) {
				// 縦に潰れて横線になる。潰れるほど白く光る
				const float u = Smooth(t / 0.55f);
				const int open = (std::max)(2, (int)(H * (1.0f - u)));
				const int top = H / 2 - open / 2, bot = top + open;
				DrawRoom(st, dc);
				Fill(dc, 0, 0, W, top, 0.0f, 0.0f, 0.0f, 1.0f);
				Fill(dc, 0, bot, W, H, 0.0f, 0.0f, 0.0f, 1.0f);
				Fill(dc, 0, top, W, bot, 1.0f, 1.0f, 1.0f, 0.85f * u);
			}
			else if (t < 0.85f) {
				// 横線が真ん中の点へ縮む
				const float u = Smooth((t - 0.55f) / 0.3f);
				const int lw = (std::max)(4, (int)(W * (1.0f - u)));
				Black(dc, 1.0f);
				Fill(dc, W / 2 - lw / 2, H / 2 - 1, W / 2 + lw / 2, H / 2 + 1, 1.0f, 1.0f, 1.0f, 1.0f);
				Glow(st, dc, W / 2, H / 2, lw + 40, 60, 1.0f, 1.0f, 1.0f, 0.6f);
			}
			else {
				// 点が消える
				const float u = (t - 0.85f) / 0.15f;
				Black(dc, 1.0f);
				Fill(dc, W / 2 - 2, H / 2 - 2, W / 2 + 2, H / 2 + 2, 1.0f, 1.0f, 1.0f, 1.0f - u);
				Glow(st, dc, W / 2, H / 2, 48, 48, 1.0f, 1.0f, 1.0f, 0.6f * (1.0f - u));
			}
		}
		else if (at.phase == Transition::Exit::Hold) {
			Black(dc, 1.0f);
		}
		else if (at.phase == Transition::Exit::Reveal) {
			Reveal(st, dc, t);
		}
		else if (at.phase == Transition::Exit::Seal) {
			Seal(st, dc, t);
		}
	}
}

//------------------------------------------------------------

bool DiveView::IsActive(const DDState* st) { return st->dive.mode != Mode::None; }

void DiveView::LoadTimings(DDState* st) {
	st->dive.timings = TransitionTimings{};
	std::string text;
	if (!st->dir.empty() && SaveFile::ReadAll(st->dir + L"\\transition.json", text))
		st->dive.timings = Transition::Decode(text);
}

//------------------------------------------------------------
// オーバーレイに出す操作の窓の一覧。潜る時は、ここに並べた窓を閉じる。
//   デスクトップ層の物（亀裂・ウィジェット・お店）は全画面の後ろに隠れるので、ここには入れない。
//   オーバーレイに窓を足したら、ここに1行足す。潜っている間も出しておく窓なら keepWhileDiving を true に。
//   窓ごとに閉じ忘れを防ぐのではなく、潜る時の扱いをこの1か所で決める。
//------------------------------------------------------------
namespace {
	struct OverlayWindow {
		const char* name;
		bool (*isOpen)(const DDState*);
		void (*close)(DDState*);
		bool keepWhileDiving;
	};
	const OverlayWindow kOverlayWindows[] = {
		{ "端末",       &Terminal::IsOpen,    &Terminal::Close,    false },
		{ "ストレージ", &StorageView::IsOpen, &StorageView::Close, false },
		{ "補充",       &RestockView::IsOpen, &RestockView::Close, false },
		{ "亀裂の小窓", &CrackCard::IsOpen,   &CrackCard::Hide,    false },
	};

	void CloseOverlayWindows(DDState* st) {
		for (const OverlayWindow& w : kOverlayWindows)
			if (!w.keepWhileDiving && w.isOpen(st)) w.close(st);
	}
}

void DiveView::Begin(DDState* st, const Crack* crack, bool preview) {
	DDState::Dive& d = st->dive;
	if (d.mode != Mode::None) return;
	const HostApi* h = st->host;
	int sw = 1920, sh = 1080;
	if (h->surface->GetScreenSize) h->surface->GetScreenSize(h->host, &sw, &sh);

	d.preview = preview;
	d.hasCrack = (crack != nullptr);
	d.startWiden = d.startTall = d.startGlow = 1.0f;
	if (crack) {
		d.crack = *crack;
		// 選んで広がっていた亀裂は、その大きさから裂け始める
		if (CrackView::IsSelected(st, crack->id)) {
			CrackView::CrackFx f;
			CrackView::SelectedFx(st, f);
			d.startWiden = f.widen;
			d.startTall = f.tall;
			d.startGlow = f.glow;
		}
		CrackView::Deselect(st);
		if (CrackSystem::IsReserved(st->game.cracks, crack->id))
			d.crackRect = RECT{ sw / 2 - 60, sh / 2 - 80, sw / 2 + 60, sh / 2 + 80 };   // 取り置きの亀裂は画面の真ん中から
		else
			CrackView::ScreenRect(st, d.crack, d.crackRect);
	}
	else {
		// 確認用の仮の亀裂：画面の真ん中に、いちばん深い見た目で
		d.crack = Crack{};
		d.crack.active = true;
		d.crack.id = kPreviewCrackId;
		d.crack.depth = st->crackRules.depthMax;
		d.crackRect = RECT{ sw / 2 - 60, sh / 2 - 80, sw / 2 + 60, sh / 2 + 80 };
	}
	CrackView::LookColors(st, d.crack, d.colA, d.colB);
	CloseOverlayWindows(st);   // 潜っている間に見せる物は別（設計メモ 1章）。閉じておく
	st->prepCrackId = 0;

	// 入る亀裂はデスクトップから外し、演出の側で同じ場所に描く（二重に見えないように）
	st->hideCrack = d.hasCrack;
	st->hiddenCrackId = d.crack.id;
	st->game.cracks.protectedId = d.hasCrack ? d.crack.id : 0;   // 潜っている間、時間の入れ替わりで消さない
	CrackView::Sync(st);

	// 演出はオーバーレイから始める（デスクトップの上で亀裂が裂ける）。遊ぶ画面は黒になってから出す
	d.surfId = -1;
	d.fullId = -1;
	d.useFull = true;
	CreateOver(st);
	// クリック（キー）の直後のうちに前面を取る。この後で遊ぶ画面へ前面を移せるのも、これがあるから。
	// 断られたら部屋に入った時にポーズで待つ
	if (h->input->TakeKeyboardFocus) h->input->TakeKeyboardFocus(h->host, d.surfId);

	d.room = BonusRoom{};
	d.room.memory = st->game.memory;   // 携帯メモリの写しを持って潜る（戻るまでセーブには書かない）
	d.room.catalog = &st->items;
	d.memOpen = false;
	d.memHeld.active = false;
	{
		const uint32_t seed = CrackSystem::Mix(st->game.cracks.seed ^ (d.crack.id * 2654435761u) ^ 0xA5u);
		const int tier = Loot::TierOf(d.crack.depth, st->crackRules.depthMin, st->crackRules.depthMax);
		d.room.pickups = Loot::Generate(d.room, st->items, seed, tier);
	}
	d.stepAccMs = 0;
	d.input.Clear();
	d.paused = false;
	d.focused = true;
	d.behind = false;
	d.elapsedMs = 0;
	d.mode = Mode::Entering;
	h->time->SetContinuous(h->host, 1);
	DDLog(L"dive", preview ? L"入る（演出の確認）" : L"亀裂に入る");
}

void DiveView::Update(DDState* st, double deltaMs) {
	DDState::Dive& d = st->dive;
	const double dt = (std::min)((std::max)(deltaMs, 0.0), kMaxDeltaMs);

	switch (d.mode) {
	case Mode::None:
		return;

	case Mode::Entering:
		d.elapsedMs += dt;
		SyncSurfaces(st);
		if (Transition::EnterAt(d.timings, d.elapsedMs).phase == Transition::Enter::Done) {
			d.mode = Mode::Room;
			d.elapsedMs = 0;
			if (d.fullId < 0 && st->host->input->IsKeyboardFocused && !st->host->input->IsKeyboardFocused(st->host->host)) Pause(st, true);
			UpdateCursor(st);
		}
		return;

	case Mode::Room: {
		const bool focused = !st->host->input->IsKeyboardFocused || st->host->input->IsKeyboardFocused(st->host->host);
		d.focused = focused;
		if (!focused) {
			if (d.fullId < 0 && !d.paused) Pause(st, true);   // オーバーレイ1枚の時は、止めて後ろへ下がる
			d.input.Clear();   // 疑似フルスクリーンは止めない（他のアプリを見ながら動き続ける）。キーは受けない
		}
		if (d.paused) return;
		UpdateCursor(st);
		if (d.memOpen) {
			// 携帯メモリを開いている間は部屋の時間を止める。窓の外で離した時に備えて、ボタンの状態も見る
			d.memClockMs += dt;
			if (d.memHeld.active && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) MemMouseUp(st);
			return;
		}

		d.elapsedMs += dt;
		d.stepAccMs += dt;
		const double stepMs = BonusRoom::kStepSec * 1000.0;
		int n = 0;
		while (d.stepAccMs >= stepMs && n < kMaxStepsPerUpdate) {
			BonusRoomSim::Step(d.room, CommandFrom(d.input));
			d.stepAccMs -= stepMs;
			++n;
		}
		if (n == kMaxStepsPerUpdate) d.stepAccMs = 0;   // 追いつけない分は捨てる（巻き戻しで暴れないように）
		d.input.Update(dt);

		if (d.room.reachedExit || (d.preview && d.elapsedMs >= d.timings.previewHoldMs)) StartExit(st);
		return;
	}

	case Mode::Exiting:
		d.elapsedMs += dt;
		SyncSurfaces(st);
		if (Transition::ExitAt(d.timings, d.elapsedMs).phase == Transition::Exit::Done) Finish(st);
		return;
	}
}

void DiveView::Draw(DDState* st, const DrawContext* dc) {
	switch (st->dive.mode) {
	case Mode::Entering: DrawEnter(st, dc); break;
	case Mode::Room:     DrawRoom(st, dc); break;
	case Mode::Exiting:  DrawExit(st, dc); break;
	default: break;
	}
}

void DiveView::OnKey(DDState* st, int vk, bool down) {
	DDState::Dive& d = st->dive;
	if (d.mode != Mode::Room) return;   // 演出の間は受けない
	if (d.paused) {
		if (down && (vk == VK_LBUTTON || vk == VK_ESCAPE)) Resume(st);
		return;
	}
	// 前面でない間（他のアプリで打っている間）のキーは受けない。離した時は通す（押しっぱなしにしない）
	if (down && !d.focused) return;
	// 携帯メモリ（Tab で開く・閉じる。開いている間は Esc でも閉じる。マウスで並べ替える）
	if (down && vk == VK_TAB) { if (d.memOpen) CloseMemory(st); else OpenMemory(st); return; }
	if (d.memOpen) {
		if (down && vk == VK_ESCAPE) CloseMemory(st);
		else if (vk == VK_LBUTTON) { if (down) MemMouseDown(st); else MemMouseUp(st); }
		else if (vk == VK_RBUTTON && down) GridPainter::Rotate(st, d.memHeld);
		return;
	}
	if (down && vk == VK_ESCAPE) { Pause(st, false); return; }
	d.input.OnKey(vk, down);
}

void DiveView::BringBack(DDState* st) {
	DDState::Dive& d = st->dive;
	if (d.mode == Mode::Room && d.paused) Resume(st);
	else if (d.mode != Mode::None) ComeFront(st);
}

void DiveView::Forget(DDState* st) {
	DDState::Dive& d = st->dive;
	d.mode = Mode::None;
	d.surfId = -1;
	d.fullId = -1;
	d.paused = false;
	d.behind = false;
	d.memOpen = false;        // 掴んでいた物は潜行ごと捨てる（セーブには潜る前の携帯メモリが残っている）
	d.memHeld.active = false;
	d.cursorHidden = false;   // 止まったら基盤がカーソルを戻す
	d.input.Clear();
	st->hideCrack = false;
	st->game.cracks.protectedId = 0;
}
