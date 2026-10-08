//============================================================
// RectMath — 矩形の引き算（純粋な計算だけ。テストできる）
//
//   Win+D の間、オーバーレイがデスクトップ層を代わりに描く。その時、
//   デスクトップより手前にあるウィンドウ（Win+D の後に開いたアプリ・タスクバー）の
//   範囲は避けて描く必要がある。描く範囲＝画面から、それらの矩形を引いた残り。
//   残りは重ならない矩形の集まりで返すので、1つずつシザー（Renderer::SetClip）に渡せる。
//
//   デスクトップ全体が隠れているか（最大化・全画面）の判定にも使う（残りが空なら隠れている）。
//============================================================
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vector>

namespace RectMath
{
	inline bool IsEmpty(const RECT& r) { return r.right <= r.left || r.bottom <= r.top; }

	inline long long Area(const RECT& r) {
		return IsEmpty(r) ? 0 : (long long)(r.right - r.left) * (r.bottom - r.top);
	}

	// a から h を引いた残り（重ならない最大4つ）を out に足す
	inline void SubtractOne(const RECT& a, const RECT& h, std::vector<RECT>& out)
	{
		const RECT i{ a.left > h.left ? a.left : h.left, a.top > h.top ? a.top : h.top,
		              a.right < h.right ? a.right : h.right, a.bottom < h.bottom ? a.bottom : h.bottom };
		if (IsEmpty(i)) { out.push_back(a); return; }                                       // 重ならない
		if (i.top > a.top)       out.push_back(RECT{ a.left, a.top, a.right, i.top });       // 上の帯
		if (i.bottom < a.bottom) out.push_back(RECT{ a.left, i.bottom, a.right, a.bottom }); // 下の帯
		if (i.left > a.left)     out.push_back(RECT{ a.left, i.top, i.left, i.bottom });     // 左
		if (i.right < a.right)   out.push_back(RECT{ i.right, i.top, a.right, i.bottom });   // 右
	}

	// base から holes を全部引いた残り（重ならない矩形の集まり）
	inline std::vector<RECT> Subtract(const RECT& base, const std::vector<RECT>& holes)
	{
		std::vector<RECT> pieces;
		if (!IsEmpty(base)) pieces.push_back(base);
		for (const RECT& h : holes) {
			if (pieces.empty()) break;
			if (IsEmpty(h)) continue;
			std::vector<RECT> next;
			next.reserve(pieces.size() + 4);
			for (const RECT& p : pieces) SubtractOne(p, h, next);
			pieces.swap(next);
		}
		return pieces;
	}

	// 点が、矩形の集まりのどれかに入っているか
	inline bool Contains(const std::vector<RECT>& pieces, POINT pt)
	{
		for (const RECT& r : pieces)
			if (pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom) return true;
		return false;
	}
}
