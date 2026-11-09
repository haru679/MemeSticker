// ============================================================
//  EditorPanel — 「ステッカーを作る・貼る」の画面（作る時）
//    作る … 画像・倍率・名前・機能の枠（きっかけ → すること）・自分のステッカーの一覧
//    貼る … ステッカーの一覧と貼った物の一覧（ドラッグで貼る・外す・並べ替え）・選んだ1枚の設定
//  題の行で動かす・「－」で畳む（貼った物を見ながら動かすため）
// ============================================================
#pragma once
#include "../StickerState.h"

// 作るタブのプレビュー（左：画像を枠に合わせて／右：画面の中での大きさ）の位置
const int kPreviewY = 120, kPreviewH = 122;
// 作るタブの「W × H px  × [倍率]  ＝ …」の行の位置。欄の横の位置は文字の幅に合わせて詰める（描く時に決まる）
const int kSizeRowY = 274;
void LayoutEditorPanel(StickerState* st);
void UpdateEditor(StickerState* st, int mx, int my, bool down, bool pressed, bool released, double deltaMs);
void EnsureListTextures(StickerState* st);
void TakeEditorResults(StickerState* st);
void DrawEditor(StickerState* st, const DrawContext* dc);
