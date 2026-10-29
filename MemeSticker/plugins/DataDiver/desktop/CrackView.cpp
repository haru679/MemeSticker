#include "CrackView.h"
#include "../platform/WorkArea.h"
#include "CrackCard.h"
#include "../overlay/Terminal.h"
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
//     縁の色      … 一番外だけ自分の色。黒に近いほど相手の色・2色の間の淡い色に寄り、黒へ沈む（穴の底へ落ちる感じ）。
//                   混ざり具合は 2px ごとに縦になめらかに変え、4段に分けて市松に散らす（境目を分かりにくく）
//     縁を走る色  … 縁の色の明るい版が、割れ目のまわりを時計回りに1周して休む（控えめに）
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
		float blend;           // 縁の内側を2色の間の淡い色へ寄せる強さ（0 = 寄せず、左右の色を分けたまま）
	};
	constexpr int kEdge = 3;        // 上下の端を閉じる色の幅の基準（縁そのものは kEdge + 2 px）
	constexpr float kCapA = 0.72f;                               // 上下の端を閉じる色
	constexpr float kWhite3[3] = { 1.0f, 1.0f, 1.0f };

	// 浅い → 深い の5段
	constexpr int kTierCount = 5;
	const Look kLooks[kTierCount] = {
		{  88, 116,  76, 7,  8, 0, { 0.92f, 0.96f, 1.00f }, { 0.25f, 0.92f, 1.00f }, 1.0f },   // 白＋シアン
		{  96, 126,  86, 7,  9, 0, { 0.25f, 0.92f, 1.00f }, { 0.35f, 0.55f, 1.00f }, 1.0f },   // シアン＋青
		// シアン＋マゼンタは同系色ではなく反対の色なので、なじませると味が消える。左右の色を分けたまま、ほんの少しだけ寄せる
		{ 104, 140,  96, 8, 10, 1, { 0.25f, 0.92f, 1.00f }, { 1.00f, 0.25f, 0.80f }, 0.15f },  // シアン＋マゼンタ
		{ 112, 150, 104, 8, 11, 1, { 1.00f, 0.25f, 0.80f }, { 0.80f, 0.04f, 0.16f }, 1.0f },   // マゼンタ＋真紅
		{ 120, 160, 112, 9, 11, 2, { 0.80f, 0.04f, 0.16f }, { 0.50f, 0.00f, 0.04f }, 1.0f },   // 真紅＋濃い赤（いちばん深い。危ない感じ）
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

	// 選んだ亀裂は広がって見せるので、サーフェスも大きくする（真ん中は動かさない）
	constexpr float kSelWiden = 1.5f, kSelTall = 1.15f, kSelGlow = 1.7f, kSelSlice = 1.4f;
	constexpr float kSelSurfW = 1.6f, kSelSurfH = 1.3f;

	bool IsSelectedId(const DDState* st, uint32_t id) { return st->hasSelected && st->selectedCrackId == id; }

	Placement PlacementFor(const DDState* st, const Crack& c) {
		const Look& lk = LookOf(st, c);
		int sw = 1920, sh = 1080;
		if (st->host->surface->GetScreenSize) st->host->surface->GetScreenSize(st->host->host, &sw, &sh);
		SpawnPoint pt{ SpawnLayout::kScale / 2, SpawnLayout::kScale / 2 };
		if (!st->spawnPoints.empty())
			pt = st->spawnPoints[(size_t)c.spawnIndex % st->spawnPoints.size()];
		const int cx = (int)((long long)pt.x * sw / SpawnLayout::kScale);
		const int cy = (int)((long long)pt.y * sh / SpawnLayout::kScale);
		// モヤまで含めて、タスクバーなど作業領域の外にかからないように内側へ寄せる
		RECT r{ cx - lk.w / 2, cy - lk.h / 2, cx - lk.w / 2 + lk.w, cy - lk.h / 2 + lk.h };
		WorkArea::Clamp(r, WorkArea::Get(sw, sh));
		if (IsSelectedId(st, c.id)) {
			const int mx = (int)(r.left + r.right) / 2, my = (int)(r.top + r.bottom) / 2;
			const int w = (int)(lk.w * kSelSurfW), h = (int)(lk.h * kSelSurfH);
			return Placement{ Anchor::TopLeft, mx - w / 2, my - h / 2, w, h };
		}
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

	void Lerp3(const float* a, const float* b, float u, float out[3]) {
		for (int i = 0; i < 3; ++i) out[i] = a[i] + (b[i] - a[i]) * u;
	}

	// 縦に滑らかに変わる 0〜1 の値（8px ごとの乱数の間をなめらかにつなぐ）。縁の色の混ざり具合に使う
	float EdgeNoise(uint32_t seed, int y) {
		const int cell = 8;
		const int i = (y >= 0) ? y / cell : (y - cell + 1) / cell;
		const float f = (float)(y - i * cell) / cell;
		const float a = (float)(CrackSystem::Mix(seed + (uint32_t)i * 2654435761u) % 1000u) / 999.0f;
		const float b = (float)(CrackSystem::Mix(seed + (uint32_t)(i + 1) * 2654435761u) % 1000u) / 999.0f;
		const float u = f * f * (3.0f - 2.0f * f);
		return a + (b - a) * u;
	}

	// 縁を走る明るい色：割れ目のまわりを時計回り（右の縁を上→下、左の縁を下→上）に1周して、少し休む。
	// 右・左それぞれの縁で、今かかっている範囲（y0〜y1）を返す。かかっていなければ false
	struct EdgeRun { bool right, left; int r0, r1, l0, l1; };
	EdgeRun EdgeRunOf(uint32_t id, uint32_t tick, int top, int coreH) {
		const int len = (std::max)(6, coreH / 5);
		const int step = (std::max)(2, coreH / 8);               // 1コマで進む量（片側を8コマ＝1秒）
		const int cycle = 2 * coreH + len + coreH;               // 1周＋休み
		const int p = (int)(((uint64_t)tick * (uint32_t)step + id * 37u) % (uint32_t)cycle);
		EdgeRun e{};
		e.r0 = (std::max)(top, top + p - len);
		e.r1 = (std::min)(top + coreH, top + p);
		e.right = e.r1 > e.r0;
		const int q = p - coreH;
		e.l0 = (std::max)(top, top + coreH - q);
		e.l1 = (std::min)(top + coreH, top + coreH - q + len);
		e.left = q > 0 && e.l1 > e.l0;
		return e;
	}

	// 割れ目を1回描く（縁の色2つ＋中の黒）。split は色のずれの幅。ghost は残像（黒だけ薄く）。
	// 縁（外 → 黒）：自分の色 → 相手の色を少し含む色 → 2色の間の淡い色 → それを暗くした色 → 黒。
	//   一番外だけが自分の色で、黒に近いほど左右で同じ淡い色に寄り、黒へ沈んでいく（穴の底へ落ちる感じ）。
	//   混ざり具合は 2px ごとに縦になめらかに変え、段の数を4つに分けて市松に散らす（境目を分かりにくく）
	void Core(const DrawContext* dc, const Look& lk, const Row rows[kRows], const int shift[kRows],
		int cx, int top, int rowH, int split, float a, bool ghost, uint32_t id, uint32_t tick) {
		const int coreH = rowH * kRows;
		const EdgeRun run = ghost ? EdgeRun{} : EdgeRunOf(id, tick, top, coreH);
		const int edge = kEdge + 2;                     // 縁の幅（黒からはみ出す量）
		const int drift = (int)(tick / 3u) * 2;         // 混ざり具合を、ゆっくり下へ流す
		float mid[3];                                   // 2色の間の淡い色
		Lerp3(lk.edgeA, lk.edgeB, 0.5f, mid);
		Lerp3(mid, kWhite3, 0.2f, mid);
		for (int r = 0; r < kRows; ++r) {
			const int x0 = cx + rows[r].off + shift[r] - rows[r].half;
			const int x1 = cx + rows[r].off + shift[r] + rows[r].half;
			const int w = x1 - x0;
			const int y0 = top + r * rowH;
			const int y1 = (r == kRows - 1) ? top + kRows * rowH : y0 + rowH;
			if (ghost) {
				Fill(dc, x0, y0, x1, y1, 0.02f, 0.01f, 0.05f, a);
				continue;
			}
			// 2px ごとの横の帯に分けて描く
			for (int sy = y0; sy < y1; sy += 2) {
				const int sy1 = (std::min)(y1, sy + 2);
				const int slice = (sy - top) / 2;
				for (int side = 0; side < 2; ++side) {
					const bool left = side == 0;
					const float* own = left ? lk.edgeA : lk.edgeB;
					const float* other = left ? lk.edgeB : lk.edgeA;
					const float n = EdgeNoise(id * 7919u + (left ? 0u : 104729u), sy - top + drift);
					// 外から k px目の色。k が奥ほど相手の色・淡い色・暗い色へ（どこまで寄せるかは段ごとの blend）
					float base[3];   // 内側の色の元：自分の色を、2色の間の淡い色へ blend だけ寄せた物
					Lerp3(own, mid, lk.blend, base);
					for (int k = 0; k < edge; ++k) {
						// 4段に分け、隣と市松にずらして境目をぼかす
						const float dither = ((slice + k) & 1) ? 0.5f : 0.0f;
						const float q = (std::min)(3.0f, std::floor(n * 3.0f + dither)) / 3.0f;
						float c[3];
						float alpha;
						if (k == 0) {        // 一番外：自分の色（少しだけ相手の色）
							Lerp3(own, other, 0.15f * q * lk.blend, c);
							alpha = 0.7f;
						}
						else if (k == 1) {   // 自分の色から淡い色へ（混ざり具合で行き来する）
							Lerp3(own, mid, (0.6f + 0.4f * q) * lk.blend, c);
							alpha = 0.85f;
						}
						else if (k == 2) {   // 内側の色（混ざりが強い所は相手の色寄り）
							Lerp3(base, other, 0.3f * q * lk.blend, c);
							if (lk.blend < 1.0f) for (float& v : c) v *= 0.85f;   // 分けたままの段は、ここから少しずつ暗く
							alpha = 0.9f;
						}
						else if (k == 3) {   // 底へ沈み始める
							for (int i = 0; i < 3; ++i) c[i] = base[i] * (0.62f + 0.1f * q);
							alpha = 0.9f;
						}
						else {               // 黒の手前
							for (int i = 0; i < 3; ++i) c[i] = base[i] * 0.26f;
							alpha = 0.95f;
						}
						const int lx = left ? x0 - edge - split + k : x0 + edge + split - k;
						Fill(dc, lx, sy, lx + w, sy1, c[0], c[1], c[2], alpha * a);
					}
				}
			}
			// 縁を走る明るい色（この段にかかる所だけ。外の2pxに、縁の色の明るい版を薄く重ねる）
			auto runOn = [&](bool on, int ry0, int ry1, bool left, const float* col) {
				if (!on) return;
				const int t0 = (std::max)(y0, ry0), t1 = (std::min)(y1, ry1);
				if (t1 <= t0) return;
				float hi[3];
				Lerp3(col, kWhite3, 0.35f, hi);
				for (int k = 0; k < 2; ++k) {
					const int l = left ? x0 - edge - split + k : x0 + edge + split - k;
					Fill(dc, l, t0, l + w, t1, hi[0], hi[1], hi[2], 0.5f * a);
				}
			};
			runOn(run.right, run.r0, run.r1, false, lk.edgeB);
			runOn(run.left, run.l0, run.l1, true, lk.edgeA);
			Fill(dc, x0, y0, x1, y1, 0.03f, 0.01f, 0.07f, 0.97f * a);
			if (rows[r].half >= 4) Fill(dc, x0 + 2, y0, x1 - 2, y1, 0.0f, 0.0f, 0.015f, a);   // 奥ほど暗く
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

namespace {
	constexpr int kOpenMs = 600;    // 生まれた亀裂が開く
	constexpr int kCloseMs = 750;   // 消える亀裂が閉じる（削除・時間で入れ替わり）
	constexpr int kStoreMs = 1000;  // 取り置きへしまわれる

	float Smooth01(float t) { t = (std::max)(0.0f, (std::min)(1.0f, t)); return t * t * (3.0f - 2.0f * t); }

	// 置き場所（9方向の基準＋ずらし量）を画面の矩形にする。DesktopPanel の置き方と同じ考え方
	RECT Resolve(const Placement& p, int sw, int sh) {
		const int a = (int)p.anchor;
		const int col = a % 3, row = a / 3;
		int x = col == 0 ? p.offX : (col == 1 ? (sw - p.w) / 2 + p.offX : sw - p.offX - p.w);
		int y = row == 0 ? p.offY : (row == 1 ? (sh - p.h) / 2 + p.offY : sh - p.offY - p.h);
		return RECT{ x, y, x + p.w, y + p.h };
	}

	// しまわれる先：ウィジェット（出していれば）、無ければ作業領域の右下
	POINT StoreTarget(const DDState* st, int sw, int sh) {
		const HostApi* h = st->host;
		Placement pl{};
		if (st->panelId >= 0 && h->surface->GetSurfaceRect && h->surface->GetSurfaceRect(h->host, st->panelId, &pl)) {
			const RECT r = Resolve(pl, sw, sh);
			return POINT{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
		}
		const RECT wa = WorkArea::Get(sw, sh);
		return POINT{ wa.right - 60, wa.bottom - 60 };
	}

	// 消える演出を始める（サーフェスを残して、演出が終わったら消す）
	void StartFade(DDState* st, const CrackSurface& s, CrackFade::Kind kind) {
		const HostApi* h = st->host;
		int sw = 1920, sh = 1080;
		if (h->surface->GetScreenSize) h->surface->GetScreenSize(h->host, &sw, &sh);
		CrackFade f;
		f.kind = kind;
		f.crack = s.crack;
		f.startMs = st->game.playMs;
		Placement pl = PlacementFor(st, s.crack);
		f.from = RECT{ pl.offX, pl.offY, pl.offX + pl.w, pl.offY + pl.h };
		f.area = f.from;
		if (kind == CrackFade::Kind::Store) {
			// しまわれる先まで飛ぶので、そこまで覆う大きさにする
			f.target = StoreTarget(st, sw, sh);
			f.area.left = (std::min)(f.area.left, f.target.x - 80);
			f.area.top = (std::min)(f.area.top, f.target.y - 80);
			f.area.right = (std::max)(f.area.right, f.target.x + 80);
			f.area.bottom = (std::max)(f.area.bottom, f.target.y + 80);
		}
		f.localId = kSurfCrackFadeBase + (st->nextFadeLocal++ & 0x0FFFFFFF);
		// 今のサーフェスはそのまま消し、演出用に作り直す（大きさと番号が変わるため）
		h->surface->DestroySurface(h->host, s.hostId);
		f.hostId = h->surface->CreateSurface(h->host, f.localId,
			Placement{ Anchor::TopLeft, (int)f.area.left, (int)f.area.top,
			           (int)(f.area.right - f.area.left), (int)(f.area.bottom - f.area.top) });
		h->surface->SetDraggable(h->host, f.hostId, 0);
		h->surface->SetSurfaceLayer(h->host, f.hostId, MS_LAYER_DESKTOP);
		st->crackFades.push_back(f);
	}

	const CrackFade* FadeOf(const DDState* st, int localId) {
		for (const CrackFade& f : st->crackFades) if (f.localId == localId) return &f;
		return nullptr;
	}
}

void CrackView::Sync(DDState* st) {
	const HostApi* h = st->host;

	// 出すべき亀裂（通常の枠だけ。取り置きはデスクトップに出さない）
	std::vector<uint32_t> want;
	if (st->settings.cracksVisible)
		for (const Crack& c : st->game.cracks.slots)
			if (c.active && !(st->hideCrack && c.id == st->hiddenCrackId)) want.push_back(c.id);   // 入っている亀裂は演出の側で描く

	for (size_t i = 0; i < st->crackSurfs.size(); ) {
		const CrackSurface& s = st->crackSurfs[i];
		if (std::find(want.begin(), want.end(), s.crackId) == want.end()) {
			// 亀裂そのものが無くなった（削除・入れ替わり・取り置き）なら、消える演出をする。
			// 隠しただけ（表示の切替・入っている間）なら、すぐ消す
			const bool gone = !CrackSystem::Find(st->game.cracks, s.crackId)
				|| CrackSystem::IsReserved(st->game.cracks, s.crackId);
			if (gone && st->settings.cracksVisible && !st->quietSync)
				StartFade(st, s, s.crackId == st->storeFadeId ? CrackFade::Kind::Store : CrackFade::Kind::Close);
			else
				h->surface->DestroySurface(h->host, s.hostId);
			st->crackSurfs.erase(st->crackSurfs.begin() + i);
		}
		else ++i;
	}
	st->storeFadeId = 0;
	for (CrackSurface& s : st->crackSurfs)
		if (const Crack* c = CrackSystem::Find(st->game.cracks, s.crackId)) s.crack = *c;
	for (uint32_t id : want) {
		bool have = false;
		for (const CrackSurface& s : st->crackSurfs) if (s.crackId == id) { have = true; break; }
		if (have) continue;
		const Crack* c = CrackSystem::Find(st->game.cracks, id);
		if (!c) continue;
		CrackSurface s;
		s.crackId = id;
		s.crack = *c;
		s.shownMs = st->quietSync ? -1 : st->game.playMs;   // 生まれた・戻ってきた亀裂は開いて見せる
		s.hostId = h->surface->CreateSurface(h->host, kSurfCrackBase + (int)id, PlacementFor(st, *c));
		h->surface->SetDraggable(h->host, s.hostId, 0);                  // 亀裂は動かせない
		h->surface->SetSurfaceLayer(h->host, s.hostId, MS_LAYER_DESKTOP);
		st->crackSurfs.push_back(s);
	}
}

void CrackView::Clear(DDState* st) {
	for (const CrackSurface& s : st->crackSurfs) st->host->surface->DestroySurface(st->host->host, s.hostId);
	st->crackSurfs.clear();
	for (const CrackFade& f : st->crackFades) st->host->surface->DestroySurface(st->host->host, f.hostId);
	st->crackFades.clear();
}

void CrackView::UpdateFades(DDState* st) {
	for (size_t i = 0; i < st->crackFades.size(); ) {
		const CrackFade& f = st->crackFades[i];
		const int len = f.kind == CrackFade::Kind::Store ? kStoreMs : kCloseMs;
		if (st->game.playMs - f.startMs >= len) {
			st->host->surface->DestroySurface(st->host->host, f.hostId);
			st->crackFades.erase(st->crackFades.begin() + i);
		}
		else ++i;
	}
}

void CrackView::Draw(DDState* st, int localId, const DrawContext* dc) {
	if (localId >= kSurfCrackFadeBase) {
		if (const CrackFade* f = FadeOf(st, localId)) DrawFade(st, *f, dc);
		return;
	}
	const uint32_t id = CrackIdOf(localId);
	const Crack* c = CrackSystem::Find(st->game.cracks, id);
	if (!c) return;
	CrackFx fx;
	fx.tick = st->flickerTick;
	fx.alpha = (CrackSystem::NextToBeReplaced(st->game.cracks) == id) ? 0.5f : 1.0f;   // 次に上書きされる亀裂は薄く
	if (IsSelectedId(st, id)) {
		SelectedFx(st, fx);
		fx.alpha = 1.0f;
	}
	// 生まれたばかり：細い線から開く。開き切る瞬間に一度だけ乱れる
	for (const CrackSurface& s : st->crackSurfs) {
		if (s.crackId != id || s.shownMs < 0) continue;
		const float t = (float)(st->game.playMs - s.shownMs) / kOpenMs;
		if (t >= 1.0f) break;
		const float e = Smooth01(t);
		fx.widen *= 0.05f + 0.95f * e;
		fx.tall *= 0.6f + 0.4f * e;
		fx.glow *= 0.4f + 1.2f * (1.0f - std::fabs(1.0f - 2.0f * t)) + 0.6f * e;
		fx.forceGlitch = t > 0.75f;
		fx.split = t > 0.75f ? 4 : -1;
		break;
	}
	Paint(st, *c, dc, dc->width / 2, dc->height / 2, fx);
}

void CrackView::Paint(DDState* st, const Crack& c, const DrawContext* dc, int cx, int cy, const CrackFx& fx) {
	const uint32_t id = c.id;
	const Look& lk = LookOf(st, c);
	const float a = fx.alpha;
	const uint32_t tick = fx.tick;
	const float widen = (std::max)(0.05f, fx.widen);   // 1 未満は閉じていく途中（戻る演出）
	const float tall = (std::max)(0.2f, fx.tall);

	const int rowH = (std::max)(1, (int)(lk.coreH / kRows * tall + 0.5f));
	const int coreH = rowH * kRows;
	const int top = cy - coreH / 2;
	// モヤの範囲（広がる時は一緒に大きくする）
	const int w = (int)(lk.w * (1.0f + (widen - 1.0f) * 0.5f));
	const int hgt = (int)(lk.h * tall);

	// モヤ：ゆっくり明滅（約3秒で1周）。亀裂ごとに位相をずらす
	const float phase = (float)((tick * (uint32_t)kFrameMs + (id * 997u) % 3000u) % 3000u) / 3000.0f;
	const float breath = 0.78f + 0.22f * std::sin(phase * 6.2831853f);
	Glow(st, dc, cx, cy, w, hgt, lk.edgeA, 0.30f * breath * a * fx.glow);
	Glow(st, dc, cx, cy, w * 6 / 10, hgt * 8 / 10, lk.edgeB, 0.20f * breath * a * fx.glow);

	// 走査線：モヤの真ん中の範囲にだけ、薄い横線
	for (int y = top - 6; y < top + coreH + 6; y += 3)
		Fill(dc, cx - w / 3, y, cx + w / 3, y + 1, 1.0f, 1.0f, 1.0f, 0.05f * a);

	// 形：太さと縦は広がりに合わせて伸ばす。横のガタつきも少し大きくする
	Row rows[kRows];
	Shape(id, lk, rows);
	const float offScale = (std::min)(widen, 4.0f);
	int maxHalf = 1;
	for (int r = 0; r < kRows; ++r) {
		rows[r].half = (std::max)(1, (int)(rows[r].half * widen + 0.5f));
		rows[r].off = (int)(rows[r].off * offScale);
		maxHalf = (std::max)(maxHalf, rows[r].half);
	}
	// 四角へ寄せる：上下の細い所も太くして、画面の四隅まで覆えるようにする
	if (fx.square > 0.0f) {
		const float q = (std::min)(1.0f, fx.square);
		for (int r = 0; r < kRows; ++r) {
			rows[r].half = (int)(rows[r].half + (maxHalf - rows[r].half) * q);
			rows[r].off = (int)(rows[r].off * (1.0f - q));
		}
	}
	bool glitch = false, prevGlitch = false;
	int shift[kRows], prevShift[kRows];
	Shifts(id, tick, glitch, shift);
	Shifts(id, tick - 1, prevGlitch, prevShift);
	if (fx.forceGlitch && !glitch) {
		glitch = true;
		for (int r = 0; r < kRows; ++r) shift[r] = (int)(CrackSystem::Mix(id * 7u + tick * 131u + (uint32_t)r * 17u) % 15) - 7;
	}
	for (int r = 0; r < kRows; ++r) {
		shift[r] = (int)(shift[r] * fx.slice);
		prevShift[r] = (int)(prevShift[r] * fx.slice);
	}
	const int split = (fx.split >= 0) ? fx.split : (glitch ? 3 : 0);

	// 残像：1つ前のコマを少し横にずらして薄く
	Core(dc, lk, rows, prevShift, cx + 2 + (int)(fx.slice - 1.0f), top, rowH, 0, (glitch ? 0.45f : 0.22f) * a, true, id, tick);

	// 枝：割れ目の途中から斜めに数段だけ伸びる（深いほど多い）
	for (int b = 0; b < lk.branches; ++b) {
		const uint32_t k = CrackSystem::Mix(id * 131u + (uint32_t)b * 17u);
		const int row = 3 + (int)(k % (uint32_t)(kRows - 6));
		const int dir = ((k >> 8) & 1) ? 1 : -1;
		int x = cx + rows[row].off + shift[row] + dir * rows[row].half / 2;
		int y = top + row * rowH;
		for (int step = 0; step < 3; ++step) {
			x += dir * (int)(5 * widen);
			y += rowH / 2 + 1;
			const int hw = (int)((2 - step / 2) * widen);
			Fill(dc, x - hw - 1, y, x + hw - 1, y + rowH / 2 + 1, lk.edgeA[0], lk.edgeA[1], lk.edgeA[2], 0.6f * a);
			Fill(dc, x - hw, y, x + hw, y + rowH / 2 + 1, 0.02f, 0.01f, 0.05f, 0.9f * a);
		}
	}

	// 割れ目の本体。横のずれの瞬間は色のずれも大きく開く
	Core(dc, lk, rows, shift, cx, top, rowH, split, a, false, id, tick);
	Depth(dc, lk, id, tick, rows, shift, cx, top, rowH, a);

	// 上下の端を色で閉じる（途中で切れて見えないように）
	{
		const int xt = cx + rows[0].off + shift[0];
		const int xb = cx + rows[kRows - 1].off + shift[kRows - 1];
		const int capW = kEdge + rows[0].half / 2;
		Fill(dc, xt - capW, top - 3, xt + capW, top + 1, lk.edgeA[0], lk.edgeA[1], lk.edgeA[2], kCapA * a);
		Fill(dc, xb - capW, top + coreH - 1, xb + capW, top + coreH + 3, lk.edgeB[0], lk.edgeB[1], lk.edgeB[2], kCapA * a);
	}

	// 砂嵐の点と、色の固まった小さな四角（コマごとに場所が変わる）
	const int noise = 5 + fx.extraNoise;
	for (int i = 0; i < noise; ++i) {
		const uint32_t k = CrackSystem::Mix(id * 911u + (uint32_t)i * 13u + tick * 29u);
		const int span = (std::max)(1, w * 2 / 3);
		const int sx = cx - w / 3 + (int)(k % (uint32_t)span);
		const int sy = top + (int)((k >> 10) % (uint32_t)coreH);
		if (i % 5 < 3) {
			const float v = 0.6f + (float)((k >> 20) % 40) / 100.0f;
			Fill(dc, sx, sy, sx + 2, sy + 2, v, v, v, 0.7f * a);
		}
		else {
			const float* col = ((k >> 28) & 1) ? lk.edgeA : lk.edgeB;
			const int bw = 3 + (int)((k >> 22) % 4);
			Fill(dc, sx, sy, sx + bw, sy + 3, col[0], col[1], col[2], 0.8f * a);
		}
	}
	// 深さは出さない。ダブルクリックで出す小窓で、呼び名で見せる
}

float CrackView::SelectAmount(const DDState* st) {
	if (!st->hasSelected) return 0.0f;
	const int len = st->dive.timings.selectMs;
	const double t = len > 0 ? (double)(st->game.playMs - st->selectStartMs) / len : 1.0;
	const float u = (float)(std::max)(0.0, (std::min)(1.0, t));
	return 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);   // 最初に速く開き、ゆっくり止まる
}

void CrackView::SelectedFx(const DDState* st, CrackFx& fx) {
	const float u = SelectAmount(st);
	fx.widen = 1.0f + (kSelWiden - 1.0f) * u;
	fx.tall = 1.0f + (kSelTall - 1.0f) * u;
	fx.glow = 1.0f + (kSelGlow - 1.0f) * u;
	fx.slice = 1.0f + (kSelSlice - 1.0f) * u;
	fx.extraNoise = (int)(3 * u);
	fx.forceGlitch = (fx.tick % 6u) == 0;   // ふだんより乱れが多い
	if (u >= 1.0f) fx.split = (fx.tick % 6u) == 0 ? 4 : 1;   // 色のずれが少し開いたまま
}

void CrackView::Select(DDState* st, uint32_t id) {
	if (st->hasSelected && st->selectedCrackId != id) Deselect(st);
	DDAdvanceTime(st);
	st->hasSelected = true;
	st->selectedCrackId = id;
	st->selectStartMs = st->game.playMs;
	for (const CrackSurface& s : st->crackSurfs) {
		if (s.crackId != id) continue;
		if (const Crack* c = CrackSystem::Find(st->game.cracks, id)) {
			st->host->surface->MoveSurface(st->host->host, s.hostId, PlacementFor(st, *c));
			st->host->surface->BringToFront(st->host->host, s.hostId);
		}
	}
	CrackCard::Show(st, id);
	DDLog(L"desktop", L"亀裂を選んだ（小窓から入る・もう一度ダブルクリックでも入る）");
}

void CrackView::Deselect(DDState* st) {
	if (!st->hasSelected) return;
	const uint32_t id = st->selectedCrackId;
	st->hasSelected = false;
	CrackCard::Hide(st);
	for (const CrackSurface& s : st->crackSurfs) {
		if (s.crackId != id) continue;
		if (const Crack* c = CrackSystem::Find(st->game.cracks, id))
			st->host->surface->MoveSurface(st->host->host, s.hostId, PlacementFor(st, *c));
	}
}

bool CrackView::IsSelected(const DDState* st, uint32_t id) { return IsSelectedId(st, id); }

int CrackView::TierOf(const DDState* st, const Crack& c) { return ::TierOf(st->crackRules, c.depth); }

std::string CrackView::Code(const DDState* st, const Crack& c) {
	// 頭は「◇」（美咲フォントの # は読みにくく、★☆ はレア度の印に使うため）。英字は小文字。
	// 見間違えやすい字（0 と o、1 と l、9 と g、2 と z）と、美咲フォントで読みにくい記号（% & @ #）は使わない。
	// 記号はたまに1文字だけ混ぜる
	static const char kAlnum[] = "abcdefhijkmnpqrstuvwxy2345678";
	static const char kSymbols[] = "!$*+=?/";
	uint32_t h = CrackSystem::Mix(c.id * 2654435761u ^ st->game.cracks.seed);
	std::string s = "◇";
	const int symbolAt = (h & 3u) == 0 ? (int)((h >> 2) % 4u) : -1;   // 4つに1つの亀裂だけ、記号が1文字入る
	for (int i = 0; i < 4; ++i) {
		h = CrackSystem::Mix(h + 0x9E3779B9u);
		s += (i == symbolAt) ? kSymbols[h % (sizeof(kSymbols) - 1)] : kAlnum[h % (sizeof(kAlnum) - 1)];
	}
	return s;
}

const char* CrackView::DepthName(const DDState* st, const Crack& c) {
	// 浅い → 深い。亀裂の見た目（割れ方）で呼ぶ
	static const char* const kNames[kTierCount] = { "ひび", "裂け目", "断層", "深層", "底なし" };
	return kNames[::TierOf(st->crackRules, c.depth)];
}

int CrackView::UpdateSelection(DDState* st) {
	if (!st->hasSelected) return -1;
	const TransitionTimings& m = st->dive.timings;
	const int64_t since = st->game.playMs - st->selectStartMs;
	// 小窓を出している間は時間切れにしない（閉じるのは小窓の操作か、亀裂が消えた時）
	// 端末の準備の画面で見ている間も同じ
	const bool timedOut = !CrackCard::IsOpen(st) && !Terminal::IsPrepFor(st, st->selectedCrackId)
		&& since >= (int64_t)m.selectMs + m.selectHoldMs;
	if (!CrackSystem::Find(st->game.cracks, st->selectedCrackId) || timedOut) {
		Deselect(st);
		DDLog(L"desktop", L"選んだ亀裂を元に戻した");
		return -1;
	}
	if (since < m.selectMs) return 16;   // 広がっている間だけ滑らかに
	return (int)((int64_t)m.selectMs + m.selectHoldMs - since);
}

bool CrackView::ScreenRect(DDState* st, const Crack& c, RECT& out) {
	const Placement p = PlacementFor(st, c);
	out = RECT{ p.offX, p.offY, p.offX + p.w, p.offY + p.h };   // 亀裂は左上基準で置いている
	return true;
}

float CrackView::EdgeBlend(const DDState* st, const Crack& c) { return LookOf(st, c).blend; }

void CrackView::RarityColors(DDState* st, int rarity, float a[3], float b[3]) {
	Crack c;
	c.active = true;
	const int span = (std::max)(1, st->crackRules.depthMax - st->crackRules.depthMin + 1);
	const int r = (std::max)(1, (std::min)(5, rarity));
	c.depth = st->crackRules.depthMin + ((r - 1) * span + span / 2) / 5;
	LookColors(st, c, a, b);
}

void CrackView::LookColors(DDState* st, const Crack& c, float a[3], float b[3]) {
	const Look& lk = LookOf(st, c);
	for (int i = 0; i < 3; ++i) { a[i] = lk.edgeA[i]; b[i] = lk.edgeB[i]; }
}

bool CrackView::OnMouseDown(DDState* st, uint32_t& doubleClicked) {
	// カーソルの下で一番手前にある亀裂（隠れている所は基盤が 0 を返す）
	uint32_t hit = 0;
	bool any = false;
	for (const CrackSurface& s : st->crackSurfs) {
		if (st->host->surface->IsTopmostAt(st->host->host, s.hostId)) { hit = s.crackId; any = true; break; }
	}
	if (!any) { st->lastClickCrack = 0; st->hasLastClick = false; return false; }

	const unsigned long long now = GetTickCount64();
	const bool dbl = st->hasLastClick && st->lastClickCrack == hit &&
		now - st->lastClickTick <= (unsigned long long)GetDoubleClickTime();
	if (dbl) {
		st->hasLastClick = false;   // 3回目のクリックで、もう一度ダブルクリックにならないように
		doubleClicked = hit;
		return true;
	}
	st->hasLastClick = true;
	st->lastClickCrack = hit;
	st->lastClickTick = now;
	return false;
}

void CrackView::DrawFade(DDState* st, const CrackFade& f, const DrawContext* dc) {
	const int len = f.kind == CrackFade::Kind::Store ? kStoreMs : kCloseMs;
	const float t = (std::max)(0.0f, (std::min)(1.0f, (float)(st->game.playMs - f.startMs) / len));
	const Look& lk = LookOf(st, f.crack);
	// 演出のサーフェスの中での、元の亀裂の真ん中
	const int cx = (f.from.left + f.from.right) / 2 - f.area.left;
	const int cy = (f.from.top + f.from.bottom) / 2 - f.area.top;
	const uint32_t tick = (uint32_t)(st->game.playMs / 40);

	if (f.kind == CrackFade::Kind::Close) {
		// 閉じて消える：細くなりながら乱れ、閉じた瞬間に縦の光が走る
		if (t < 0.75f) {
			const float e = Smooth01(t / 0.75f);
			CrackFx fx;
			fx.tick = tick;
			fx.widen = 1.0f - 0.95f * e;
			fx.tall = 1.0f - 0.35f * e;
			fx.glow = 1.0f + 0.8f * (1.0f - e);
			fx.alpha = 1.0f - 0.3f * e;
			fx.forceGlitch = (tick % 3u) == 0;
			fx.split = 1 + (int)(4.0f * (1.0f - e));
			Paint(st, f.crack, dc, cx, cy, fx);
		}
		const float flash = t < 0.65f ? 0.0f : (t < 0.75f ? (t - 0.65f) / 0.1f : 1.0f - (t - 0.75f) / 0.25f);
		if (flash > 0.0f) {
			const int h = (int)(lk.coreH * (0.4f + 0.3f * flash));
			Fill(dc, cx - 1, cy - h, cx + 1, cy + h, 1.0f, 1.0f, 1.0f, flash);
			Glow(st, dc, cx, cy, 40, h * 3, lk.edgeA, 0.6f * flash);
		}
		return;
	}

	// 取り置きへしまわれる：割れ目が縮んで光る四角（データの塊）になり、しまわれる先へ飛んで消える
	const float tx = (float)(f.target.x - f.area.left), ty = (float)(f.target.y - f.area.top);
	if (t < 0.35f) {
		const float e = Smooth01(t / 0.35f);
		CrackFx fx;
		fx.tick = tick;
		fx.widen = 1.0f - 0.7f * e;
		fx.tall = 1.0f - 0.75f * e;
		fx.glow = 1.0f + 1.5f * e;
		fx.forceGlitch = (tick % 2u) == 0;
		fx.split = 2;
		Paint(st, f.crack, dc, cx, cy, fx);
		// 縮むほど、真ん中に塊が現れる
		const int b = (int)(4 + 8 * e);
		Fill(dc, cx - b, cy - b, cx + b, cy + b, lk.edgeA[0], lk.edgeA[1], lk.edgeA[2], 0.8f * e);
		return;
	}
	if (t < 0.88f) {
		// 弧を描いて飛ぶ。少し前の位置を残像として残す
		const float u = (t - 0.35f) / 0.53f;
		auto posAt = [&](float v, float& x, float& y) {
			const float e = v * v * (3.0f - 2.0f * v);
			const float mx = (cx + tx) * 0.5f, my = (std::min)((float)cy, ty) - 120.0f;   // 上へ膨らむ
			const float a = 1.0f - e;
			x = a * a * cx + 2 * a * e * mx + e * e * tx;
			y = a * a * cy + 2 * a * e * my + e * e * ty;
		};
		for (int k = 4; k >= 0; --k) {
			const float v = (std::max)(0.0f, u - k * 0.06f);
			float x, y;
			posAt(v, x, y);
			const int b = (int)(10 - 6 * u) - k;
			if (b <= 0) continue;
			const float a = k == 0 ? 1.0f : 0.5f / (k + 1);
			Fill(dc, (int)x - b, (int)y - b, (int)x + b, (int)y + b, lk.edgeB[0], lk.edgeB[1], lk.edgeB[2], 0.7f * a);
			Fill(dc, (int)x - b + 2, (int)y - b + 2, (int)x + b - 2, (int)y + b - 2, 1.0f, 1.0f, 1.0f, 0.9f * a);
			if (k == 0) Glow(st, dc, (int)x, (int)y, 60, 60, lk.edgeA, 0.6f);
		}
		return;
	}
	// 着いた所で一度光って消える
	const float u = (t - 0.88f) / 0.12f;
	Glow(st, dc, (int)tx, (int)ty, (int)(40 + 80 * u), (int)(40 + 80 * u), lk.edgeA, 0.7f * (1.0f - u));
	Fill(dc, (int)tx - 3, (int)ty - 3, (int)tx + 3, (int)ty + 3, 1.0f, 1.0f, 1.0f, 1.0f - u);
}

int CrackView::HitTest(DDState*, int localId, const HitTestContext* hc) {
	if (localId >= kSurfCrackFadeBase) return 0;   // 消えていく演出はクリックを拾わない
	// 真ん中の割れ目だけ拾う。周り（モヤ）は素通し（下のアイコンを触れるように）
	const int l = hc->width * 35 / 100, r = hc->width * 65 / 100;
	const int t = hc->height * 15 / 100, b = hc->height * 85 / 100;
	return (hc->lx >= l && hc->lx <= r && hc->ly >= t && hc->ly <= b) ? 1 : 0;
}

int CrackView::FlickerIntervalMs(const DDState* st) {
	// 消える・開く演出の間は滑らかに
	if (!st->crackFades.empty()) return 16;
	for (const CrackSurface& s : st->crackSurfs)
		if (s.shownMs >= 0 && st->game.playMs - s.shownMs < kOpenMs) return 16;
	return st->crackSurfs.empty() ? -1 : kFrameMs;
}
