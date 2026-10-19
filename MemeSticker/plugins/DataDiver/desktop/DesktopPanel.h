//============================================================
// DesktopPanel — デスクトップ層の小さな窓（仮。のちの露店の場所）
//
//   置き場所は基盤の状態表示・通知と同じく「9方向の基準＋ずらし量」。
//   既定の位置はここで持ち、ドラッグして離した時に近い基準へ付け替えて記録する。
//============================================================
#pragma once
#include "../DDState.h"

namespace DesktopPanel {
	void Show(DDState* st, bool show);          // 出す／消す（設定の desktopVisible に合わせて呼ぶ）
	void Draw(DDState* st, const DrawContext* dc);
	void OnMouseUp(DDState* st);                // 左ボタンが離された
	void Update(DDState* st);                   // OnUpdate から。位置の記録
}
