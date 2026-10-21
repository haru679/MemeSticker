//============================================================
// StorageView — オーバーレイ層の、ストレージの窓（端末が映し出すホログラム風の窓。設計メモ 10章「パズル化」）
//
//   左が携帯メモリ（潜行に持ち出す入れ物。拾った物もここに入る）、右がストレージ（左から右へ運ぶ流れ）。
//   携帯メモリに残した物は、次の潜行にそのまま持ち出す（その分、拾える量が減る）。
//   操作はマウスだけ（EFT のスタッシュ整理を参考にする）：
//     左ドラッグ   … 素材を掴んで動かす。携帯メモリとストレージの間、補充の窓（お店の在庫）とも動かせる。
//                    置けない所で離すと元へ戻る。
//                    ゴミ箱の上で離すと捨てる（鍵の付いた物は弾いて元へ戻す）。
//     掴んだまま右クリック … 右回りに回す（掴んだ所を中心に回る）。
//     右クリック   … ストレージの素材に鍵を付ける／外す（鍵の付いた物は「整える」で動かさず、捨てられない）。
//   ボタン：整える（鍵の無い物を大きい物から左上へ詰め直す）、まとめて入れる（携帯メモリから左上の空きへ）。
//   補助はわざと賢くしない。そこそこまで詰めたら、あとは自分で並べる。
//   端末の機能として見せるので、文字は端末のフォント。題名の帯を掴んで動かせる。
//============================================================
#pragma once
#include "../DDState.h"
#include "GridDrag.h"

namespace StorageView {
	void Open(DDState* st);
	void Close(DDState* st);                   // 掴んでいる物は元の場所へ戻す
	void Toggle(DDState* st);
	bool IsOpen(const DDState* st);
	void Draw(DDState* st, const DrawContext* dc);
	bool OnMouseDown(DDState* st);             // 左ボタン。窓の上なら処理して true
	bool OnRightDown(DDState* st);             // 右ボタン。窓の上なら処理して true
	void OnMouseUp(DDState* st);
	// 画面の座標 (sx, sy) がこの窓の上で、この窓が一番手前なら true（t にマス目かゴミ箱。GridDrag から）
	bool TargetAt(const DDState* st, int sx, int sy, GridDrag::Target& t);
	void Update(DDState* st);                  // 掴んでいる物・窓を動かしている間（OnUpdate から）
	int  NextWakeMs(const DDState* st);        // 閉じていれば -1
	void DebugMemory(DDState* st);             // 開発用：携帯メモリに素材を少し入れて開く
}
