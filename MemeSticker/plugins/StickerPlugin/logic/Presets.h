// ============================================================
//  Presets — プリセット（どのレイアウトを出すかに名前を付けた物）
//  ● で出す／しまう。同時にいくつでも出せる（組み合わせて飾る）。出ているかは自分で持たず、
//  中のレイアウトが全部出ているかで決める（レイアウトの ● と食い違わないように）。
//  ホットキー preset1〜5 は一覧の上から5つ。
// ============================================================
#pragma once
#include "../StickerState.h"

bool PresetOn(StickerState* st, const Preset& p);
Preset* SelectedPreset(StickerState* st);
void AddPreset(StickerState* st);
void OverwritePreset(StickerState* st);
void DeletePreset(StickerState* st);
void RenamePreset(StickerState* st);
void MovePresetOrder(StickerState* st, int from, int to);
void TogglePreset(StickerState* st, int index);
std::string PresetHotkeyText(StickerState* st, int index);
