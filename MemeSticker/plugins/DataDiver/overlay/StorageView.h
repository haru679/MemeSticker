//============================================================
// StorageView — オーバーレイ層の、ストレージの窓（端末が映し出すホログラム風の窓。設計メモ 10章「パズル化」）
//
//   右がストレージのマス目。帰還して回収物があれば、左に回収物のマス目も出す（無くなれば窓が縮む。
//   ストレージは画面の同じ所に残るように、窓の左をずらす）。
//   操作はマウスだけ（EFT のスタッシュ整理を参考にする）：
//     左ドラッグ   … 素材を掴んで動かす。ストレージと回収物の間も動かせる。置けない所で離すと元へ戻る。
//                    ゴミ箱の上で離すと捨てる（鍵の付いた物は弾いて元へ戻す）。
//     掴んだまま右クリック … 右回りに回す（掴んだ所を中心に回る）。
//     右クリック   … 素材に鍵を付ける／外す（鍵の付いた物は「整える」で動かさず、捨てられない）。
//   ボタン：整える（鍵の無い物を大きい物から左上へ詰め直す）、
//           まとめて入れる（回収物を左上から空いている所へ）、確定（2回押す。回収物の残りを捨てる）。
//   補助はわざと賢くしない。そこそこまで詰めたら、あとは自分で並べる。
//   端末の機能として見せるので、文字は端末のフォント。題名の帯を掴んで動かせる。
//============================================================
#pragma once
#include "../DDState.h"

namespace StorageView {
	void Open(DDState* st);
	void Close(DDState* st);                   // 掴んでいる物は元の場所へ戻す
	void Toggle(DDState* st);
	bool IsOpen(const DDState* st);
	// 帰還した時：拾った物を回収物のマス目へ入れ（左上から。入りきらなければ回収物を下へ伸ばす）、窓を開く
	void ReceiveHaul(DDState* st, const std::vector<ItemStack>& got);
	void Draw(DDState* st, const DrawContext* dc);
	bool OnMouseDown(DDState* st);             // 左ボタン。窓の上なら処理して true
	bool OnRightDown(DDState* st);             // 右ボタン。窓の上なら処理して true
	void OnMouseUp(DDState* st);
	void Update(DDState* st);                  // 掴んでいる物・窓を動かしている間（OnUpdate から）
	int  NextWakeMs(const DDState* st);        // 閉じていれば -1
	void DebugHaul(DDState* st);               // 開発用：回収物を少し入れて開く
}
