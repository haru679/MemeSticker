// ============================================================
//  Presets — プリセット（どのレイアウトを出すかに名前を付けた物）
//  プリセットは1つずつ切り替える（● を押すと、そのプリセットのレイアウトだけを出す）。
//  レイアウトは同時にいくつでも出せるので、組み合わせはプリセットの中身として残す。
//  今のプリセットは名前で1つだけ持つ。切り替えた後にレイアウトを手で出し入れしたら「変更あり」。
//  ホットキーはプリセット1つずつ（基盤の AddHotkey で実行中に足す。id は "preset.<hk>"）。
// ============================================================
#pragma once
#include "../StickerState.h"

bool PresetOn(StickerState* st, const Preset& p);
bool PresetChanged(StickerState* st, const Preset& p);
Preset* SelectedPreset(StickerState* st);
void AddPreset(StickerState* st);
void OverwritePreset(StickerState* st);
void DeletePreset(StickerState* st);
void RenamePreset(StickerState* st);
void MovePresetOrder(StickerState* st, int from, int to);
void TogglePreset(StickerState* st, int index);
std::string PresetHotkeyText(StickerState* st, int index);
void RegisterPresetHotkeys(StickerState* st);
int  PresetIndexOfHotkey(StickerState* st, const char* id);
// 基盤のキー設定を開き、そのプリセットの行を「キーを押す」待ちにする
void OpenPresetHotkey(StickerState* st, int index);
