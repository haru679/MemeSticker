#include "CrackView.h"
#include "../platform/WorkArea.h"
#include <algorithm>
#include <cmath>

//============================================================
// 亀裂の見た目（設計メモ 3.5章「見た目」・12.4節「バグ感を出すエフェクト」）
//
//   世界観：PCの中＋日常に潜む裏側。少し不気味（ホラーにはしない）、少しだけ機械っぽい。
//   基本形は縦の割れ目（ドット）。上下の端は色で閉じる。
//   バグ感は次の重ね合わせで出す（どれも控えめに。たまに一瞬だけ強く）：
//     モヤ        … 白い光の玉に色を掛け、光を足す重ね方で周りに広げる。ゆっくり明滅
//     走査線      … モヤの範囲にだけ薄い横線
//     残像        … 1つ前のコマの割れ目を、少し横にずらして薄く残す
//     コマ止まり  … たまに形の揺れが止まる（同じコマが続く）
//     横のずれ    … たまに一瞬、割れ目を横の帯に切って左右に大きくずらす
//     色のずれ    … 縁のシアンとマゼンタ。横のずれの瞬間だけ大きく開く
//     砂嵐・ブロック … 灰色の点と、色の固まった小さな四角
//   穴の中は、奥行きが見えるようにする：
//     内側の縁   … 穴の縁の内側に、薄い色の線（縁が光を受けている感じ）
//     奥の亀裂   … 穴の中にもう一段、細い亀裂（覗き込むと奥にも割れ目が続いている）
//     流れるデータ … 奥を細い光の筋が下へ流れる
//     奥の光     … 奥でまれに瞬く点
//   深さで5段（大きさ・縁の色・枝の数）。色の順：白＋シアン → シアン＋青 → シアン＋マゼンタ
//   → マゼンタ＋真紅 → 真紅＋濃い赤。大きさの差は区別できる程度に抑える。
//   形は段ごとに横へガタつかせる（壊れた感じ）。ただし太さは「上下が細く閉じ、真ん中が太い」から外れないようにする。
//
//   状態：ふだん（Idle）。小窓を開いている時（Selected）と入る瞬間（Entering）は
//   ふだんより強く見せる（未実装）。
//============================================================

namespace {
	constexpr int kFrameMs = 125;   // 1コマの長さ（8コマ/秒。カクっとした動きもデータっぽさの内）
	constexpr int kRows = 10;       // 割れ目の段の数

	struct Look {
		int   w, h;            // サーフェスの大きさ（モヤの分の余白を含む）
		int   coreH;           // 割れ目の高さ
		int   halfMin, halfMax;// 真ん中の太さの半分。亀裂ごとにこの範囲から1つ選ぶ
		int   branches;
		float edgeA[3], edgeB[3];
	};
	constexpr int kEdge = 3;        // 縁の色の太さ（黒からはみ出す幅）
	// 縁の濃さ。外側の1pxは Outer だけ、黒に近い側は Outer と Inner が重なって濃くなる
	constexpr float kEdgeOuterA = 0.56f, kEdgeInnerA = 0.27f;   // 左の縁（edgeA）
	constexpr float kEdgeOuterB = 0.50f, kEdgeInnerB = 0.20f;   // 右の縁（edgeB）
	constexpr float kCapA = 0.72f;                               // 上下の端を閉じる色

	// 浅い → 深い の5段
	constexpr int kTierCount = 5;
	const Look kLooks[kTierCount] = {
		{  88, 116,  76, 7,  8, 0, { 0.92f, 0.96f, 1.00f }, { 0.25f, 0.92f, 1.00f } },   // 白＋シアン
		{  96, 126,  86, 7,  9, 0, { 0.25f, 0.92f, 1.00f }, { 0.35f, 0.55f, 1.00f } },   // シアン＋青
		{ 104, 140,  96, 8, 10, 1, { 0.25f, 0.92f, 1.00f }, { 1.00f, 0.25f, 0.80f } },   // シアン＋マゼンタ
		{ 112, 150, 104, 8, 11, 1, { 1.00f, 0.25f, 0.80f }, { 0.80f, 0.04f, 0.16f } },   // マゼンタ＋真紅
		{ 120, 160, 112, 9, 11, 2, { 0.80f, 0.04f, 0.16f }, { 0.50f, 0.00f, 0.04f } },   // 真紅＋濃い赤（いちばん深い。危ない感じ）
	};
	// 深さの範囲（crack.json）を5段に割り振る。範囲を変えても5段に収まる
	int TierOf(const CrackRules& rules, int depth) {
		const int span = (std::max)(1, rules.depthMax - rules.depthMin + 1);
		const int t = (depth - rules.depthMin) * kTierCount / span;
		return (std::max)(0, (std::min)(kTierCount - 1, t));
	}
	const Look& LookOf(const DDState* st, const Crack& c) {
		return kLooks[TierOf(st->crackRules, c.depth)];
	}

