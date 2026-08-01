#pragma once
#include <windows.h>   // RECT

// アンカー = サーフェスがモニタのどの角に貼り付くか
enum class Anchor { TopLeft, TopRight, BottomLeft, BottomRight };

// 台帳が持つ「真実」。絶対座標は持たず、角＋オフセット＋サイズで保持する。
struct Placement {
	Anchor anchor = Anchor::TopLeft;
	int    offX = 0, offY = 0;   // アンカー角から内側へのオフセット
	int    w = 0, h = 0;       // サーフェスの大きさ
};