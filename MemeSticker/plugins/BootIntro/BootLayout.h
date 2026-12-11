// ============================================================
//  BootLayout — ステッカーの並べ方（どこに・どの大きさで・いつ貼るか）を決める
//
//  決まった乱数と、今の画面の大きさから、起動のたびに作り直す。
//  同じ画面なら毎回同じ並びになり、解像度やモニターが変わっても自動で敷き詰め直す
//  （数百枚でも数ミリ秒なので、保存しておく必要がない）。
//
//  並べ方：
//    1. 最初の数枚 … boot.json で「いつ・どこへ・大きさ・画像・貼り方」を1枚ずつ指定
//    2. ランダム   … 空いている所を優先して置く（候補を何か所か試し、一番覆われていない所）
//    3. 隙間埋め   … まだ覆われていないマスへ置き、下が透けなくなるまで続ける
//  画像の読み込みや描画は知らない（画像は番号と「どれだけ覆えるか」だけで扱う）。
// ============================================================
#pragma once
#include <vector>
#include <cstdint>
#include <cmath>
#include <algorithm>

namespace boot {

	// 貼り方
	enum class Enter { Normal, Hover, Slide, Slam };

	// 貼り付くまでの秒数（貼り方ごと）
	inline float ContactTime(Enter e) {
		switch (e) {
		case Enter::Hover: return 0.66f;   // 近づいて、ためてから貼る
		case Enter::Slide: return 0.32f;   // 横から滑り込む
		case Enter::Slam:  return 0.22f;   // 高い所から勢いよく落ちる
		default:           return 0.11f;
		}
	}

	// 決まった並びを作るための乱数（同じ種なら同じ数が並ぶ）
	struct Rng {
		uint32_t a;
		explicit Rng(uint32_t seed) : a(seed) {}
		float Next() {   // 0〜1
			a += 0x6D2B79F5u;
			uint32_t t = a;
			t = (t ^ (t >> 15)) * (t | 1u);
			t = (t + ((t ^ (t >> 7)) * (t | 61u))) ^ t;
			return (float)((t ^ (t >> 14)) / 4294967296.0);
		}
	};

	// 1枚のステッカー。座標・大きさは画面のピクセル
	struct Sticker {
		int   image = 0;         // 画像の番号（呼び出し側の一覧の添字）
		float x = 0, y = 0;      // 中心
		float size = 0;          // 長い辺の長さ
		float rot = 0;           // 貼った後の傾き（ラジアン）
		float er = 0;            // 貼る途中の余分な傾き（貼り付きながら戻る）
		float rnd = 0;           // 1枚ごとのばらつき（音の高さ・揺れ）
		float t = 0;             // 貼り始める時刻（秒）
		float z = 1;             // 奥行き（潜る時に使う。小さいほど手前）
		Enter enter = Enter::Normal;
		bool  first = false;     // 最初の数枚か
		float fromX = 1, fromY = 0;   // slide で来る向き（来る元の方向。右から来るなら 1,0）
	};

	// 最初の数枚の指定（boot.json の first）
	struct FirstSpec {
		int   image = 0;
		float at = 0;            // 秒
		float x = 0.5f, y = 0.5f;// 画面の割合（0〜1）
		float size = 200;        // 基準の画面（高さ900）での大きさ
		Enter enter = Enter::Normal;
		float fromX = 1, fromY = 0;   // slide で来る元の方向（right=1,0 / left=-1,0 / top=0,-1 / bottom=0,1）
	};

	struct LayoutInput {
		int   screenW = 1920, screenH = 1080;
		uint32_t seed = 1;
		int   randomCount = 150;          // ランダムで置く枚数（この後に隙間埋めが足される）
		float rotRange = 0.24f;           // 傾きのばらつき（ラジアン）
		std::vector<FirstSpec> first;
		std::vector<int>   pool;          // ランダムで使う画像
		std::vector<int>   gapPool;       // 隙間埋めに使う画像（丸や四角など、よく覆える物）
		std::vector<float> cover;         // 画像ごとの「覆える半径 ÷ 大きさ」
		std::vector<int>   look;          // 画像ごとの見た目の仲間(同じ値の物は似て見える)
		int   maxCount = 560;             // 置く枚数の上限（重さの上限）
	};

	// 時刻の区切り（秒）。手動起動のフルの流れ
	struct Timeline {
		float burst = 3.8f;      // びっしり貼り始める
		float burstLen = 2.3f;   // びっしりになるまで
		float logo = 0;          // ロゴを貼る
		float leave = 0;         // 潜り始める
		float dive = 2.05f;      // 潜る長さ
		float end = 0;           // 終わり
	};

	inline Timeline MakeTimeline() {
		Timeline tl;
		tl.logo = tl.burst + tl.burstLen + 0.4f;
		tl.leave = tl.logo + 1.9f;
		tl.end = tl.leave + tl.dive + 0.5f;
		return tl;
	}