	uint32_t CrackIdOf(int localId) { return (uint32_t)(localId - kSurfCrackBase); }

	Placement PlacementFor(const DDState* st, const Crack& c) {
		const Look& lk = LookOf(st, c);
		int sw = 1920, sh = 1080;
		if (st->host->GetScreenSize) st->host->GetScreenSize(st->host->host, &sw, &sh);
		SpawnPoint pt{ SpawnLayout::kScale / 2, SpawnLayout::kScale / 2 };
		if (!st->spawnPoints.empty())
			pt = st->spawnPoints[(size_t)c.spawnIndex % st->spawnPoints.size()];
		const int cx = (int)((long long)pt.x * sw / SpawnLayout::kScale);
		const int cy = (int)((long long)pt.y * sh / SpawnLayout::kScale);
		// モヤまで含めて、タスクバーなど作業領域の外にかからないように内側へ寄せる
		RECT r{ cx - lk.w / 2, cy - lk.h / 2, cx - lk.w / 2 + lk.w, cy - lk.h / 2 + lk.h };
		WorkArea::Clamp(r, WorkArea::Get(sw, sh));
		return Placement{ Anchor::TopLeft, (int)r.left, (int)r.top, lk.w, lk.h };
	}

	void Fill(const DrawContext* dc, int l, int t, int r, int b, float cr, float cg, float cb, float a) {
		if (r <= l || b <= t || a <= 0.0f) return;
		RECT rc = { l, t, r, b };
		dc->FillRect(dc->impl, rc, cr, cg, cb, a);
	}

	// 光の玉（モヤ）を中心 (cx,cy)・大きさ w×h で、色を掛けて光を足す
	void Glow(const DDState* st, const DrawContext* dc, int cx, int cy, int w, int h,
		const float* col, float a) {
		if (st->glowTex <= 0 || !dc->DrawImageEx || a <= 0.0f) return;
		dc->DrawImageEx(dc->impl, Placement{ Anchor::TopLeft, cx - w / 2, cy - h / 2, w, h },
			st->glowTex, 0, col[0], col[1], col[2], a, MS_BLEND_ADD);
	}

	// 割れ目の各段の形（亀裂ごとに決まっていて、ちらつかない）
	// off：横の位置、half：太さの半分
	struct Row { int off; int half; };
	void Shape(uint32_t id, const Look& lk, Row out[kRows]) {
		// 真ん中の太さは亀裂ごとに1つ選ぶ。段ごとの揺れはその周り（±2）に収め、
		// 「真ん中が細く上下が太い」ような割れ目に見えない形を出さない
		const int base = lk.halfMin + (int)(CrackSystem::Mix(id * 977u + 5u) % (uint32_t)(lk.halfMax - lk.halfMin + 1));
		for (int r = 0; r < kRows; ++r) {
			const uint32_t k = CrackSystem::Mix(id * 31u + (uint32_t)r);
			const float t = (r + 0.5f) / kRows;
			const float taper = std::pow(std::sin(3.14159265f * t), 0.7f);   // 上下へ細って閉じる
			int half = (int)((base + (int)((k >> 8) % 5u) - 2) * taper + 0.5f);
			// 端の2段は必ず細くする
			const int fromEnd = (std::min)(r, kRows - 1 - r);
			if (fromEnd == 0) half = (std::min)(half, 2);
			else if (fromEnd == 1) half = (std::min)(half, base / 2 + 1);
			out[r].off = (int)(k % 9) - 4;   // 横の位置は段ごとにばらばら（ガタついた、壊れた感じ）
			out[r].half = (std::max)(1, half);
		}
	}

	// このコマの揺れ（横のずれ）。コマ止まりの時は前のコマと同じ値を返す
	void Shifts(uint32_t id, uint32_t tick, bool& glitch, int shift[kRows]) {
		const uint32_t g = CrackSystem::Mix(id * 7u + tick * 131u);
		const bool freeze = (g % 9u) == 0;                 // たまに、1つ前のコマのまま止める
		const uint32_t useTick = freeze ? tick - 1 : tick;
		const uint32_t h = CrackSystem::Mix(id * 7u + useTick * 131u);
		glitch = (h % 14u) == 0;                           // たまに一瞬だけ大きくずれる
		for (int r = 0; r < kRows; ++r) {
			const uint32_t k = CrackSystem::Mix(h + (uint32_t)r * 17u);
			shift[r] = glitch ? (int)(k % 15) - 7 : ((k % 7u) == 0 ? (int)(k % 3) - 1 : 0);
		}
	}

