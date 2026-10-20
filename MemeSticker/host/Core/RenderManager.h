//============================================================
// RenderManager
//   描画レイヤー。台帳(SurfaceManager)が持つ「何がどこにあるか」を
//   読み取り、最下層の Renderer(D3D11/DComp) を呼んで実際に描く。
//
//   役割分担:
//     SurfaceManager … 状態（位置・ID・Z順・当たり判定）。GPU非依存
//     RenderManager  … 「どう描くか」を決める中間層。ここが今後太る
//     Renderer       … GPUに実際に描く最下層（DrawQuad等の原始命令）
//
//   現状は矩形塗り＋プラグインOnDraw委譲のみ。今後この層に
//   画像(DrawImage)・文字(DrawText)などの描画能力を足していく。
//   それらの資源(テクスチャ・フォント)の実体は AssetManager が握り、
//   RenderManager はハンドル経由で受け取って描く（接続は後続コミット）。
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
	// font は基盤の文字。fonts はDLLが読んだフォントの一覧（DrawContext.SetFont で選ぶ。無ければ基盤の文字だけ）
	void Draw(const SurfaceManager& surfaces, Renderer& renderer, class FontManager* font = nullptr,
	          const class FontLibrary* fonts = nullptr) const;

	// ★接続点（後続コミットで実装）:
	//   void DrawImage(Renderer&, int imageHandle, RECT dst);   // 画像描画
	//   void DrawText (Renderer&, int fontHandle, const char* utf8, int x, int y);
	//   これらは AssetManager が発行したハンドルを受け取って描く。
	//   AssetManager への参照は、AssetManager 追加時にこのクラスへ繋ぐ。
};
