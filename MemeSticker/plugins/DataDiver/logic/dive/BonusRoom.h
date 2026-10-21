//============================================================
// BonusRoom — 仮のボーナス部屋（全画面に入って、動いて、出口で戻る）
//
//   全画面への切り替え（入る・キーを受け取る・ポーズ・戻る）を本物で通すための仮の部屋。
//   潜行の本体（闘技場・戦闘）は、これを土台に作り替える。
//
//   入力は「命令」として受け取る（設計メモ 11章）。キーの状態は読まない。
//   同じ命令を同じ順に渡せば同じ結果になる（テスト・リプレイに使え、将来いっしょに潜る形の土台になる）。
//   1刻みは固定（kStepSec）。呼ぶ側が経過時間を貯めて、刻みの数だけ Step を呼ぶ。
//   拾った物は携帯メモリ（memory）の空きへ、左上から入れる。入らなければ拾えない（その場に残る）。
//   catalog が無い時（テストで部屋だけ動かす時）は、入れ物を見ずに何でも拾う。
//   Windows にも基盤にも触らない。
//============================================================
#pragma once
#include "../common/StashGrid.h"
#include <cmath>
#include <vector>

// 落ちている素材1つ（item は素材の定義の番号。ItemCatalog の並び。rarity は 1〜5）
struct Pickup {
	float x = 0, y = 0;
	int   item = 0;
	int   rarity = 1;
	bool  taken = false;
};

// 拾った素材1つ
struct BagItem {
	int item = 0;
	int rarity = 1;
};

// 1刻み分の入力の命令
struct DiveCommand {
	int moveX = 0;   // -1 左 / 0 / +1 右
	int moveY = 0;   // -1 上 / 0 / +1 下
};

struct BonusRoom {
	static constexpr float kStepSec = 1.0f / 60.0f;

	// 部屋の大きさ（ワールド座標。画面より広く、カメラが追う）
	float worldW = 2800.0f;
	float worldH = 1400.0f;

	// プレイヤー（中心と大きさの半分）
	float px = 160.0f, py = 700.0f;
	float half = 12.0f;
	float speed = 480.0f;   // 1秒に進む距離

	// 出口（右端）
	float exitX = 2600.0f, exitY = 600.0f, exitW = 120.0f, exitH = 200.0f;

	// 落ちている素材と、拾った物（拾った順に素材の番号）
	std::vector<Pickup> pickups;
	float pickRadius = 26.0f;   // プレイヤーの真ん中からこの距離に入ったら拾う
	std::vector<BagItem> bag;
	long  lastPickStep = -1;    // 最後に拾った刻み（拾った知らせを少しの間出す）
	long  lastFullStep = -1;    // 最後に「携帯メモリがいっぱいで拾えない」となった刻み

	// 携帯メモリ（潜る時に持ち出した物の写し。戻った時にセーブへ書き戻す）
	StashGrid memory;
	const ItemCatalog* catalog = nullptr;   // 素材の形を知るため（無ければ入れ物を見ない）

	bool  reachedExit = false;
	long  steps = 0;   // 何刻み進んだか（演出の時間に使う）
};

namespace BonusRoomSim {

inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// 1刻み進める。出口に入ったら reachedExit が立ち、その後は動かない
inline void Step(BonusRoom& r, const DiveCommand& cmd) {
	if (r.reachedExit) return;
	r.steps++;
	float dx = (float)(cmd.moveX > 0 ? 1 : (cmd.moveX < 0 ? -1 : 0));
	float dy = (float)(cmd.moveY > 0 ? 1 : (cmd.moveY < 0 ? -1 : 0));
	if (dx != 0 && dy != 0) { dx *= 0.70710678f; dy *= 0.70710678f; }   // 斜めでも速さは同じ
	r.px = Clamp(r.px + dx * r.speed * BonusRoom::kStepSec, r.half, r.worldW - r.half);
	r.py = Clamp(r.py + dy * r.speed * BonusRoom::kStepSec, r.half, r.worldH - r.half);

	// 近くの素材を拾う
	for (Pickup& p : r.pickups) {
		if (p.taken) continue;
		const float dx = p.x - r.px, dy = p.y - r.py;
		if (dx * dx + dy * dy > r.pickRadius * r.pickRadius) continue;
		if (r.catalog) {
			if (p.item < 0 || p.item >= (int)r.catalog->defs.size()) continue;
			GridItem it{ r.catalog->defs[(size_t)p.item].id, p.rarity };
			if (!Grid::FindSpot(r.memory, *r.catalog, it.id, it.x, it.y, it.rot)) { r.lastFullStep = r.steps; continue; }
			Grid::Place(r.memory, *r.catalog, it);
		}
		p.taken = true;
		r.bag.push_back(BagItem{ p.item, p.rarity });
		r.lastPickStep = r.steps;
	}

	const bool inX = r.px + r.half > r.exitX && r.px - r.half < r.exitX + r.exitW;
	const bool inY = r.py + r.half > r.exitY && r.py - r.half < r.exitY + r.exitH;
	if (inX && inY) r.reachedExit = true;
}

// カメラの左上（画面の大きさ viewW×viewH）。プレイヤーを真ん中に、部屋の外は映さない
inline void Camera(const BonusRoom& r, int viewW, int viewH, float& camX, float& camY) {
	camX = (r.worldW <= viewW) ? (r.worldW - viewW) * 0.5f : Clamp(r.px - viewW * 0.5f, 0.0f, r.worldW - viewW);
	camY = (r.worldH <= viewH) ? (r.worldH - viewH) * 0.5f : Clamp(r.py - viewH * 0.5f, 0.0f, r.worldH - viewH);
}

} // namespace BonusRoomSim