	// 割れ目を1回描く（縁の色2つ＋中の黒）。split は色のずれの幅。ghost は残像（黒だけ薄く）
	void Core(const DrawContext* dc, const Look& lk, const Row rows[kRows], const int shift[kRows],
		int cx, int top, int rowH, int split, float a, bool ghost) {
		for (int r = 0; r < kRows; ++r) {
			const int x0 = cx + rows[r].off + shift[r] - rows[r].half;
			const int x1 = cx + rows[r].off + shift[r] + rows[r].half;
			const int y0 = top + r * rowH;
			const int y1 = (r == kRows - 1) ? top + kRows * rowH : y0 + rowH;
			if (ghost) {
				Fill(dc, x0, y0, x1, y1, 0.02f, 0.01f, 0.05f, a);
				continue;
			}
			// 縁は2枚重ねで、黒に近い側を少し濃く、いちばん外の1pxを少し薄くする
			Fill(dc, x0 - kEdge - split, y0, x1 - kEdge - split, y1, lk.edgeA[0], lk.edgeA[1], lk.edgeA[2], kEdgeOuterA * a);
			Fill(dc, x0 - kEdge + 1 - split, y0, x1 - kEdge + 1 - split, y1, lk.edgeA[0], lk.edgeA[1], lk.edgeA[2], kEdgeInnerA * a);
			Fill(dc, x0 + kEdge + split, y0, x1 + kEdge + split, y1, lk.edgeB[0], lk.edgeB[1], lk.edgeB[2], kEdgeOuterB * a);
			Fill(dc, x0 + kEdge - 1 + split, y0, x1 + kEdge - 1 + split, y1, lk.edgeB[0], lk.edgeB[1], lk.edgeB[2], kEdgeInnerB * a);
			Fill(dc, x0, y0, x1, y1, 0.03f, 0.01f, 0.07f, 0.97f * a);
			if (rows[r].half >= 4) Fill(dc, x0 + 2, y0, x1 - 2, y1, 0.0f, 0.0f, 0.015f, a);   // 奥ほど暗く
			// 内側の縁
			Fill(dc, x0, y0, x0 + 1, y1, lk.edgeA[0], lk.edgeA[1], lk.edgeA[2], 0.40f * a);
			Fill(dc, x1 - 1, y0, x1, y1, lk.edgeB[0], lk.edgeB[1], lk.edgeB[2], 0.32f * a);
		}
	}

	// 穴の中の奥行き（奥の亀裂・流れるデータ・奥の光）
	void Depth(const DrawContext* dc, const Look& lk, uint32_t id, uint32_t tick, const Row rows[kRows],
		const int shift[kRows], int cx, int top, int rowH, float a) {
		const int coreH = rowH * kRows;

		// 奥の亀裂：同じ形を細くして、もう一段
		for (int r = 0; r < kRows; ++r) {
			const int ih = rows[r].half / 2;
			if (ih < 2) continue;
			const uint32_t k = CrackSystem::Mix(id * 53u + (uint32_t)r);
			const int mid = cx + rows[r].off + shift[r] + (int)(k % 3) - 1;
			const int y0 = top + r * rowH, y1 = y0 + rowH;
			Fill(dc, mid - ih - 1, y0, mid + ih - 1, y1, lk.edgeA[0], lk.edgeA[1], lk.edgeA[2], 0.55f * a);
			Fill(dc, mid - ih + 1, y0, mid + ih + 1, y1, lk.edgeB[0], lk.edgeB[1], lk.edgeB[2], 0.45f * a);
			Fill(dc, mid - ih, y0, mid + ih, y1, 0.0f, 0.0f, 0.0f, a);
		}

		// 流れるデータ：細い光の筋が下へ流れる（穴の内側にある時だけ描く）
		for (int i = 0; i < 6; ++i) {
			const uint32_t k = CrackSystem::Mix(id * 389u + (uint32_t)i * 71u);
			const Row& from = rows[k % kRows];
			if (from.half < 4) continue;
			const int span = (std::max)(1, 2 * from.half - 4);
			const int fx = cx + from.off - from.half + 2 + (int)((k >> 8) % (uint32_t)span);
			const int fy = top + (int)(((k >> 16) + tick * 3u) % (uint32_t)coreH);
			const int rr = (std::min)(kRows - 1, (fy - top) / rowH);
			const int center = cx + rows[rr].off + shift[rr];
			if (std::abs(fx - center) < rows[rr].half - 2)
			{
				Fill(dc, fx, fy, fx + 1, fy + 6, lk.edgeA[0], lk.edgeA[1], lk.edgeA[2], 0.95f * a);
				Fill(dc, fx, fy + 5, fx + 1, fy + 6, 1.0f, 1.0f, 1.0f, 0.9f * a);   // 筋の先は白く光らせる
			}
		}

		// 奥の光：まれに瞬く点
		for (int i = 0; i < 4; ++i) {
			const uint32_t k = CrackSystem::Mix(id * 733u + (uint32_t)i * 29u + (tick / 2u) * 17u);
			const int r = 2 + (int)(k % (uint32_t)(kRows - 4));
			const int half = (std::max)(1, rows[r].half);
			const int fx = cx + rows[r].off + shift[r] + (int)((k >> 8) % (uint32_t)half) - half / 2;
			const int fy = top + r * rowH + (int)((k >> 16) % (uint32_t)rowH);
			const float v = 0.5f + (float)((k >> 24) % 50) / 100.0f;
			Fill(dc, fx, fy, fx + 1, fy + 1, 1.0f, 1.0f, 1.0f, v * a);
		}
	}
}

