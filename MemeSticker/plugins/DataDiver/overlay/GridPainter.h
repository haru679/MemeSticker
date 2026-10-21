//============================================================
// GridPainter — マス目と素材の描き方・掴んで動かす時の計算（ストレージの窓・潜行中の携帯メモリで共通）
//
//   見た目：端末から映し出された、半透明のシアンの窓。走査線がうっすら入る。
//   素材は、レア度の色で塗ったマスの集まり。外側だけ縁取りし、左上のマスに拡張子、その下にレア度の点。
//   鍵の付いた物は右上に小さな錠。掴んでいる物はカーソルに付いて動き、置く先のマスを緑（置ける）・赤で示す。
//   文字は端末のフォント（呼ぶ側が Pen の bodyFont を選んでおく）。
//============================================================
#pragma once
#include "../DDState.h"
#include "../DeviceLook.h"
#include <string>

namespace GridPainter {

constexpr int kCell = 34;   // 1マス（px）。拡張子4文字（美咲フォント 16px で 32px）が収まる

extern const float kHolo[3];    // 窓の地
extern const float kFits[3];    // 置ける所

using Hold = GridHold;   // 掴んでいる素材（GridItem.h）

// 窓の地・縁・題名の帯（上から titleH）・閉じる ×（close が空なら描かない）。走査線は最後に呼ぶ
void Window(const Look::Pen& p, const Look::Rc& frame, int titleH, const char* title, const Look::Rc& close);
void Scanlines(const Look::Pen& p, const Look::Rc& area);
void Frame(const Look::Pen& p, const Look::Rc& r, const float* c, float a, int t = 1);
void Button(const Look::Pen& p, const Look::Rc& r, const char* label, bool enabled, const float* tint = Look::kAccent);
// ゴミ箱：掴んだ物が上に来たら赤く光らせる（鍵の付いた物は弾くので、その時は暗いまま）
void Trash(const Look::Pen& p, const Look::Rc& r, const Hold& held);

// マス目の地（空いたマスの網目）と、置いてある素材。hotIndex の素材は縁を明るく
void GridBase(const Look::Pen& p, const Look::Rc& g, int w, int h);
void Item(DDState* st, const Look::Pen& p, const GridItem& it, int ox, int oy, float alpha, bool hot);
void Items(DDState* st, const Look::Pen& p, const StashGrid& g, const Look::Rc& at, int hotIndex);
// 掴んでいる物を置く先のマスを色で示す（置ける：緑 / 置けない：赤）
void DropPreview(DDState* st, const Look::Pen& p, const StashGrid& g, const Look::Rc& at, const GridItem& it, int tx, int ty);

// 窓の座標 (x, y) が、範囲 at のマス目のどのマスか
inline bool CellIn(const Look::Rc& at, int x, int y, int& cx, int& cy) {
	if (!at.In(x, y)) return false;
	cx = (x - at.l) / kCell;
	cy = (y - at.t) / kCell;
	return true;
}

// 掴んでいる物を置く先：掴んだ所を合わせた左上のマス（いちばん近いマスへ丸める）
inline void DropCell(const Look::Rc& at, int mx, int my, const Hold& h, int& tx, int& ty) {
	const int px = mx - h.grabX - at.l, py = my - h.grabY - at.t;
	tx = (px + (px >= 0 ? kCell / 2 : -kCell / 2)) / kCell;
	ty = (py + (py >= 0 ? kCell / 2 : -kCell / 2)) / kCell;
}

// 掴む：マス目から抜いて Hold に持つ。素材が無ければ false
bool Pick(DDState* st, StashGrid& g, const Look::Rc& at, int source, int x, int y, Hold& h);
// 右回りに回す。掴んだ所を中心に回るように、掴んだ点も回す（高さ - y, x）
void Rotate(DDState* st, Hold& h);
// 元の場所へ戻す
void Return(DDState* st, StashGrid& from, Hold& h);

std::string StarsOf(int n);   // ★☆ の5つ並び

} // namespace GridPainter
