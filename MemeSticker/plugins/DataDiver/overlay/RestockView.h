//============================================================
// RestockView — オーバーレイ層の、補充の窓（お店の在庫と値札。設計メモ 10章）
//
//   お店の在庫（4×3 のマス目）と、選んだ素材の大きな値札。デスクトップのお店の「補充」で、
//   ストレージの窓の右にくっつけて出す（左から右へ運ぶ流れ：携帯メモリ → ストレージ → お店の在庫）。
//   2つは別の窓のまま、窓をまたいでドラッグ＆ドロップできる（GridDrag）。くっつけて出した後はそれぞれ動かせる。
//   在庫に入れた物は、同じ種類 × ★の前の値札を引き継ぐ。初めての物は値札なし（値札の無い物は売れない）。
//   値札：6桁を位ごとの箱で出す。位の上半分をクリックで＋1、下半分で－1（その位の数で上げ下げ）。ホイールでも。
//         ％ では動かさない。0 から当たりをつける。最後の客の反応をはんこで出す。
//   在庫の中の素材にも、右下に小さな値札（値札なしは「―」、最後に「高い」と言われた物は赤い端）。
//   端末の機能として見せるので、文字は端末のフォント。題名の帯を掴んで動かせる。
//============================================================
#pragma once
#include "../DDState.h"
#include "GridDrag.h"

namespace RestockView {
	void Open(DDState* st);                    // ストレージの窓も開き、その右にくっつけて出す
	void Close(DDState* st);
	bool IsOpen(const DDState* st);
	void Draw(DDState* st, const DrawContext* dc);
	bool OnMouseDown(DDState* st);             // 左ボタン。窓の上なら処理して true
	bool OnRightDown(DDState* st);             // 右ボタン。掴んでいれば回す
	void OnMouseUp(DDState* st);
	void Update(DDState* st);                  // 掴んでいる物・窓を動かしている間・ホイール（OnUpdate から）
	int  NextWakeMs(const DDState* st);
	bool TargetAt(const DDState* st, int sx, int sy, GridDrag::Target& t);
}
