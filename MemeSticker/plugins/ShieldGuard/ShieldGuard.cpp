// ============================================================
//  ShieldGuard（シールド）— キーかパッドで遊ぶ、待ち時間つぶしのミニゲーム
//
//  真ん中のコアを、上下左右から飛んでくる弾から盾で守る。
//    ・矢印キーか WASD で、盾をその向きへ回す（押した瞬間に向く）。パッドなら十字キーかスティック
//    ・盾で受けると連続（コンボ）が1つ増える。コアに当たったら連続が0に戻るだけで、ゲームは止まらない
//    ・一番長かった連続を best.bin に残す（鍵つきのバイナリ。数字を書き換えると読めなくなる）
//  ビルドや読み込みを待っている間に、集中していれば好きなだけ続けられる物にする。
//  なので「反射神経の限界まで速くして必ず終わらせる」のではなく：
//    ・速さと間は、連続 kRampCombo で「ええ感じの速さ」に達したら、そこで止める
//    ・その先は、間を詰めるのではなく、フェイントの弾を混ぜて「集中を切らさないこと」を求める
//        10〜 二連（同じ向きから続けて2つ）
//        20〜 曲がる（途中で止まって光り、隣の向きへ回り込む）
//        35〜 緩急（ゆっくり来て、途中で速くなる）
//        50〜 消える（途中の一部が見えない。通り道の光も消える）
//    ・外したら、飛んでいる弾は全部砕けて、少し間を置いて連続0の速さから出直す（ミスが続いても止まらない）
//
//  続けることへのご褒美：
//    受けるたびに音の高さが音階で上がる・連続の数字が跳ねる・欠片が連続に応じて増える
//    10ごとに「N COMBO!」・和音・コアから広がる輪・連続の色が変わる（白→水→緑→金→桃）
//    一番長い連続を超えた時に「NEW BEST」
//  外した時：赤く光る・揺れる・低い音・「MISS」。止めずにそのまま続く
//
//  画面はオーバーレイの小さな窓1枚。キーはこの窓が前面の時だけ届くので、
//  前面でなくなったら（他のアプリを触った）止めて「クリックで再開」を出す。
//  基盤の描画は四角と画像と文字だけなので、丸は横線を積んで描く。
//  音は data/assets/se/ の WAV（block0〜9・combo・miss・turn・start）。
// ============================================================
#include "Plugin.h"
#include "InputState.h"
#include "BinaryData.h"
#include "PluginData.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
	const int kWin = 0;   // 窓のサーフェス番号

	// 窓の大きさ。上に連続の帯、下に正方形の場
	const int kW = 320;
	const int kHeadH = 46;
	const int kField = 320;
	const int kH = kHeadH + kField;
	const int kCx = kW / 2;
	const int kCy = kHeadH + kField / 2;

	// コア・盾・弾
	const int   kCoreR = 15;
	const int   kShieldDist = 34;        // コアの中心から盾の中心まで
	const int   kShieldLen = 56;         // 盾の長さ（向きに直角）
	const int   kShieldThick = 8;
	const int   kBulletSize = 9;
	const float kSpawnDist = 152.0f;     // 弾が出る所（場の端）
	const float kShieldFace = kShieldDist + kShieldThick * 0.5f + kBulletSize * 0.5f;   // 盾に当たる距離

	// 速さと間。連続 kRampCombo まで上げて、そこで止める（それ以上は詰めない＝人の反応で追いつける）
	const int   kRampCombo = 20;
	const float kSpeedStart = 130.0f;    // px/秒
	const float kSpeedTop = 250.0f;
	const float kGapStart = 0.90f;       // 盾に着く時刻の間（秒）
	const float kGapTop = 0.42f;
	const float kGapSameDir = 0.28f;     // 同じ向きから続く時（盾を動かさなくてよいので詰めてよい）
	const float kGapDouble = 0.20f;      // 二連の2つ目
	const float kRestartWait = 1.0f;     // 外した後、次の弾が盾に着くまで

	// フェイントが出始める連続と、動きの決まり
	const int   kDoubleFrom = 10;
	const int   kSwitchFrom = 20;
	const int   kStutterFrom = 35;
	const int   kGhostFrom = 50;
	const float kSwitchAt = 122.0f;      // 曲がる弾が止まる距離
	const float kSwitchWarn = 0.18f;     // 止まって光る時間
	const float kSwitchSlide = 0.12f;    // 隣の向きへ回り込む時間
	const float kStutterAt = 92.0f;      // 緩急の弾が速くなる距離
	const float kStutterSlow = 0.55f;
	const float kStutterFast = 1.55f;
	const float kGhostFar = 118.0f;      // 消える区間（この間は見えない）
	const float kGhostNear = 78.0f;

	// 演出の長さ（秒）
	const float kFlashTime = 0.09f;
	const float kMissTime = 0.45f;
	const float kBannerTime = 1.1f;
	const float kBumpTime = 0.10f;
	const int   kNotes = 10;             // 受けた音の音階の数（block0〜9）

	enum Dir { kUp = 0, kRight = 1, kDown = 2, kLeft = 3 };
	const int kDx[4] = { 0, 1, 0, -1 };
	const int kDy[4] = { -1, 0, 1, 0 };

	enum Kind { kNormal, kSwitch, kStutter, kGhost };

	struct Color { float r, g, b, a; };
	const Color kInk{ 1.0f, 1.0f, 1.0f, 1.0f };
	const Color kDim{ 0.55f, 0.58f, 0.64f, 1.0f };
	const Color kAccent{ 0.35f, 0.80f, 0.98f, 1.0f };
	const Color kDanger{ 1.0f, 0.38f, 0.38f, 1.0f };
	const Color kGold{ 1.0f, 0.82f, 0.30f, 1.0f };
	const Color kFeint{ 0.78f, 0.55f, 1.0f, 1.0f };   // 曲がる弾の予告

	// 連続の色（10ごとに変わる。どこまで来たかを色で伝える）
	Color ComboColor(int combo) {
		if (combo >= 50) return Color{ 1.0f, 0.50f, 0.85f, 1.0f };
		if (combo >= 35) return kGold;
		if (combo >= 20) return Color{ 0.45f, 0.95f, 0.55f, 1.0f };
		if (combo >= 10) return kAccent;
		return kInk;
	}

	std::wstring ToWide(const std::string& s) {
		if (s.empty()) return std::wstring();
		const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
		std::wstring w((size_t)n, L'\0');
		MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
		return w;
	}

	struct Bullet {
		Kind  kind = kNormal;
		int   dir = kUp;           // 今いる通り道
		int   toDir = kUp;         // 曲がる弾の行き先
		float dist = kSpawnDist;   // コアの中心からの距離
		float speed = kSpeedStart;
		int   stage = 0;           // 曲がる弾：0=近づく 1=止まって光る 2=回り込む 3=近づく
		float stageTime = 0.0f;
	};

	// 次に出す弾（出す時刻を決めるため、種類と向きを先に決めておく）
	struct Plan {
		Kind  kind = kNormal;
		int   dir = kUp;           // 出る向き
		int   toDir = kUp;         // 盾に着く向き（曲がる弾以外は dir と同じ）
		float speed = kSpeedStart;
		bool  doubleNext = false;  // 二連の1つ目（次を同じ向きで詰めて出す）
	};

	struct Shard {   // 受けた時・外した時に飛ぶ欠片
		float x, y, vx, vy, life, maxLife;
		Color c;
	};

	struct Popup {   // 浮いて消える文字
		float x, y, life, maxLife;
		std::string text;
		Color c;
	};

	struct Ring {    // 10ごとにコアから広がる輪
		float life;
		Color c;
	};

	struct ShieldState {
		const HostApi* host = nullptr;
		int surfaceId = 0;
		InputState input;
		std::string dir;            // 保存データの置き場所（user\data\ShieldGuard）

		bool  started = false;      // 最初の説明を閉じたか
		bool  paused = false;       // 窓が前面でない間は止める
		int   shield = kUp;
		int   prevShield = kUp;
		float turnFx = 0.0f;        // 回した直後の残像（1→0）
		std::vector<Bullet> bullets;
		std::vector<Shard>  shards;
		std::vector<Popup>  popups;
		std::vector<Ring>   rings;

		int   combo = 0;
		int   best = 0;
		bool  bestDirty = false;    // まだ best.bin に書いていない
		bool  oldBestToDelete = false;   // 前の版の best.txt から引き継いだ（書けたら消す）
		bool  passedBest = false;   // この連続で best を超えた（「NEW BEST」は1回だけ）
		float time = 0.0f;          // 遊んだ時間（止まっている間は進まない）
		float nextArrive = 0.0f;    // 次の弾が盾に着く時刻
		Plan  next;
		bool  hasNext = false;
		int   lastArriveDir = -1;

		float flash = 0.0f;         // 盾が光る残り
		float shake = 0.0f;         // 揺れの強さ（px）
		float miss = 0.0f;          // 外した時の赤い光の残り
		float banner = 0.0f;        // 「N COMBO!」の残り
		std::string bannerText;
		Color bannerColor = kGold;
		float bump = 0.0f;          // 連続の数字が跳ねる残り
		float realTime = 0.0f;      // 演出用（止まっていても進む）
		unsigned rng = 1;

		// 文字の大きさ（0 = 基盤の文字）
		int fontBig = 0, fontHuge = 0, fontTitle = 0;
		// 音
		int seBlock[kNotes] = {};
		int seCombo = 0, seMiss = 0, seTurn = 0, seStart = 0, seBest = 0;

		// パッド
		bool  padSeen = false;      // パッドがつながっている（説明の文を替える）
		unsigned int padButtons = 0;   // 前のフレームのボタン（押した瞬間を見るため）
		int   padStickDir = -1;     // スティックで向いている向き（-1＝倒していない）
	};

	// --- 乱数（xorshift）--------------------------------------------------
	unsigned NextRand(ShieldState* st) {
		unsigned x = st->rng;
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		st->rng = x ? x : 1u;
		return st->rng;
	}
	float Rand01(ShieldState* st) { return (NextRand(st) & 0xFFFF) / 65535.0f; }

	void Play(ShieldState* st, int se) {
		if (se > 0 && st->host->audio->PlaySE) st->host->audio->PlaySE(st->host->host, se);
	}

	// --- 一番長かった連続の保存 -----------------------------------------------
	// 鍵つきのバイナリで書く。文字で書くとメモ帳で数字を変えられるので、検査用の値に鍵を混ぜ、
	// 中身を変えたら読めない（0 からになる）ようにする。鍵は DLL の中にあるので、解析されれば
	// 破れる。「手軽な書き換え」を防ぐ物（BinaryData.h）。
	const char* kBestMagic = "SGBS";
	const char* kBestKey = "ShieldGuard/best/2f9c71";
	const uint32_t kBestVersion = 1;

	std::wstring BestPath(ShieldState* st) { return ToWide(st->dir + "\\best.bin"); }
	std::wstring OldBestPath(ShieldState* st) { return ToWide(st->dir + "\\best.txt"); }

	bool ReadAll(const std::wstring& path, std::vector<uint8_t>& out) {
		FILE* f = nullptr;
		if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
		uint8_t buf[256];
		size_t n = 0;
		out.clear();
		while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && out.size() < 65536) out.insert(out.end(), buf, buf + n);
		fclose(f);
		return true;
	}

	void LoadBest(ShieldState* st) {
		st->best = 0;
		std::vector<uint8_t> bytes;
		const std::wstring path = BestPath(st);
		if (ReadAll(path, bytes)) {
			BinReader r;
			if (r.Parse(bytes.data(), bytes.size(), kBestMagic, kBestKey) == BinReader::kOk) {
				const int v = r.GetInt("best");
				if (v > 0 && v < 1000000) st->best = v;
			}
			else {
				// 壊れた・書き換えられた。0 から始める。元の物は消さずに残す（後で何があったか見られるように）
				MoveFileExW(path.c_str(), (path + L".broken").c_str(), MOVEFILE_REPLACE_EXISTING);
			}
			return;
		}
		// 前の版は best.txt に文字で書いていた。1回だけ引き継ぎ、best.bin に書けたら消す
		FILE* f = nullptr;
		if (_wfopen_s(&f, OldBestPath(st).c_str(), L"rb") != 0 || !f) return;
		int v = 0;
		if (fscanf_s(f, "%d", &v) == 1 && v > 0 && v < 1000000) {
			st->best = v;
			st->bestDirty = true;
		}
		fclose(f);
		st->oldBestToDelete = true;
	}

	void SaveBest(ShieldState* st) {
		if (!st->bestDirty && !st->oldBestToDelete) return;
		BinWriter w;
		w.Int("best", st->best);
		const std::vector<uint8_t> bytes = w.Result(kBestMagic, kBestVersion, kBestKey);
		// 一時ファイルに書いてから差し替える（書いている途中で落ちても、前の記録が残る）
		const std::wstring path = BestPath(st), tmp = path + L".tmp";
		FILE* f = nullptr;
		if (_wfopen_s(&f, tmp.c_str(), L"wb") != 0 || !f) return;
		const bool written = fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
		fclose(f);
		if (!written || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			DeleteFileW(tmp.c_str());
			return;
		}
		st->bestDirty = false;
		if (st->oldBestToDelete) {
			DeleteFileW(OldBestPath(st).c_str());
			st->oldBestToDelete = false;
		}
	}

	// --- 難しさ -----------------------------------------------------------
	// 連続から、速さと間を決める。kRampCombo で頭打ち
	float Ramp(const ShieldState* st) {
		const float t = (float)st->combo / (float)kRampCombo;
		return t < 1.0f ? t : 1.0f;
	}
	float SpeedNow(const ShieldState* st) { return kSpeedStart + (kSpeedTop - kSpeedStart) * Ramp(st); }
	float GapNow(const ShieldState* st) { return kGapStart + (kGapTop - kGapStart) * Ramp(st); }

	// フェイントの出やすさ（出始めは少なく、連続が伸びるほど少しずつ増やす。上限あり）
	float FeintChance(int combo, int from) {
		if (combo < from) return 0.0f;
		const float c = 0.10f + 0.01f * (float)(combo - from);
		return c < 0.30f ? c : 0.30f;
	}

	// 出てから盾に着くまでの時間（種類ごと）
	float TravelTime(const Plan& p) {
		const float v = p.speed;
		switch (p.kind) {
		case kSwitch:
			return (kSpawnDist - kSwitchAt) / v + kSwitchWarn + kSwitchSlide + (kSwitchAt - kShieldFace) / v;
		case kStutter:
			return (kSpawnDist - kStutterAt) / (v * kStutterSlow) + (kStutterAt - kShieldFace) / (v * kStutterFast);
		default:
			return (kSpawnDist - kShieldFace) / v;
		}
	}

	int OtherDir(ShieldState* st, int not1) {
		int d = (int)(NextRand(st) % 3);
		if (d >= not1) ++d;
		return d;
	}

	// 次の弾を決める。forceDir >= 0 なら二連の2つ目（同じ向き・普通の弾）
	Plan MakePlan(ShieldState* st, int forceDir) {
		Plan p;
		p.speed = SpeedNow(st);
		if (forceDir >= 0) {
			p.kind = kNormal;
			p.dir = p.toDir = forceDir;
			return p;
		}
		// 向き：同じ向きが続きすぎないように散らす
		int d = (int)(NextRand(st) % 4);
		if (d == st->lastArriveDir && Rand01(st) < 0.55f) d = OtherDir(st, d);
		p.dir = p.toDir = d;
		// 種類：出せる物の中から1つ（どれも出なければ普通の弾）
		const int c = st->combo;
		const float r = Rand01(st);
		float acc = 0.0f;
		if (r < (acc += FeintChance(c, kSwitchFrom))) {
			p.kind = kSwitch;
			p.toDir = (d + ((NextRand(st) & 1) ? 1 : 3)) % 4;   // 隣の向きへ回り込む
		}
		else if (r < (acc += FeintChance(c, kStutterFrom))) p.kind = kStutter;
		else if (r < (acc += FeintChance(c, kGhostFrom)))   p.kind = kGhost;
		else if (r < (acc += FeintChance(c, kDoubleFrom)))  p.doubleNext = true;
		return p;
	}

	void ResetFlow(ShieldState* st, float wait) {
		st->nextArrive = st->time + wait;
		st->lastArriveDir = -1;
		st->next = MakePlan(st, -1);
		st->hasNext = true;
	}

	// 出す時刻が来た弾を出す。盾に着く時刻（nextArrive）から逆算する＝着く間は必ず空く
	void SpawnDue(ShieldState* st) {
		if (!st->hasNext) ResetFlow(st, kRestartWait);
		for (;;) {
			const Plan p = st->next;
			const float travel = TravelTime(p);
			if (st->time < st->nextArrive - travel) return;
			Bullet b;
			b.kind = p.kind;
			b.dir = p.dir;
			b.toDir = p.toDir;
			b.speed = p.speed;
			st->bullets.push_back(b);
			// 次の弾。二連なら同じ向きを詰めて、それ以外は今の速さの間を空ける
			const bool same = (p.toDir == st->lastArriveDir);
			st->lastArriveDir = p.toDir;
			float gap = GapNow(st);
			if (same && gap > kGapSameDir) gap = kGapSameDir + (gap - kGapSameDir) * 0.5f;
			if (p.doubleNext) {
				st->next = MakePlan(st, p.toDir);
				gap = kGapDouble;
			}
			else {
				st->next = MakePlan(st, -1);
				if (p.kind == kSwitch || st->next.kind == kSwitch) gap += 0.08f;   // 曲がる弾の前後は少しだけ余裕
			}
			st->nextArrive += gap;
		}
	}

	void Burst(ShieldState* st, float px, float py, int dir, int count, const Color& c, float power) {
		for (int i = 0; i < count; ++i) {
			const float out = (90.0f + Rand01(st) * 170.0f) * power;
			const float side = (Rand01(st) - 0.5f) * 260.0f * power;
			Shard s;
			s.x = px; s.y = py;
			s.vx = kDx[dir] * out + kDy[dir] * side;
			s.vy = kDy[dir] * out + kDx[dir] * side;
			s.life = s.maxLife = 0.25f + Rand01(st) * 0.25f;
			s.c = (i % 3 == 0) ? kInk : c;
			st->shards.push_back(s);
		}
	}

	void AddPopup(ShieldState* st, float x, float y, const std::string& text, const Color& c, float life) {
		Popup p;
		p.x = x; p.y = y; p.life = p.maxLife = life; p.text = text; p.c = c;
		st->popups.push_back(p);
	}

	void Block(ShieldState* st, const Bullet& b) {
		++st->combo;
		st->flash = kFlashTime;
		st->bump = kBumpTime;
		if (st->shake < 2.0f) st->shake = 2.0f;
		const Color cc = ComboColor(st->combo);
		const float px = (float)kCx + kDx[b.dir] * (float)kShieldDist;
		const float py = (float)kCy + kDy[b.dir] * (float)kShieldDist;
		const int extra = (st->combo < 40 ? st->combo : 40) / 4;   // 連続が伸びるほど派手に
		Burst(st, px, py, b.dir, 8 + extra, cc, 1.0f + 0.01f * (float)extra);
		Play(st, st->seBlock[(st->combo - 1) % kNotes]);
		if (st->combo % 10 == 0) {   // 区切り：和音・輪・大きな文字
			st->banner = kBannerTime;
			st->bannerText = std::to_string(st->combo) + " COMBO!";
			st->bannerColor = cc;
			st->rings.push_back(Ring{ 1.0f, cc });
			Burst(st, (float)kCx, (float)kCy, b.dir, 16, cc, 1.4f);
			Play(st, st->seCombo);
		}
		if (st->combo > st->best) {
			st->best = st->combo;
			st->bestDirty = true;
			if (!st->passedBest && st->best > 1) {
				st->passedBest = true;
				AddPopup(st, (float)kCx - 46.0f, (float)kCy + 52.0f, "NEW BEST", kGold, 1.2f);
				Play(st, st->seBest);
			}
		}
	}

	// 外した：連続を0に戻し、飛んでいる弾は全部砕いて、少し間を置いて出直す（止めない）
	void Miss(ShieldState* st, const Bullet& hit) {
		const int lost = st->combo;
		st->combo = 0;
		st->passedBest = false;
		st->miss = kMissTime;
		st->shake = 7.0f;
		Play(st, st->seMiss);
		SaveBest(st);
		for (const Bullet& b : st->bullets) {
			const float x = (float)kCx + kDx[b.dir] * b.dist, y = (float)kCy + kDy[b.dir] * b.dist;
			Burst(st, x, y, (b.dir + 2) % 4, 5, kDim, 0.6f);
		}
		st->bullets.clear();
		Burst(st, (float)kCx, (float)kCy, (hit.dir + 2) % 4, 14, kDanger, 1.2f);
		AddPopup(st, (float)kCx - 26.0f, (float)kCy - 64.0f, "MISS", kDanger, 0.8f);
		if (lost >= 5) AddPopup(st, (float)kCx - 30.0f, (float)kCy + 50.0f, std::to_string(lost) + " で途切れた", kDim, 1.2f);
		ResetFlow(st, kRestartWait);
	}

	void TurnShield(ShieldState* st, int dir) {
		if (st->shield == dir) return;
		st->prevShield = st->shield;
		st->shield = dir;
		st->turnFx = 1.0f;
	}

	// 弾を1つ進める（種類ごとの動き）
	void MoveBullet(ShieldState* st, Bullet& b, float dt) {
		switch (b.kind) {
		case kSwitch:
			if (b.stage == 0) {
				b.dist -= b.speed * dt;
				if (b.dist <= kSwitchAt) { b.dist = kSwitchAt; b.stage = 1; b.stageTime = 0.0f; Play(st, st->seTurn); }
			}
			else if (b.stage == 1) {
				b.stageTime += dt;
				if (b.stageTime >= kSwitchWarn) { b.stage = 2; b.stageTime = 0.0f; }
			}
			else if (b.stage == 2) {
				b.stageTime += dt;
				if (b.stageTime >= kSwitchSlide) { b.stage = 3; b.dir = b.toDir; }
			}
			else b.dist -= b.speed * dt;
			break;
		case kStutter:
			b.dist -= b.speed * (b.dist > kStutterAt ? kStutterSlow : kStutterFast) * dt;
			break;
		default:
			b.dist -= b.speed * dt;
			break;
		}
	}

	void StepPlay(ShieldState* st, float dt) {
		st->time += dt;
		SpawnDue(st);
		for (size_t i = 0; i < st->bullets.size(); ) {
			Bullet& b = st->bullets[i];
			MoveBullet(st, b, dt);
			const bool onLane = !(b.kind == kSwitch && (b.stage == 1 || b.stage == 2));
			if (onLane && b.dist <= kShieldFace && st->shield == b.dir) {
				const Bullet hit = b;
				st->bullets.erase(st->bullets.begin() + (long long)i);
				Block(st, hit);
				continue;
			}
			if (b.dist <= (float)kCoreR + kBulletSize * 0.5f) {
				const Bullet hit = b;
				Miss(st, hit);
				return;
			}
			++i;
		}
	}

	// 演出（止まっている間は進めない）
	void StepEffects(ShieldState* st, float dt) {
		for (size_t i = 0; i < st->shards.size(); ) {
			Shard& s = st->shards[i];
			s.life -= dt;
			if (s.life <= 0.0f) { st->shards.erase(st->shards.begin() + (long long)i); continue; }
			s.x += s.vx * dt; s.y += s.vy * dt;
			s.vx *= 0.90f; s.vy *= 0.90f;
			++i;
		}
		for (size_t i = 0; i < st->popups.size(); ) {
			Popup& p = st->popups[i];
			p.life -= dt;
			if (p.life <= 0.0f) { st->popups.erase(st->popups.begin() + (long long)i); continue; }
			p.y -= 30.0f * dt;
			++i;
		}
		for (size_t i = 0; i < st->rings.size(); ) {
			Ring& r = st->rings[i];
			r.life -= dt * 1.6f;
			if (r.life <= 0.0f) { st->rings.erase(st->rings.begin() + (long long)i); continue; }
			++i;
		}
		auto down = [&](float& v, float rate) { v -= rate * dt; if (v < 0.0f) v = 0.0f; };
		down(st->flash, 1.0f);
		down(st->turnFx, 12.0f);
		down(st->banner, 1.0f);
		down(st->miss, 1.0f);
		down(st->bump, 1.0f);
		st->shake *= 0.84f;
		if (st->shake < 0.2f) st->shake = 0.0f;
	}

	// --- コールバック -------------------------------------------------------
	void Shield_OnInit(void* self, const HostApi* host) {
		ShieldState* st = (ShieldState*)self;
		*st = ShieldState();
		st->host = host;
		char buf[1024] = {};
		if (host->system->GetPluginDir && host->system->GetPluginDir(host->host, buf, sizeof(buf))) {
			st->dir = MsDataDir(host, buf);   // 記録は保存データの置き場所へ。前の版の分は移す
			MsMoveToDataDir(buf, st->dir, { "best.bin", "best.bin.broken", "best.txt" });
		}
		st->rng = (unsigned)GetTickCount() | 1u;
		LoadBest(st);
		if (host->asset->LoadFont) {
			st->fontBig = host->asset->LoadFont(host->host, "", 30);
			st->fontHuge = host->asset->LoadFont(host->host, "", 36);
			st->fontTitle = host->asset->LoadFont(host->host, "", 26);
		}
		if (host->audio->LoadSound) {
			for (int i = 0; i < kNotes; ++i) {
				char path[64];
				sprintf_s(path, "assets\\se\\block%d.wav", i);
				st->seBlock[i] = host->audio->LoadSound(host->host, path);
			}
			st->seCombo = host->audio->LoadSound(host->host, "assets\\se\\combo.wav");
			st->seMiss = host->audio->LoadSound(host->host, "assets\\se\\miss.wav");
			st->seTurn = host->audio->LoadSound(host->host, "assets\\se\\turn.wav");
			st->seStart = host->audio->LoadSound(host->host, "assets\\se\\start.wav");
			st->seBest = host->audio->LoadSound(host->host, "assets\\se\\best.wav");
		}
		// 画面の真ん中に小さな窓。基盤のマウスで動かせる（邪魔な所から退かせる）
		st->surfaceId = host->surface->CreateSurface(host->host, kWin, Placement{ Anchor::Center, 0, 0, kW, kH });
		// 起動したらすぐ打てるように前面にする（ホットキー・ランチャーで起動した直後なので許されることが多い）
		if (host->input->TakeKeyboardFocus) host->input->TakeKeyboardFocus(host->host, st->surfaceId);
	}

	void Shield_OnShutdown(void* self) {
		ShieldState* st = (ShieldState*)self;
		SaveBest(st);
	}

	// ホットキー：止まっている時は基盤が起動する（whileStopped）。動いている時に押したら閉じる
	void Shield_OnHotkey(void* self, const char*) {
		ShieldState* st = (ShieldState*)self;
		if (st->host && st->host->system->RequestStop) st->host->system->RequestStop(st->host->host);
	}

	void Shield_OnKey(void* self, int vk, int down) {
		ShieldState* st = (ShieldState*)self;
		st->input.OnKey(vk, down != 0);
	}

	bool Pressed(ShieldState* st, int a, int b) { return st->input.IsPressed(a) || st->input.IsPressed(b); }

	// パッドのこのフレームの入力。押した瞬間だけを返す（押しっぱなしで回り続けないように）
	struct PadInputNow {
		unsigned int pressed = 0;   // 押した瞬間のボタン
		int stickTurn = -1;         // スティックが新しい向きへ倒れた時、その向き
	};
	PadInputNow ReadPad(ShieldState* st) {
		PadInputNow now;
		MsPadState p{};
		p.size = sizeof(p);
		const int r = st->host->input->GetPad ? st->host->input->GetPad(st->host->host, -1, &p) : 0;
		if (r != 0) st->padSeen = true;
		now.pressed = p.buttons & ~st->padButtons;
		st->padButtons = p.buttons;
		// スティック：深く倒したら向きを決め、浅く戻したら離した扱い（境目で向きがばたつかないように）。
		// 倒したまま回した時は、斜めを越えた所で隣の向きに変わる
		const float len = std::sqrt(p.lx * p.lx + p.ly * p.ly);
		int dir = st->padStickDir;
		if (len < 0.35f) dir = -1;
		else if (len > 0.6f) {
			if (std::fabs(p.lx) > std::fabs(p.ly)) dir = p.lx > 0.0f ? kRight : kLeft;
			else dir = p.ly > 0.0f ? kDown : kUp;
		}
		if (dir != -1 && dir != st->padStickDir) now.stickTurn = dir;
		st->padStickDir = dir;
		return now;
	}

	void Shield_OnUpdate(void* self, double deltaMs) {
		ShieldState* st = (ShieldState*)self;
		float dt = (float)(deltaMs / 1000.0);
		if (dt > 0.05f) dt = 0.05f;   // 引っかかった後に弾が飛び越えないように
		st->realTime += dt;

		// 窓の × とクリック：× で閉じる。窓のどこかを押したら前面にする（止まっていたら再開）
		if (st->input.IsPressed(VK_LBUTTON) && st->host->input->GetCursorLocal) {
			int mx = 0, my = 0;
			if (st->host->input->GetCursorLocal(st->host->host, st->surfaceId, &mx, &my)) {
				if (mx >= kW - 30 && my < kHeadH) { if (st->host->system->RequestStop) st->host->system->RequestStop(st->host->host); }
				else if (st->host->input->TakeKeyboardFocus) st->host->input->TakeKeyboardFocus(st->host->host, st->surfaceId);
			}
		}
		const bool focused = !st->host->input->IsKeyboardFocused || st->host->input->IsKeyboardFocused(st->host->host) != 0;
		st->paused = !focused && st->started;
		if (st->paused) SaveBest(st);   // 離れた間に閉じられても残るように

		const PadInputNow pad = ReadPad(st);

		if (st->input.IsPressed(VK_ESCAPE)) {
			if (st->host->system->RequestStop) st->host->system->RequestStop(st->host->host);
		}
		else if (!st->started) {
			if (Pressed(st, VK_SPACE, VK_RETURN) || (pad.pressed & (MS_PAD_A | MS_PAD_START))) {
				st->started = true;
				ResetFlow(st, 1.2f);
				Play(st, st->seStart);
			}
		}
		else if (!st->paused) {
			if (Pressed(st, VK_UP, 'W'))    TurnShield(st, kUp);
			if (Pressed(st, VK_RIGHT, 'D')) TurnShield(st, kRight);
			if (Pressed(st, VK_DOWN, 'S'))  TurnShield(st, kDown);
			if (Pressed(st, VK_LEFT, 'A'))  TurnShield(st, kLeft);
			if (pad.pressed & MS_PAD_UP)    TurnShield(st, kUp);
			if (pad.pressed & MS_PAD_RIGHT) TurnShield(st, kRight);
			if (pad.pressed & MS_PAD_DOWN)  TurnShield(st, kDown);
			if (pad.pressed & MS_PAD_LEFT)  TurnShield(st, kLeft);
			if (pad.stickTurn >= 0)         TurnShield(st, pad.stickTurn);
			StepPlay(st, dt);
			StepEffects(st, dt);
		}
		st->input.Update(deltaMs);
	}

	// --- 描画 -------------------------------------------------------------
	void Fill(const DrawContext* dc, int l, int t, int r, int b, const Color& c, float a = -1.0f) {
		dc->FillRect(dc->impl, RECT{ l, t, r, b }, c.r, c.g, c.b, a < 0.0f ? c.a : a);
	}
	void Font(const DrawContext* dc, int id) { if (dc->SetFont) dc->SetFont(dc->impl, id); }
	void Text(const DrawContext* dc, const char* s, int x, int y, const Color& c, float a = -1.0f) {
		if (dc->DrawTextColor) dc->DrawTextColor(dc->impl, s, x, y, c.r, c.g, c.b, a < 0.0f ? c.a : a);
		else if (dc->DrawText) dc->DrawText(dc->impl, s, x, y);
	}
	int TextW(const DrawContext* dc, const char* s) { return dc->TextWidth ? dc->TextWidth(dc->impl, s) : 8 * (int)strlen(s); }
	int TextH(const DrawContext* dc) { return dc->TextHeight ? dc->TextHeight(dc->impl) : 18; }
	void TextCenter(const DrawContext* dc, const char* s, int cx, int y, const Color& c, float a = -1.0f) {
		Text(dc, s, cx - TextW(dc, s) / 2, y, c, a);
	}
	// 丸（横線を積む）
	void Disc(const DrawContext* dc, int cx, int cy, int r, const Color& c, float a) {
		for (int y = -r; y <= r; ++y) {
			const int w = (int)std::sqrt((float)(r * r - y * y));
			Fill(dc, cx - w, cy + y, cx + w + 1, cy + y + 1, c, a);
		}
	}
	// 四角い輪（10ごとにコアから広がる）
	void SquareRing(const DrawContext* dc, int cx, int cy, int r, int t, const Color& c, float a) {
		Fill(dc, cx - r, cy - r, cx + r, cy - r + t, c, a);
		Fill(dc, cx - r, cy + r - t, cx + r, cy + r, c, a);
		Fill(dc, cx - r, cy - r + t, cx - r + t, cy + r - t, c, a);
		Fill(dc, cx + r - t, cy - r + t, cx + r, cy + r - t, c, a);
	}
	// 盾の四角（向きに直角な板）
	void ShieldRect(int dir, int ox, int oy, int& l, int& t, int& r, int& b) {
		const int px = kCx + kDx[dir] * kShieldDist + ox, py = kCy + kDy[dir] * kShieldDist + oy;
		const bool vertical = (dir == kLeft || dir == kRight);
		const int hw = vertical ? kShieldThick / 2 : kShieldLen / 2;
		const int hh = vertical ? kShieldLen / 2 : kShieldThick / 2;
		l = px - hw; t = py - hh; r = px + hw; b = py + hh;
	}
	// 弾の位置。回り込んでいる間は、今の向きから行き先へ円を描いて動く
	void BulletPos(const Bullet& b, float& x, float& y) {
		if (b.kind == kSwitch && b.stage == 2) {
			const float a0 = std::atan2((float)kDy[b.dir], (float)kDx[b.dir]);
			float a1 = std::atan2((float)kDy[b.toDir], (float)kDx[b.toDir]);
			const float pi = 3.14159265f;
			if (a1 - a0 > pi) a1 -= 2 * pi;
			if (a0 - a1 > pi) a1 += 2 * pi;
			float t = b.stageTime / kSwitchSlide;
			t = t * t * (3 - 2 * t);
			const float a = a0 + (a1 - a0) * t;
			x = (float)kCx + std::cos(a) * b.dist;
			y = (float)kCy + std::sin(a) * b.dist;
			return;
		}
		x = (float)kCx + kDx[b.dir] * b.dist;
		y = (float)kCy + kDy[b.dir] * b.dist;
	}
	bool Hidden(const Bullet& b) { return b.kind == kGhost && b.dist < kGhostFar && b.dist > kGhostNear; }

	void Shield_OnDraw(void* self, int surfaceId, const DrawContext* dc) {
		ShieldState* st = (ShieldState*)self;
		if (surfaceId != kWin) return;
		char buf[64];

		// 揺れ（場の中身だけ。上の帯は揺らさない＝読める）
		int ox = 0, oy = 0;
		if (st->shake > 0.0f) {
			ox = (int)((Rand01(st) - 0.5f) * 2.0f * st->shake);
			oy = (int)((Rand01(st) - 0.5f) * 2.0f * st->shake);
		}

		// 背景と上の帯：左に一番長い連続、真ん中に今の連続（大きく・色・跳ねる）、右に遊んだ時間と ×
		Fill(dc, 0, 0, kW, kH, Color{ 0.06f, 0.07f, 0.09f, 0.94f });
		Fill(dc, 0, 0, kW, kHeadH, Color{ 0.10f, 0.11f, 0.13f, 1.0f });
		const int lh = TextH(dc);
		sprintf_s(buf, "BEST %d", st->best);
		Text(dc, buf, 10, (kHeadH - lh) / 2, kDim);
		const int sec = (int)st->time;
		sprintf_s(buf, "%d:%02d", sec / 60, sec % 60);
		Text(dc, buf, kW - 34 - TextW(dc, buf), (kHeadH - lh) / 2, kDim);
		Text(dc, "×", kW - 22, (kHeadH - lh) / 2, kDim);
		{
			Font(dc, st->bump > 0.0f ? st->fontHuge : st->fontBig);
			sprintf_s(buf, "%d", st->combo);
			const Color cc = st->miss > 0.0f ? kDanger : ComboColor(st->combo);
			TextCenter(dc, buf, kW / 2, (kHeadH - TextH(dc)) / 2, cc);
			Font(dc, 0);
		}

		// 場：薄い格子
		for (int i = 1; i < 8; ++i) {
			Fill(dc, i * kField / 8 + ox, kHeadH, i * kField / 8 + 1 + ox, kH, kDim, 0.05f);
			Fill(dc, 0, kHeadH + i * kField / 8 + oy, kW, kHeadH + i * kField / 8 + 1 + oy, kDim, 0.05f);
		}
		// 通り道：近づいている弾の向きを薄く光らせる（近いほど強く。盾が向いていなければ赤）。
		// 消える弾は消えている間は光らせない。曲がる弾は、止まって光っている間に行き先を紫で予告する
		float laneHeat[4] = { 0, 0, 0, 0 };
		bool  laneFeint[4] = { false, false, false, false };
		for (const Bullet& b : st->bullets) {
			if (b.kind == kSwitch && (b.stage == 1 || b.stage == 2)) { laneFeint[b.toDir] = true; continue; }
			if (Hidden(b)) continue;
			const float h = 1.0f - (b.dist - kShieldDist) / (kSpawnDist - kShieldDist);
			if (h > laneHeat[b.dir]) laneHeat[b.dir] = h;
		}
		for (int d = 0; d < 4; ++d) {
			const bool vertical = (d == kUp || d == kDown);
			const int l = vertical ? kCx - 14 : (d == kLeft ? 0 : kCx);
			const int r = vertical ? kCx + 14 : (d == kLeft ? kCx : kW);
			const int t = vertical ? (d == kUp ? kHeadH : kCy) : kCy - 14;
			const int b = vertical ? (d == kUp ? kCy : kH) : kCy + 14;
			const bool danger = laneHeat[d] > 0.6f && st->shield != d;
			Fill(dc, l + ox, t + oy, r + ox, b + oy, danger ? kDanger : kAccent, 0.03f + laneHeat[d] * (danger ? 0.16f : 0.08f));
			if (laneFeint[d]) Fill(dc, l + ox, t + oy, r + ox, b + oy, kFeint, 0.10f + 0.08f * std::sin(st->realTime * 40.0f));
		}

		// 10ごとの輪
		for (const Ring& rg : st->rings) {
			const int r = kCoreR + (int)((1.0f - rg.life) * 150.0f);
			SquareRing(dc, kCx + ox, kCy + oy, r, 3, rg.c, rg.life * 0.8f);
		}

		// コア（連続の色で光る。外した直後は赤）
		const Color coreC = st->miss > 0.0f ? kDanger : (st->combo >= 10 ? ComboColor(st->combo) : kAccent);
		const float glow = 0.18f + 0.10f * std::sin(st->realTime * 4.0f) + (st->banner / kBannerTime) * 0.3f;
		Disc(dc, kCx + ox, kCy + oy, kCoreR + 8 + (int)(st->banner / kBannerTime * 6.0f), coreC, glow * 0.5f);
		Disc(dc, kCx + ox, kCy + oy, kCoreR, coreC, 1.0f);
		Disc(dc, kCx + ox - 4, kCy + oy - 4, 4, kInk, 0.6f);

		// 盾（回した直後は前の向きに残像。受けた直後は白く光る）
		int l, t, r, b;
		if (st->turnFx > 0.0f) {
			ShieldRect(st->prevShield, ox, oy, l, t, r, b);
			Fill(dc, l, t, r, b, kAccent, 0.35f * st->turnFx);
		}
		ShieldRect(st->shield, ox, oy, l, t, r, b);
		const float fl = st->flash / kFlashTime;
		const Color shieldC = st->combo >= 10 ? ComboColor(st->combo) : kAccent;
		Fill(dc, l - 2, t - 2, r + 2, b + 2, shieldC, 0.25f + 0.5f * fl);
		Fill(dc, l, t, r, b, fl > 0.0f ? kInk : shieldC, 1.0f);

		// 弾。普通は白、フェイントは種類の印（曲がる＝紫に点滅、緩急＝橙、消える＝薄い）
		for (const Bullet& bl : st->bullets) {
			float fx, fy;
			BulletPos(bl, fx, fy);
			const int x = (int)fx + ox, y = (int)fy + oy;
			Color c = kInk;
			float a = 1.0f;
			if (bl.kind == kSwitch) {
				c = kFeint;
				if (bl.stage == 1) a = (std::fmod(bl.stageTime, 0.06f) < 0.03f) ? 1.0f : 0.35f;
			}
			else if (bl.kind == kStutter) c = (bl.dist > kStutterAt) ? Color{ 1.0f, 0.62f, 0.25f, 1.0f } : kInk;
			else if (bl.kind == kGhost) { c = Color{ 0.7f, 0.9f, 1.0f, 1.0f }; if (Hidden(bl)) a = 0.06f; }
			if (bl.kind != kSwitch || bl.stage == 0 || bl.stage == 3) {
				const int dx = kDx[bl.dir], dy = kDy[bl.dir];   // 尾（来た方向へ薄く）
				Fill(dc, x - kBulletSize / 2 - dx * 10, y - kBulletSize / 2 - dy * 10,
					x + kBulletSize / 2 - dx * 10 + 1, y + kBulletSize / 2 - dy * 10 + 1, c, 0.25f * a);
			}
			Fill(dc, x - kBulletSize / 2, y - kBulletSize / 2, x + kBulletSize / 2 + 1, y + kBulletSize / 2 + 1, c, a);
		}

		// 欠片と浮く文字
		for (const Shard& s : st->shards) {
			const float a = s.life / s.maxLife;
			const int sz = 2 + (int)(3.0f * a);
			Fill(dc, (int)s.x + ox, (int)s.y + oy, (int)s.x + ox + sz, (int)s.y + oy + sz, s.c, a);
		}
		for (const Popup& p : st->popups) Text(dc, p.text.c_str(), (int)p.x, (int)p.y, p.c, p.life / p.maxLife);

		// 10ごとの「N COMBO!」
		if (st->banner > 0.0f) {
			Font(dc, st->fontTitle);
			const float a = st->banner / kBannerTime;
			TextCenter(dc, st->bannerText.c_str(), kW / 2, kCy - 92 - (int)((1.0f - a) * 10.0f), st->bannerColor, a);
			Font(dc, 0);
		}

		// 外した時の赤い光
		if (st->miss > 0.0f) Fill(dc, 0, kHeadH, kW, kH, kDanger, 0.22f * (st->miss / kMissTime));

		// 最初の説明・止まっている
		auto panel = [&]() { Fill(dc, 0, kHeadH, kW, kH, Color{ 0.0f, 0.0f, 0.0f, 1.0f }, 0.6f); };
		if (!st->started) {
			panel();
			Font(dc, st->fontTitle);
			TextCenter(dc, "シールド", kW / 2, kCy - 100, kInk);
			Font(dc, 0);
			const int h = TextH(dc) + 4;
			TextCenter(dc, st->padSeen ? "↑ ↓ ← →・W A S D・パッド" : "↑ ↓ ← →  か  W A S D", kW / 2, kCy + 30, kAccent);
			TextCenter(dc, "盾を向けて、コアを守る", kW / 2, kCy + 30 + h, kDim);
			TextCenter(dc, "外しても続く。連続を伸ばそう", kW / 2, kCy + 30 + h * 2, kDim);
			TextCenter(dc, st->padSeen ? "Space か A で始める" : "Space で始める", kW / 2, kCy + 30 + h * 3 + 8, kInk);
		}
		else if (st->paused) {
			panel();
			TextCenter(dc, "PAUSE", kW / 2, kCy - TextH(dc), kInk);
			TextCenter(dc, "クリックで再開", kW / 2, kCy + 6, kDim);
		}
	}

	// 窓の中はクリックを拾う（前面にしてキーを受け取るため）
	int Shield_OnHitTest(void*, int surfaceId, const HitTestContext*) { return surfaceId == kWin ? 1 : 0; }
}

extern "C" __declspec(dllexport)
int MemeStickerCreatePlugin(IPlugin* out) {
	static ShieldState state;
	out->self = &state;
	out->OnInit = Shield_OnInit;
	out->OnShutdown = Shield_OnShutdown;
	out->OnUpdate = Shield_OnUpdate;
	out->OnDraw = Shield_OnDraw;
	out->OnHitTest = Shield_OnHitTest;
	out->OnKey = Shield_OnKey;
	out->OnHotkey = Shield_OnHotkey;
	out->QueryInterface = nullptr;
	return 0;
}

// sdkのverを答える。ホストはこれを見て、合わないDLLは読み込まない。
extern "C" __declspec(dllexport)
unsigned int MemeStickerSdkVersion() { return MEMESTICKER_SDK_VERSION; }

// 開発版でビルドした時だけ、開発版の印を付ける（Plugin.h の MEMESTICKER_DEV_MARK）
MEMESTICKER_DEV_MARK
