//============================================================
// RenderManager
//   描画の実体。SurfaceManager から Draw を引き剥がして
//   ここに集約した。台帳(SurfaceManager)は「何がどこにあるか」
//   だけを持ち、GPU(Renderer)には一切触れなくなる。
//
//   ※現状は「矩形塗り＋プラグインOnDraw委譲」を移植しただけ。
//     画像・フォント・音などの能力はここに後から足していく。
//     （テストのための最小分離。本格的なManager分割は後続）
//============================================================
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

class Renderer;
class SurfaceManager;

class RenderManager
{
public:
	// 台帳の状態を読み取り、Renderer に描く。
	// 台帳の中身は const 参照で受け取り、描画側からは書き換えない。
	void Draw(const SurfaceManager& surfaces, Renderer& renderer) const;
};
