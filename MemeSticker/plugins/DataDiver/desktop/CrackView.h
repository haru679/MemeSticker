//============================================================
// CrackView — デスクトップ層の亀裂の表示
//
//   亀裂1つ＝サーフェス1枚。基盤では動かせない（ドラッグ不可）。
//   見た目は仮：壊れたデータ風の欠片が時々ちらつく。ちらつきは数百msごとに
//   起きて描き直すだけで、毎フレームは回さない（低負荷の方針）。
//   クリックを拾うのは真ん中の割れ目だけ。周りは透明で、下のアイコンなどに届く。
//   次に上書きされる亀裂（枠が満杯の時の一番古い物）は薄く描いて見分けられるようにする。
//============================================================
#pragma once
#include "../DDState.h"

namespace CrackView {
	// 状態（GameState.cracks）と表示を合わせる。生まれた・消えた・設定が変わった時に呼ぶ
	void Sync(DDState* st);
	// 全部消す（停止時など）
	void Clear(DDState* st);

	bool Owns(int localId);   // この番号が亀裂のサーフェスか
	void Draw(DDState* st, int localId, const DrawContext* dc);
	int  HitTest(DDState* st, int localId, const HitTestContext* hc);

	// ちらつきの間隔（ms）。表示している亀裂が無ければ -1
	int  FlickerIntervalMs(const DDState* st);
}
