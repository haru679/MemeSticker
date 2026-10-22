// ============================================================
//  Layouts — 管理画面のレイアウトのタブの操作
//  出す／しまう・層・並べ替え（＝重なり順）・消す・取り込む・書き出す
// ============================================================
#pragma once
#include "../StickerState.h"

void SetShown(StickerState* st, Layout& L, bool on);
Layout* ManagerSelected(StickerState* st);
void ToggleShown(StickerState* st, int index);
void SetLayerMode(StickerState* st, int mode);
void MoveLayoutOrder(StickerState* st, int from, int to);
void DeleteLayout(StickerState* st);
void ImportLayout(StickerState* st);
bool CanExport(StickerState* st);
void ExportLayout(StickerState* st, int rule);
