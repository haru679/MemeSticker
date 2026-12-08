//============================================================
// Renderer
//   D3D11 + CreateSwapChainForComposition + DirectComposition
//   プリマルチプライドアルファでDWMのGPU合成に直結する。
//   （旧 UpdateLayeredWindowFromDX のCPU転送は全廃）
//
//   共有するもの（1つだけ）：デバイス・シェーダー・テクスチャ・合成デバイス
//   ウィンドウごと：出力（RenderOutput。スワップチェーン・待機オブジェクト等）
//   オーバーレイとデスクトップ層は、同じ Renderer で別々の出力へ描く。
//   テクスチャ番号はどの出力でも同じものが使える。
//
//   使い方：
//     renderer.Init();
//     RenderOutput* out = renderer.CreateOutput(hwnd, w, h);
//     renderer.BeginFrame(*out); …Draw*… renderer.EndFrame();
//
//   ※プロトタイプと違いグローバル変数は持たない。
//     すべてメンバに閉じ込め、将来プラグインへは
//     「DrawContext（本クラスへの窓口）」だけを渡す。
//============================================================
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <vector>
#include <memory>
#include <cstdint>
#include "RenderOutput.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "d3dcompiler.lib")

class Renderer
{
public:
	// デバイス・描画パイプライン・合成デバイスを作る（ウィンドウはまだ持たない）
	HRESULT Init();
	void    Uninit();

	// ウィンドウへの出力を作る。実体は Renderer が持つ（Uninit まで有効）。失敗は nullptr
	RenderOutput* CreateOutput(HWND hwnd, int width, int height);

	// out を描き先にしてクリアする。切り抜きは出力全体に戻る。
	// clear は {r,g,b,a}（乗算済み）。nullptr なら完全透明（下のウィンドウがそのまま見える）
	void BeginFrame(RenderOutput& out, const float* clear = nullptr);
	// 描く範囲を絞る（ピクセル座標）。nullptr で出力全体に戻す。BeginFrame〜EndFrame の間で使う
	void SetClip(const RECT* clip);
	// 描く物の側（DLL の DrawContext.SetClip）でさらに絞る。SetClip の範囲との重なりだけに描く。
	// nullptr で SetClip の範囲に戻す
	void SetDrawClip(const RECT* clip);
	void DrawQuad(const RECT& px, float r, float g, float b, float a); // ピクセル座標で矩形描画
	void EndFrame();                                    // 描き先の出力を Present

	// --- テクスチャ描画（配列テクスチャで統一：静止画=1コマ, GIF/スプライト=Nコマ）---
	// 全コマのピクセル(RGBA8連続)からテクスチャ配列を作り、インデックスを返す（1始まり、失敗=-1）。
	// 実体はRendererが持ち、外へは番号だけ渡す。どの出力でも使える。
	//   premultiplied … rgba の色にアルファを掛け済み（false ならここで掛ける）
	int  CreateTextureArray(const uint8_t* rgba, int width, int height, int frameCount,
		bool premultiplied = false);
	// 番号だけ先に取る（中身は後から FillTextureArray で入れる。別の作業で読む画像用）。
	// 中身が入るまで、その番号は描いても何も出ない。失敗=-1
	int  ReserveTexture();
	// 取っておいた番号に中身を入れる。番号が無い・入れ済み・作れない時は false
	bool FillTextureArray(int texIndex, const uint8_t* rgba, int width, int height, int frameCount,
		bool premultiplied);
	// texIndexの配列テクスチャの frameIndex 番目のコマを dst に描く。
	//   tint     … 色と濃さの掛け算 {r,g,b,a}。nullptr なら {1,1,1,1}（元のまま）
	//   additive … true なら光を足す（下の物を隠さず明るくする）。
	//              事前乗算アルファで「アルファ0・色だけ」を出すと、DWM の合成で下に足される。
	void DrawTexturedQuad(const RECT& dst, int texIndex, int frameIndex,
		const float* tint = nullptr, bool additive = false);
	// 画像を、中心(cx,cy)・大きさ(w,h)・回転(rotation)をピクセル座標の小数で指定して描く。
	// 4つの角を中心の周りに回してから描く。rotation は時計回りのラジアン。
	// tint・additive は DrawTexturedQuad と同じ。
	void DrawTexturedQuadRotated(float cx, float cy, float w, float h, float rotation,
		int texIndex, int frameIndex, const float* tint = nullptr, bool additive = false);
	// texIndexの総コマ数（範囲チェックや再生に使う）。無効なら0。
	int  TextureFrameCount(int texIndex) const;

