// ============================================================
//  Library — 自分のステッカー（作る・取り込む・消す）と、クリックした時の機能
//  クリックで開く物の規則（RuleFor）はここだけで決める：
//    自分で作った物   … Webページも、ファイル・フォルダ・アプリも開く
//    他の人が作った物 … Webページだけ（知らない人のファイルを開かせない）
// ============================================================
#pragma once
#include "../StickerState.h"

// クリックで開いてよい物（Webページ・ファイルやアプリ）
struct ActionRule { bool web; bool local; };

void RunAction(StickerState* st, const Sticker& s);
void PickImage(StickerState* st);
void BrowseAction(StickerState* st);
void CreateSticker(StickerState* st);
std::vector<int> OwnStickers(StickerState* st);
void ImportSticker(StickerState* st);
void DeleteSticker(StickerState* st);
// 作った物を直す：上の欄に読み込む・保存・取り消し（名前を変えたら、使っているレイアウトも書き直す）
void BeginEditSticker(StickerState* st, int si);
void SaveEditedSticker(StickerState* st);
void CancelEditSticker(StickerState* st);