	// 並べ方を作る。fillCount に隙間埋めで足した枚数を返す
	inline std::vector<Sticker> BuildLayout(const LayoutInput& in, const Timeline& tl, int* fillCount = nullptr)
	{
		std::vector<Sticker> out;
		const float W = (float)in.screenW, H = (float)in.screenH;
		const float k = H / 900.0f;   // 基準の画面（高さ900）からの倍率
		Rng R(in.seed * 7919u + (uint32_t)in.screenW * 31u + (uint32_t)in.screenH);

		// 覆われ具合のマス目。マスの中心がステッカーの内側の円に入ったら覆われた扱い。
		// マスが粗いと、マスとマスの間に細い隙間が残るので細かくする（高さ900の画面で10px）
		const float cell = 10.0f * k;
		const int cols = (int)std::ceil(W / cell), rows = (int)std::ceil(H / cell);
		std::vector<uint8_t> cov((size_t)cols * rows, 0);
		auto range = [&](float c, float r, int n, int& a, int& b) {
			a = std::max(0, (int)std::floor((c - r) / cell));
			b = std::min(n - 1, (int)std::floor((c + r) / cell));
		};
		auto mark = [&](float x, float y, float r) {
			int i0, i1, j0, j1; range(x, r, cols, i0, i1); range(y, r, rows, j0, j1);
			for (int j = j0; j <= j1; ++j) for (int i = i0; i <= i1; ++i) {
				const float dx = i * cell + cell / 2 - x, dy = j * cell + cell / 2 - y;
				uint8_t& c = cov[(size_t)j * cols + i];
				if (dx * dx + dy * dy < r * r && c < 255) ++c;
			}
		};
		auto score = [&](float x, float y, float r) {
			int i0, i1, j0, j1; range(x, r, cols, i0, i1); range(y, r, rows, j0, j1);
			float s = 0; int m = 0;
			for (int j = j0; j <= j1; ++j) for (int i = i0; i <= i1; ++i) { s += cov[(size_t)j * cols + i]; ++m; }
			return m ? s / m : 0.0f;
		};
		auto coverOf = [&](int img) { return (img >= 0 && img < (int)in.cover.size()) ? in.cover[img] : 0.42f; };
		auto add = [&](int img, float x, float y, float size) {
			mark(x, y, size * coverOf(img));
			Sticker s;
			s.image = img; s.x = x; s.y = y; s.size = size;
			s.rot = (R.Next() * 2 - 1) * in.rotRange;
			s.er = (R.Next() < 0.5f ? -1.0f : 1.0f) * (0.08f + R.Next() * 0.12f);
			s.rnd = R.Next();
			out.push_back(s);
		};

		// 1. 最初の数枚
		for (const FirstSpec& f : in.first) {
			add(f.image, f.x * W, f.y * H, f.size * k);
			out.back().enter = f.enter;
			out.back().fromX = f.fromX; out.back().fromY = f.fromY;
			out.back().t = f.at;
			out.back().first = true;
		}
		const int firstCount = (int)out.size();

		// 近くに似た物が無い画像を選ぶ。同じ物や同じ色が固まると、ランダムでも偏って見えるため。
		// 候補をいくつか引き、一番近くにある同じ画像・同じ仲間が一番遠い物にする
		auto lookOf = [&](int img) { return (img >= 0 && img < (int)in.look.size()) ? in.look[img] : img; };
		auto pick = [&](const std::vector<int>& p, float x, float y) {
			if (p.empty()) return 0;
			int best = p[0];
			float bestD = -1;
			for (int c = 0; c < 8; ++c) {
				const int img = p[(size_t)(R.Next() * p.size()) % p.size()];
				float d = 1e9f;
				for (const Sticker& s : out) {
					// 同じ仲間(色が同じで形が違う物など)は、同じ画像より少し近くまで許す
					const float w = s.image == img ? 1.0f : (lookOf(s.image) == lookOf(img) ? 1.5f : 0.0f);
					if (w > 0) d = std::min(d, std::hypot(s.x - x, s.y - y) * w);
				}
				if (d > bestD) { bestD = d; best = img; }
			}
			return best;
		};

		// 2. ランダム：候補を16か所試して、一番覆われていない所へ。後ほど少し小さく
		if (!in.pool.empty()) {
			for (int i = 0; i < in.randomCount && (int)out.size() < in.maxCount; ++i) {
				const float size = (100.0f + R.Next() * (135.0f - 55.0f * ((float)i / in.randomCount))) * k;
				float best = 1e9f, bx = 0, by = 0;
				for (int c = 0; c < 16; ++c) {
					const float cx = -30 * k + R.Next() * (W + 60 * k), cy = -30 * k + R.Next() * (H + 60 * k);
					const float s = score(cx, cy, size * 0.45f);
					if (s < best) { best = s; bx = cx; by = cy; }
				}
				add(pick(in.pool, bx, by), bx, by, size);
			}
		}

		// 3. 隙間埋め：覆われていないマスを混ぜた順に見て、まだ空いていれば置く
		int fill = 0;
		const std::vector<int>& gp = in.gapPool.empty() ? in.pool : in.gapPool;
		if (!gp.empty()) {
			std::vector<int> holes;
			for (int q = 0; q < (int)cov.size(); ++q) if (!cov[q]) holes.push_back(q);
			for (int q = (int)holes.size() - 1; q > 0; --q) {
				const int j = (int)(R.Next() * (q + 1)) % (q + 1);
				std::swap(holes[q], holes[j]);
			}
			for (int q : holes) {
				if (cov[q] || (int)out.size() >= in.maxCount) continue;
				const float x = (q % cols) * cell + cell / 2 + (R.Next() - 0.5f) * 20 * k;
				const float y = (q / cols) * cell + cell / 2 + (R.Next() - 0.5f) * 20 * k;
				add(pick(gp, x, y), x, y, (95.0f + R.Next() * 50.0f) * k);
				++fill;
			}
		}
		if (fillCount) *fillCount = fill;

		// 時刻：最初の数枚の後、だんだん間隔を詰めてびっしりへ
		const int m = (int)out.size() - firstCount;
		for (int i = firstCount; i < (int)out.size(); ++i)
			out[i].t = tl.burst + tl.burstLen * std::sqrt((float)(i - firstCount + 1) / std::max(1, m));

		// 奥行き：後から貼った物ほど手前（潜る時に先に通り過ぎる）
		for (int i = 0; i < (int)out.size(); ++i)
			out[i].z = 1.05f + (1.0f - (float)i / out.size()) * 1.3f + out[i].rnd * 0.15f;
		return out;
	}

} // namespace boot
