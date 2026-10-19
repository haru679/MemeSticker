//============================================================
// Terminal — オーバーレイ層の端末UI（仮）
//
//   のちの鞄・倉庫・図鑑・強化・亀裂・露店の画面。今は状態を文字で見せるだけ。
//   デスクトップ層でできることは、最終的に全部ここでもできるようにする（設計メモ 1章）。
//============================================================
#pragma once
#include "../DDState.h"

namespace Terminal {
	void Toggle(DDState* st);   // 開く／閉じる
	bool IsOpen(const DDState* st);
	void Draw(DDState* st, const DrawContext* dc);
}
