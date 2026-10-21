//============================================================
// StallView — デスクトップ層の露店（設計メモ 10章の最小版）
//
//   日よけの下に棚が4つ。品出しでストレージから並べ（鍵の付いた物は出さない）、値札を ＋／－ で付け直し、
//   「戻」でストレージへ戻す（左上から空いている所へ。空きが無ければ戻らない）。
//   客が時々歩いて来て、棚の物を1つ手に取り、値札への反応（安い！／いいね／高い…）を見せる。
//   買われたら売上がお金に入り、高ければ戻して、反応を値札に残す。
//   ウィジェットの「露店」で出し入れする。出している間だけ客が来る（出すたびに次の客を数え直す）。
//   文字は基盤の文字（端末の機能ではないので、端末のフォントは使わない）。
//   日よけを掴んで動かせる。離した時に近い基準へ付け替えて記録する（SurfaceDrag）。
//   まだ無い物：レジ待ち・流行・図鑑への記録・端末の露店画面（ホログラム風の窓）・棚の強化。
//============================================================
#pragma once
#include "../DDState.h"

namespace StallView {
	void Show(DDState* st, bool show);          // 出す／消す（設定の stallVisible に合わせて呼ぶ）
	void Toggle(DDState* st);                   // ウィジェットの「露店」
	bool IsShown(const DDState* st);
	void Draw(DDState* st, const DrawContext* dc);
	bool OnMouseDown(DDState* st);              // 左ボタン。露店の上なら処理して true
	void OnMouseUp(DDState* st);
	void Update(DDState* st);                   // OnUpdate から。客の来店・動かしている間の移動・位置の記録
	int  NextWakeMs(const DDState* st);         // 次に起きたい時まで（ms）。出していなければ -1
	int  HitTest(const HitTestContext* hc);     // 台より下（客の歩く所）は素通し
	void CustomerNow(DDState* st);              // 開発用：次の客をすぐ来させる
}
