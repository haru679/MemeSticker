//============================================================
// Renderer
//   D3D11 + CreateSwapChainForComposition + DirectComposition
//   プリマルチプライドアルファでDWMのGPU合成に直結する。
//   （旧 UpdateLayeredWindowFromDX のCPU転送は全廃）
//
//   ※プロトタイプと違いグローバル変数は持たない。
//     すべてメンバに閉じ込め、将来プラグインへは
//     「DrawContext（本クラスへの窓口）」だけを渡す。
//============================================================
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>   // IDXGISwapChain2（待機オブジェクト）
#include <dcomp.h>
#include <wrl/client.h>
#include <vector>
#include <cstdint>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "d3dcompiler.lib")

class Renderer
{
public:
	HRESULT Init(HWND hwnd, int width, int height);
	void    Uninit();

	void BeginFrame();                                  // クリア(0,0,0,0)＋パイプライン設定
	void DrawQuad(const RECT& px, float r, float g, float b, float a); // ピクセル座標で矩形描画
	void EndFrame();                                    // まとめて描画→Present

	// Present の同期の間隔（モニターの書き換え何回につき1回出すか。1〜4）。
	// 描画の上限で、割り切れる値に揃えるために使う（設計メモ：フレームレート）。
	void SetSyncInterval(int n) { m_syncInterval = (n < 1) ? 1 : (n > 4 ? 4 : n); }

	// 「次の絵を渡せる」の待機オブジェクト。ループはメッセージと一緒にこれを待ち、
	// Present の中で止まらないようにする（同じスレッドの低レベルフックを止めないため）。
	// 作れなかった環境では nullptr（Present の中で待つ従来の動き）。
	HANDLE FrameWaitHandle() const { return m_frameWait; }
	// 次の絵を渡せるか（待たずに確かめる）。true なら必ず描くこと（印を消費するため）
	bool TryAcquireFrame();

	// --- テクスチャ描画（配列テクスチャで統一：静止画=1コマ, GIF/スプライト=Nコマ）---
	// 全コマのピクセル(RGBA8連続)からテクスチャ配列を作り、インデックスを返す（1始まり、失敗=-1）。
	// 実体はRendererが持ち、外へは番号だけ渡す。
	int  CreateTextureArray(const uint8_t* rgba, int width, int height, int frameCount);
	// texIndexの配列テクスチャの frameIndex 番目のコマを dst に描く。
	void DrawTexturedQuad(const RECT& dst, int texIndex, int frameIndex);
	// texIndexの総コマ数（範囲チェックや再生に使う）。無効なら0。
	int  TextureFrameCount(int texIndex) const;

	int  Width()  const { return m_width; }
	int  Height() const { return m_height; }

private:
	HRESULT CreatePipeline();   // シェーダー・入力レイアウト・ブレンド等
	HRESULT CreateTexturePipeline();   // テクスチャ描画用のシェーダー等

	template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

	int m_width = 0;
	int m_height = 0;
	UINT m_syncInterval = 1;   // Present の同期の間隔
	HANDLE m_frameWait = nullptr;   // 次の絵を渡せる印（待機オブジェクト）

	// デバイス／スワップチェーン
	ComPtr<ID3D11Device>           m_device;
	ComPtr<ID3D11DeviceContext>    m_context;
	ComPtr<IDXGISwapChain1>        m_swapChain;
	ComPtr<ID3D11RenderTargetView> m_rtv;

	// DirectComposition（ウィンドウとスワップチェーンの接続係）
	ComPtr<IDCompositionDevice> m_dcompDevice;
	ComPtr<IDCompositionTarget> m_dcompTarget;
	ComPtr<IDCompositionVisual> m_dcompVisual;

	// 描画パイプライン（色）
	ComPtr<ID3D11VertexShader> m_vs;
	ComPtr<ID3D11PixelShader>  m_ps;
	ComPtr<ID3D11InputLayout>  m_inputLayout;
	ComPtr<ID3D11Buffer>       m_vertexBuffer;   // 動的。フレーム内の全クワッドを一括転送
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
	struct TexConst { float frameIndex; float pad[3]; };   // 16バイト境界

	// テクスチャ配列の実体（インデックスで貸す）。frameCountも一緒に持つ。
	struct TexEntry {
		ComPtr<ID3D11ShaderResourceView> srv;
		int frameCount = 1;
	};
	std::vector<TexEntry> m_textures;
};
