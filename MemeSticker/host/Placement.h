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

// 純関数：Placement と「基準モニタ矩形」から絶対RECTを作る。
// reference は呼ぶ側が渡す（今はプライマリ、将来はそのモニタ）。
// 中で GetSystemMetrics 等を呼ばない ＝ マルチモニタ後付けの肝。
constexpr RECT resolveToAbsolute(const Placement& p, const RECT& reference) {
    const LONG L = reference.left, T = reference.top;
    const LONG R = reference.right, B = reference.bottom;

    LONG x = 0, y = 0;   // 返すのは常に「左上」絶対座標
    switch (p.anchor) {
    case Anchor::TopLeft:     x = L + p.offX;        y = T + p.offY;        break;
    case Anchor::TopRight:    x = R - p.offX - p.w;  y = T + p.offY;        break;
    case Anchor::BottomLeft:  x = L + p.offX;        y = B - p.offY - p.h;  break;
    case Anchor::BottomRight: x = R - p.offX - p.w;  y = B - p.offY - p.h;  break;
    }
    return RECT{ x, y, x + p.w, y + p.h };
}

// 逆変換：ドラッグで落ちた絶対RECTを、今のアンカー基準のオフセットに戻す。
// アンカーは変えず offX/offY と w/h を更新する。
constexpr Placement placementFromAbsolute(const RECT& abs, Anchor anchor, const RECT& reference) {
    const LONG L = reference.left, T = reference.top;
    const LONG R = reference.right, B = reference.bottom;

    Placement p{};
    p.anchor = anchor;
    p.w = abs.right - abs.left;
    p.h = abs.bottom - abs.top;
    switch (anchor) {
    case Anchor::TopLeft:     p.offX = abs.left - L;    p.offY = abs.top - T;     break;
    case Anchor::TopRight:    p.offX = R - abs.right;   p.offY = abs.top - T;     break;
    case Anchor::BottomLeft:  p.offX = abs.left - L;    p.offY = B - abs.bottom;  break;
    case Anchor::BottomRight: p.offX = R - abs.right;   p.offY = B - abs.bottom;  break;
    }
    return p;
}

// [コンパイル時チェック] 右下アンカー(80,80)・幅280を1920x1080に解決すると
// 右端が1840になるはず。違えばビルドを止める（角の計算ミス検出）。
static_assert(resolveToAbsolute(Placement{ Anchor::BottomRight, 80, 80, 280, 180 },
    RECT{ 0, 0, 1920, 1080 }).right == 1840);