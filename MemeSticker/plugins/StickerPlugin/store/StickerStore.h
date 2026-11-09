// ============================================================
//  StickerStore — ファイルとの行き来（パス・sticker.json・layout.json・state.json・presets.json）
//    stickers/<名前>/            … 自分のステッカー
//    layouts/<名前>/layout.json   … レイアウト（受け取った物は stickers/ に同梱を持つ）
//    state.json                   … 表示の設定（どれを出すか・層の扱い・並び＝重なり順・最近使った物）
//    presets.json                 … プリセット（名前と中のレイアウト）
//  古い形（v1・v2・imported/）もここで読み替える。画像は使う時に読む（EnsureTexture）。
// ============================================================
#pragma once
#include "../StickerState.h"
#include "Json.h"

std::string StickersRoot(StickerState* st);
std::string LayoutsRoot(StickerState* st);
std::string ExportsRoot(StickerState* st);
std::string LayoutDir(StickerState* st, const std::string& name);
std::string StickerDir(StickerState* st, const Sticker& s);
int FindSticker(StickerState* st, const std::string& owner, const std::string& name);
bool WriteStickerJson(const std::string& dir, const Sticker& s, const std::string& name, bool markImported);
bool LoadStickerFrom(StickerState* st, const std::string& folder, const std::string& owner);
int LoadStickersIn(StickerState* st, const std::string& root, const std::string& owner);
void EnsureTexture(StickerState* st, Sticker& s);
bool PollTextures(StickerState* st);
void ApplySize(StickerState* st, Item& it);
void SaveState(StickerState* st);
void SavePresets(StickerState* st);
bool WriteLayoutJson(const std::string& path, const std::string& name, bool imported, int edit,
	const std::vector<Item>& items, const std::vector<std::string>& names, const std::vector<bool>& bundled);
bool SaveLayout(StickerState* st, Layout& L);
void ParseItems(StickerState* st, const Json& j, Layout& L);
int FindLayout(StickerState* st, const std::string& name);
bool EnsureParsed(StickerState* st, Layout& L);
void QueueWarm(StickerState* st, const Layout& L);
std::string UniqueLayoutName(StickerState* st, const std::string& base);
void MigrateImported(StickerState* st);
void LoadAllLayouts(StickerState* st);
void RestoreState(StickerState* st);
void LoadPresets(StickerState* st);