	// いま描いている出力の大きさ。描いていない時は最初に作った出力（オーバーレイ）の大きさ
	int  Width()  const { const RenderOutput* o = SizeSource(); return o ? o->Width() : 0; }
	int  Height() const { const RenderOutput* o = SizeSource(); return o ? o->Height() : 0; }

private:
	HRESULT CreatePipeline();   // シェーダー・入力レイアウト・ブレンド等
	HRESULT CreateTexturePipeline();   // テクスチャ描画用のシェーダー等
	const RenderOutput* SizeSource() const {
		return m_cur ? m_cur : (m_outputs.empty() ? nullptr : m_outputs.front().get());
	}

	template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

	// デバイス（全部の出力で共有）
	ComPtr<ID3D11Device>           m_device;
	ComPtr<ID3D11DeviceContext>    m_context;
	ComPtr<IDCompositionDevice>    m_dcompDevice;   // ウィンドウとスワップチェーンの接続係

	// 出力（ウィンドウごと）と、いま描いている出力
	std::vector<std::unique_ptr<RenderOutput>> m_outputs;
	RenderOutput* m_cur = nullptr;

	// 切り抜き（シザー）を常に有効にしたラスタライザ。切らない時は出力全体を指定する
	ComPtr<ID3D11RasterizerState> m_rasterizer;
	D3D11_RECT m_clip = {};   // SetClip で決めた範囲（SetDrawClip はこの中だけ）

	// 描画パイプライン（色）
	ComPtr<ID3D11VertexShader> m_vs;
	ComPtr<ID3D11PixelShader>  m_ps;
	ComPtr<ID3D11InputLayout>  m_inputLayout;
	ComPtr<ID3D11Buffer>       m_vertexBuffer;   // 動的。1クワッドぶん（即描画）
	ComPtr<ID3D11BlendState>   m_blendPremul;    // 事前乗算アルファ用ブレンド

	struct Vertex { float x, y; float r, g, b, a; };

	// 描画パイプライン（テクスチャ配列）
	ComPtr<ID3D11VertexShader> m_texVs;
	ComPtr<ID3D11PixelShader>  m_texPs;
	ComPtr<ID3D11InputLayout>  m_texInputLayout;
	ComPtr<ID3D11Buffer>       m_texVertexBuffer;   // 1クワッド(6頂点)ぶん
	ComPtr<ID3D11Buffer>       m_texConstBuffer;    // frameIndexを渡す定数バッファ
	ComPtr<ID3D11SamplerState> m_sampler;

	struct TexVertex { float x, y; float u, v; };
	struct TexConst {          // 16バイト境界
		float frameIndex;
		float additive;        // 1=光を足す / 0=ふつう
		float pad[2];
		float tint[4];         // 色と濃さの掛け算
	};

	// テクスチャ配列の実体（インデックスで貸す）。frameCountも一緒に持つ。
	struct TexEntry {
		ComPtr<ID3D11ShaderResourceView> srv;
		int frameCount = 1;
	};
	std::vector<TexEntry> m_textures;

	// 4つの角（ピクセル座標。左上・右上・左下・右下の順）に、テクスチャの1コマを貼って描く。
	// DrawTexturedQuad と DrawTexturedQuadRotated の共通部分
	void DrawTexturedCorners(const float cornerPx[4][2], int texIndex, int frameIndex,
		const float* tint, bool additive);

	// rgba から配列テクスチャを作って、見る口(SRV)を返す（失敗=空）
	ComPtr<ID3D11ShaderResourceView> BuildTextureArray(const uint8_t* rgba, int width, int height,
		int frameCount, bool premultiplied);
};
