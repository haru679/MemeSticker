//============================================================
// Placement — 位置の指定方法（ホストとDLLが共有するデータ型）
//   「どの基準点から、どれだけずらすか」で位置を表す。
//   絶対座標を持たないので、画面解像度が変わっても意図した場所に収まる。
//
//   実際の絶対座標への変換はホストの責務（PlacementResolve.h）。
//   DLLはこの型を渡すだけで、画面のどこに置かれるかを知らなくてよい。
//============================================================
#pragma once
#include <windows.h>   // RECT

// 位置の基準点。9方向（四隅＋各辺の中央＋中心）。
//   ・角と辺   … その基準点から内側へ offX/offY だけ離す
//   ・中央成分 … その軸の中心から offX/offY だけずらす（0で中央揃え）
// 例）Center + (0,0) で基準矩形のど真ん中、TopCenter + (0,20) で上辺中央から20下。
enum class Anchor {
	TopLeft,     TopCenter,     TopRight,
	MiddleLeft,  Center,        MiddleRight,
	BottomLeft,  BottomCenter,  BottomRight,
};

struct Placement {
	Anchor anchor = Anchor::TopLeft;
	int    offX = 0;   // 基準点からのずれ（中央成分の軸では中心からのずれ）
	int    offY = 0;
	int    w = 0;      // 大きさ
	int    h = 0;
};
