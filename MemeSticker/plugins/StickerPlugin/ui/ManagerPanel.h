// ============================================================
//  ManagerPanel — 「ステッカー」の画面（使う時。ホットキーで最初に出る）
//  1段目：題・作る・貼る・× ／ タブ：プリセット（主役）・レイアウト ／ 検索・表示・並び ／
//  一覧（≡・●○・名前・印）／ 一覧の下の操作 ／ 枠で囲んだ詳細欄
// ============================================================
#pragma once
#include "../StickerState.h"

void LayoutManagerPanel(StickerState* st);
void UpdateManager(StickerState* st, int mx, int my, bool down, bool pressed, bool released, double deltaMs);
void DrawManager(StickerState* st, const DrawContext* dc);
