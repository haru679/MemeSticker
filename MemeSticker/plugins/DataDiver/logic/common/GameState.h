//============================================================
// GameState — DataDiver のセーブする全状態と、表示の設定
//
//   ロジック（logic\）は Windows にも基盤にも依存しない。GoogleTestで単体検証できる。
//   今はお金・稼働時間・亀裂・倉庫・露店の棚。この後、図鑑・強化…を足していく。
//   形を変えたら SaveCodec の版番号を上げ、古いセーブの読み替えを書く。
//============================================================
#pragma once
#include <cstdint>
#include "../desktop/CrackSystem.h"
#include "ItemStack.h"
#include "StallSlot.h"
#include <vector>

struct GameState {
	int     money = 0;    // 所持金（0以上）

	// 起動時間：ゲームが動いていた合計の時間（ms）。亀裂が開く・客が来る時刻の基準になる。
	// 起動し直しても0に戻らず、続きから数える（セーブに入る）。
	// PCのスリープ中・電源オフ中・このプラグインの停止中は進まない（GameClock.h）。
	// 動いている間は ms で数え、保存する時は「秒」と「端数のms」に分けて書く（SaveCodec）。
	int64_t playMs = 0;

	CrackState cracks;    // 亀裂（通常の枠・取り置き・次に生まれる時刻・乱数の種）
	std::vector<ItemStack> stash;   // 倉庫（持ち帰った素材。種類ごとの個数）
	std::vector<StallSlot> stall;   // 露店の棚（並べている物と値札。棚に出した物は倉庫から抜けている）
};

// 窓の置き場所。基盤の状態表示・通知と同じく「9方向の基準＋ずらし量」で持つ。
// custom = false なら既定の位置（DLLが決める）。ドラッグして離した時に記録する。
// anchor は Placement.h の Anchor の番号（0=左上 … 8=右下）。logic\ は Windows に
// 依存させないため、Placement.h は読まずに番号で持つ。
struct PanelPosition {
	bool custom = false;
	int  anchor = 0;
	int  offX = 0;
	int  offY = 0;
};

// 表示の設定。セーブとは別のファイル（settings.json）に持つ。
// セーブを消しても設定は残す（遊びの進み具合と、見せ方の好みは別物なので）。
struct DisplaySettings {
	bool desktopVisible = true;   // ウィジェットを出すか（露店などデスクトップに出す物は、ウィジェットから出し入れする）
	bool cracksVisible  = true;   // 亀裂を出すか
	PanelPosition desktopPanel;   // ウィジェットの置き場所
	bool stallVisible = false;    // 露店を出すか（ウィジェットの「露店」で出し入れする）
	PanelPosition stall;          // 露店の置き場所
};
