//============================================================
// GameState — DataDiver のセーブする全状態と、表示の設定
//
//   ロジック（logic\）は Windows にも基盤にも依存しない。GoogleTestで単体検証できる。
//   今はお金・稼働時間・亀裂・ストレージ・携帯メモリ・お店（在庫・値札の記録・売れた物）。この後、図鑑・強化…を足していく。
//   形を変えたら SaveCodec の版番号を上げ、古いセーブの読み替えを書く。
//============================================================
#pragma once
#include <cstdint>
#include "../desktop/CrackSystem.h"
#include "ItemStack.h"
#include "GridItem.h"
#include "ShopRecords.h"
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
	StashGrid storage;    // ストレージ：持ち帰った素材を、形のままマス目に置く（大きさは stash.json）
	StashGrid memory{ 6, 4, {} };     // 携帯メモリ：潜行に持ち出す入れ物（拾った物もここに入る）。持ち越せる。大きさは stash.json
	StashGrid shopStock{ 4, 3, {} };  // お店の在庫（値札付き）。客はここから手に取る。大きさは stash.json
	std::vector<PriceMemo>   priceMemo;     // 種類 × レア度ごとの最後の値札（補充の時に引き継ぐ）
	std::vector<PriceRecord> priceRecords;  // 素材ごとの値段の記録（端末のアーカイブに出す）
	std::vector<VisitRecord> visits;        // 客の反応（売れなかった時も。新しい物が後ろ。古い物から捨てる）
	// 版4以前のセーブの露店の棚。読んだ後、GridFit がお店の在庫（入らなければストレージ）へ移して空にする。書かない
	std::vector<StallSlot> legacyStall;
	// 版3以前のセーブの倉庫（種類ごとの個数）。読んだ後、DataDiver がストレージ（入らなければ携帯メモリ）へ移して空にする。書かない
	std::vector<ItemStack> legacyStash;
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
	bool shopVisible = false;     // お店を出すか（ウィジェットの「お店」で出し入れする。settings.json では stallVisible）
	PanelPosition shop;           // お店の置き場所（settings.json では stall）
	bool shopMedium = false;      // お店を「中」（陳列・売れた物の記録つき）で出すか
};
