#include "CrackView.h"
#include <algorithm>

namespace {
	constexpr int kFlickerMs = 450;

	// 深さで見た目を3段に分ける（区別できる程度に。派手にはしない）
	//   浅い（〜3階）：小さめ、シアンの縁、割れ目1本
	//   中くらい（4階）：ふつう、シアンとマゼンタの縁、枝1本
	//   深い（5階〜）：大きめ、マゼンタと橙の縁、枝2本
	struct Look { int w, h, branches; float edgeA[3], edgeB[3]; };
	const Look kLooks[3] = {
		{ 52, 76, 0, { 0.20f, 0.95f, 1.00f }, { 0.20f, 0.75f, 0.90f } },
		{ 60, 92, 1, { 0.20f, 0.95f, 1.00f }, { 1.00f, 0.20f, 0.80f } },
		{ 68, 108, 2, { 1.00f, 0.25f, 0.80f }, { 1.00f, 0.60f, 0.15f } },
	};
	int TierOf(int depth) { return depth <= 3 ? 0 : (depth <= 4 ? 1 : 2); }
	const Look& LookOf(const Crack& c) { return kLooks[TierOf(c.depth)]; }

	uint32_t CrackIdOf(int localId) { return (uint32_t)(localId - kSurfCrackBase); }

	Placement PlacementFor(const DDState* st, const Crack& c) {
		const Look& lk = LookOf(c);
		int sw = 1920, sh = 1080;
		if (st->host->GetScreenSize) st->host->GetScreenSize(st->host->host, &sw, &sh);
		SpawnPoint pt{ SpawnLayout::kScale / 2, SpawnLayout::kScale / 2 };
		if (!st->spawnPoints.empty())
			pt = st->spawnPoints[(size_t)c.spawnIndex % st->spawnPoints.size()];
		const int cx = (int)((long long)pt.x * sw / SpawnLayout::kScale);
		const int cy = (int)((long long)pt.y * sh / SpawnLayout::kScale);
		return Placement{ Anchor::TopLeft, cx - lk.w / 2, cy - lk.h / 2, lk.w, lk.h };
	}

	void Fill(const DrawContext* dc, int l, int t, int r, int b, float cr, float cg, float cb, float a) {
		RECT rc = { l, t, r, b };
		dc->FillRect(dc->impl, rc, cr, cg, cb, a);
	}

	// 割れ目の1区切り（縁の光2色＋中の暗い所）
	void Segment(const DrawContext* dc, const Look& lk, int l, int t, int r, int b, int jit, float a) {
		Fill(dc, l - 2 - jit, t, r + 2 - jit, b, lk.edgeA[0], lk.edgeA[1], lk.edgeA[2], 0.55f * a);
		Fill(dc, l - 1 + jit, t, r + 3 + jit, b, lk.edgeB[0], lk.edgeB[1], lk.edgeB[2], 0.35f * a);
		Fill(dc, l, t, r, b, 0.03f, 0.01f, 0.06f, 0.95f * a);
	}
}

bool CrackView::Owns(int localId) { return localId >= kSurfCrackBase; }

void CrackView::Sync(DDState* st) {
	const HostApi* h = st->host;

	// 出すべき亀裂（通常の枠だけ。取り置きはデスクトップに出さない）
	std::vector<uint32_t> want;
	if (st->settings.cracksVisible)
		for (const Crack& c : st->game.cracks.slots) if (c.active) want.push_back(c.id);

	// 消えた物を片付ける
	for (size_t i = 0; i < st->crackSurfs.size(); ) {
		const CrackSurface& s = st->crackSurfs[i];
		if (std::find(want.begin(), want.end(), s.crackId) == want.end()) {
			h->DestroySurface(h->host, s.hostId);
			st->crackSurfs.erase(st->crackSurfs.begin() + i);
		}
		else ++i;
	}
	// 新しい物を作る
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
	const Look& lk = LookOf(*c);
	const bool fading = (CrackSystem::NextToBeReplaced(st->game.cracks) == id);
	const float a = fading ? 0.45f : 1.0f;   // 次に上書きされる亀裂は薄く

	const int w = dc->width, hgt = dc->height;
	const int cx = w / 2;

	// 割れ目：縦にギザギザの帯（形は亀裂ごとに決まっていて、ちらつかない）
	const int rows = 8;
	const int rowH = hgt / rows;
	int offs[rows] = {};
	for (int r = 0; r < rows; ++r) {
		const uint32_t k = CrackSystem::Mix(id * 31u + (uint32_t)r);
		offs[r] = (int)(k % 9) - 4;                        // 左右へのずれ
		const int half = 3 + (int)((k >> 8) % 4);          // 太さの半分
		const int top = r * rowH, bot = (r == rows - 1) ? hgt : top + rowH;
		const int jit = ((st->flickerTick + r) % 3 == 0) ? 1 : 0;
		Segment(dc, lk, cx + offs[r] - half, top, cx + offs[r] + half, bot, jit, a);
	}

	// 枝：割れ目の途中から斜めに数段だけ伸びる（深いほど多い）
	for (int b = 0; b < lk.branches; ++b) {
		const uint32_t k = CrackSystem::Mix(id * 131u + (uint32_t)b * 17u);
		const int row = 2 + (int)(k % (uint32_t)(rows - 4));   // 端の段からは出さない
		const int dir = ((k >> 8) & 1) ? 1 : -1;
		int x = cx + offs[row];
		int y = row * rowH;
		for (int step = 0; step < 3; ++step) {
			x += dir * 5;
			y += rowH / 2;
			const int jit = ((st->flickerTick + step) % 4 == 0) ? 1 : 0;
			Segment(dc, lk, x - 2, y, x + 2, y + rowH / 2, jit, a * 0.9f);
		}
	}

	// 周りの欠片：時々場所が変わる
	for (int i = 0; i < 4; ++i) {
		const uint32_t k = CrackSystem::Mix(id * 97u + (uint32_t)i * 13u + st->flickerTick * 7u);
		const int sx = (int)(k % (uint32_t)(w - 8));
		const int sy = (int)((k >> 10) % (uint32_t)(hgt - 8));
		const int sz = 3 + (int)((k >> 20) % 3);
		const float* col = ((k >> 28) & 1) ? lk.edgeA : lk.edgeB;
		Fill(dc, sx, sy, sx + sz, sy + sz, col[0], col[1], col[2], 0.7f * a);
	}
	// 深さの数字は出さない。ダブルクリックで出す小窓で見せる（10/21）
}

int CrackView::HitTest(DDState*, int, const HitTestContext* hc) {
	// 真ん中の割れ目だけ拾う。周りは素通し（下のアイコンを触れるように）
	const int l = hc->width * 3 / 10, r = hc->width * 7 / 10;
	return (hc->lx >= l && hc->lx <= r) ? 1 : 0;
}

int CrackView::FlickerIntervalMs(const DDState* st) {
	return st->crackSurfs.empty() ? -1 : kFlickerMs;
}
