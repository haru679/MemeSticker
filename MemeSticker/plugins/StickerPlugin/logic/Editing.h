// ============================================================
//  Editing — レイアウトの編集（貼るタブ）。下書き・保存・取り消し・名前の変更、
//  貼る・外す・動かす・基準の付け替え・重なり順
//  貼った物の行は上ほど手前（items の後ろ）。RowToItem / ItemToRow で行き来する。
// ============================================================
#pragma once
#include "../StickerState.h"

std::vector<int> FilteredStickers(StickerState* st);
void SelectItem(StickerState* st, int item);
bool BeginEdit(StickerState* st, int layoutIndex);
void BeginDraft(StickerState* st);
void EndEdit(StickerState* st);
void RevertEditing(StickerState* st);
void SaveEditing(StickerState* st);
void AddItemAt(StickerState* st, int sticker, int index);
void AddItem(StickerState* st);
void RemoveItem(StickerState* st);
void ChangeAnchor(StickerState* st, Anchor a);
void SnapSelected(StickerState* st);
void ApplyItemScale(StickerState* st);
void ApplyPositionFields(StickerState* st);
void MoveItemOrder(StickerState* st, int from, int to);
void RefreshFields(StickerState* st);
