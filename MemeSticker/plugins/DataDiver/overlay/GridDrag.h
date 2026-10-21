//============================================================
// GridDrag — 窓をまたいだドラッグ＆ドロップ（ストレージの窓 ⇔ 補充の窓）
//
//   掴んでいる素材は1つだけ（DDState::held）。掴んだ窓に関係なく、離した時のカーソルの下で
//   一番手前にある窓のマス目に置く。窓どうしの位置は画面の座標で比べる（どちらの窓も左上の座標を持っている）。
//   掴んでいる間は、開いている窓すべてが素材をカーソルの位置に描く（窓をまたいでも途切れずに見える）。
//   置く時の決まり：
//     お店の在庫へ   … 値札が無ければ、前に付けた値札を付ける（ShopSim::PrepareForStock）。鍵は外す
//     ストレージへ   … 値札を外す
//     携帯メモリへ   … 値札と鍵を外す
//     ゴミ箱へ       … 捨てる（鍵の付いた物は弾く）
//     それ以外       … 元の場所へ戻す
//============================================================
#pragma once
#include "../DDState.h"
#include "../DeviceLook.h"

namespace GridDrag {

enum Source { kStorage = 0, kMemory = 1, kShop = 2 };

StashGrid& GridOf(DDState* st, int source);

// カーソルの下の置き場所（画面の座標）
struct Target {
	int       source = -1;      // マス目（-1 = 無し）
	bool      trash = false;    // ゴミ箱
	Look::Rc  grid{};           // マス目の範囲（画面の座標）
};

// カーソルの画面の座標（ストレージか補充の窓が開いている時だけ取れる）
bool CursorScreen(const DDState* st, int& sx, int& sy);
Target TargetAt(const DDState* st);

// 離した（どちらの窓の OnMouseUp から呼んでもよい。掴んでいなければ何もしない）
void Release(DDState* st);
// 窓を閉じる時など：掴んでいる物を元へ戻す
void Cancel(DDState* st);

} // namespace GridDrag