bool CrackView::Owns(int localId) { return localId >= kSurfCrackBase; }

void CrackView::Sync(DDState* st) {
	const HostApi* h = st->host;

	// 出すべき亀裂（通常の枠だけ。取り置きはデスクトップに出さない）
	std::vector<uint32_t> want;
	if (st->settings.cracksVisible)
		for (const Crack& c : st->game.cracks.slots) if (c.active) want.push_back(c.id);

	for (size_t i = 0; i < st->crackSurfs.size(); ) {
		const CrackSurface& s = st->crackSurfs[i];
		if (std::find(want.begin(), want.end(), s.crackId) == want.end()) {
			h->DestroySurface(h->host, s.hostId);
			st->crackSurfs.erase(st->crackSurfs.begin() + i);
		}
		else ++i;
	}
	for (uint32_t id : want) {
		bool have = false;
		for (const CrackSurface& s : st->crackSurfs) if (s.crackId == id) { have = true; break; }
		if (have) continue;
		const Crack* c = CrackSystem::Find(st->game.cracks, id);
		if (!c) continue;
		CrackSurface s;
		s.crackId = id;
		s.hostId = h->CreateSurface(h->host, kSurfCrackBase + (int)id, PlacementFor(st, *c));
		h->SetDraggable(h->host, s.hostId, 0);                  // 亀裂は動かせない
		h->SetSurfaceLayer(h->host, s.hostId, MS_LAYER_DESKTOP);
		st->crackSurfs.push_back(s);
	}
}

void CrackView::Clear(DDState* st) {
	for (const CrackSurface& s : st->crackSurfs) st->host->DestroySurface(st->host->host, s.hostId);
	st->crackSurfs.clear();
}

