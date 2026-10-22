// ============================================================
//  Display — 貼った物のサーフェスの出し入れと、重なり順・触り方・層の当て直し
//  表示が変わる操作の後は必ず SyncVisibility を通す（出すべき物だけがサーフェスを持つ）。
// ============================================================
#pragma once
#include "../StickerState.h"

int EffectiveLayer(const Layout& L, const Item& it);
void ApplyAttrs(StickerState* st, const Layout& L, const Item& it);
void ReapplyLayout(StickerState* st, const Layout& L);
void ShowItem(StickerState* st, const Layout& L, Item& it);
void SyncItem(StickerState* st, Item& it);
void HideItem(StickerState* st, Item& it);
void BringPanel(StickerState* st, int panel);
void ApplyOrderAll(StickerState* st);
void SyncVisibility(StickerState* st);