void CrackView::Draw(DDState* st, int localId, const DrawContext* dc) {
	const uint32_t id = CrackIdOf(localId);
	const Crack* c = CrackSystem::Find(st->game.cracks, id);
	if (!c) return;
	const Look& lk = LookOf(st, *c);
	const bool fading = (CrackSystem::NextToBeReplaced(st->game.cracks) == id);
	const float a = fading ? 0.5f : 1.0f;   // 次に上書きされる亀裂は薄く

	const uint32_t tick = st->flickerTick;
	const int w = dc->width, hgt = dc->height;
	const int cx = w / 2;
	const int rowH = lk.coreH / kRows;
	const int coreH = rowH * kRows;
	const int top = (hgt - coreH) / 2;

	// モヤ：ゆっくり明滅（約3秒で1周）。亀裂ごとに位相をずらす
	const float phase = (float)((tick * (uint32_t)kFrameMs + (id * 997u) % 3000u) % 3000u) / 3000.0f;
	const float breath = 0.78f + 0.22f * std::sin(phase * 6.2831853f);
	// ふだんの強さ。小窓を開いている時・入る瞬間はこれより強くする
	Glow(st, dc, cx, hgt / 2, w, hgt, lk.edgeA, 0.30f * breath * a);
	Glow(st, dc, cx, hgt / 2, w * 6 / 10, hgt * 8 / 10, lk.edgeB, 0.20f * breath * a);

	// 走査線：モヤの真ん中の範囲にだけ、薄い横線
	for (int y = top - 6; y < top + coreH + 6; y += 3)
		Fill(dc, cx - w / 3, y, cx + w / 3, y + 1, 1.0f, 1.0f, 1.0f, 0.05f * a);

	Row rows[kRows];
	Shape(id, lk, rows);
	bool glitch = false, prevGlitch = false;
	int shift[kRows], prevShift[kRows];
	Shifts(id, tick, glitch, shift);
	Shifts(id, tick - 1, prevGlitch, prevShift);

	// 残像：1つ前のコマを少し横にずらして薄く
	Core(dc, lk, rows, prevShift, cx + 2, top, rowH, 0, (glitch ? 0.45f : 0.22f) * a, true);

	// 枝：割れ目の途中から斜めに数段だけ伸びる（深いほど多い）
	for (int b = 0; b < lk.branches; ++b) {
		const uint32_t k = CrackSystem::Mix(id * 131u + (uint32_t)b * 17u);
		const int row = 3 + (int)(k % (uint32_t)(kRows - 6));
		const int dir = ((k >> 8) & 1) ? 1 : -1;
		int x = cx + rows[row].off + shift[row];
		int y = top + row * rowH;
		for (int step = 0; step < 3; ++step) {
			x += dir * 5;
			y += rowH / 2 + 1;
			const int hw = 2 - step / 2;
			Fill(dc, x - hw - 1, y, x + hw - 1, y + rowH / 2 + 1, lk.edgeA[0], lk.edgeA[1], lk.edgeA[2], 0.6f * a);
			Fill(dc, x - hw, y, x + hw, y + rowH / 2 + 1, 0.02f, 0.01f, 0.05f, 0.9f * a);
		}
	}

	// 割れ目の本体。横のずれの瞬間は色のずれも大きく開く
	Core(dc, lk, rows, shift, cx, top, rowH, glitch ? 3 : 0, a, false);
	Depth(dc, lk, id, tick, rows, shift, cx, top, rowH, a);

	// 上下の端を色で閉じる（途中で切れて見えないように）
	{
		const int xt = cx + rows[0].off + shift[0];
		const int xb = cx + rows[kRows - 1].off + shift[kRows - 1];
		Fill(dc, xt - kEdge, top - 3, xt + kEdge, top + 1, lk.edgeA[0], lk.edgeA[1], lk.edgeA[2], kCapA * a);
		Fill(dc, xb - kEdge, top + coreH - 1, xb + kEdge, top + coreH + 3, lk.edgeB[0], lk.edgeB[1], lk.edgeB[2], kCapA * a);
	}

	// 砂嵐の点と、色の固まった小さな四角（コマごとに場所が変わる）
	for (int i = 0; i < 5; ++i) {
		const uint32_t k = CrackSystem::Mix(id * 911u + (uint32_t)i * 13u + tick * 29u);
		const int sx = cx - w / 3 + (int)(k % (uint32_t)(w * 2 / 3));
		const int sy = top + (int)((k >> 10) % (uint32_t)coreH);
		if (i < 3) {
			const float v = 0.6f + (float)((k >> 20) % 40) / 100.0f;
			Fill(dc, sx, sy, sx + 2, sy + 2, v, v, v, 0.7f * a);
		}
		else {
			const float* col = ((k >> 28) & 1) ? lk.edgeA : lk.edgeB;
			const int bw = 3 + (int)((k >> 22) % 4);
			Fill(dc, sx, sy, sx + bw, sy + 3, col[0], col[1], col[2], 0.8f * a);
		}
	}
	// 深さの数字は出さない。ダブルクリックで出す小窓で見せる
}

int CrackView::HitTest(DDState*, int, const HitTestContext* hc) {
	// 真ん中の割れ目だけ拾う。周り（モヤ）は素通し（下のアイコンを触れるように）
	const int l = hc->width * 35 / 100, r = hc->width * 65 / 100;
	const int t = hc->height * 15 / 100, b = hc->height * 85 / 100;
	return (hc->lx >= l && hc->lx <= r && hc->ly >= t && hc->ly <= b) ? 1 : 0;
}

int CrackView::FlickerIntervalMs(const DDState* st) {
	return st->crackSurfs.empty() ? -1 : kFrameMs;
}
