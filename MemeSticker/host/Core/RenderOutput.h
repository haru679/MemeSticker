//============================================================
// RenderOutput
//   1つのウィンドウへの出力（描き先）。ウィンドウごとに1つ持つ。
//     ・合成用スワップチェーン（プリマルチプライドアルファ）
//     ・DirectComposition でウィンドウにつなぐ部分（ターゲットとビジュアル）
//     ・「次の絵を渡せる」待機オブジェクト、Present の同期の間隔
//
//   デバイス・シェーダー・テクスチャは Renderer が1つだけ持ち、全部の出力で共有する
//   （オーバーレイとデスクトップ層で、同じ画像を二重に読み込まない）。
//   作るのも描くのも Renderer を通す：
//     RenderOutput* out = renderer.CreateOutput(hwnd, w, h);
//     renderer.BeginFrame(*out); …描く… renderer.EndFrame();
//============================================================
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>   // IDXGISwapChain2（待機オブジェクト）
#include <dcomp.h>
#include <wrl/client.h>

class RenderOutput
{
public:
	RenderOutput() = default;
	~RenderOutput() { Uninit(); }
	RenderOutput(const RenderOutput&) = delete;
	RenderOutput& operator=(const RenderOutput&) = delete;

	// Present の同期の間隔（モニターの書き換え何回につき1回出すか。1〜4）。
	// 描画の上限で、割り切れる値に揃えるために使う（設計メモ：フレームレート）。
	void SetSyncInterval(int n) { m_syncInterval = (n < 1) ? 1 : (n > 4 ? 4 : n); }

	// 「次の絵を渡せる」の待機オブジェクト。ループはメッセージと一緒にこれを待ち、
	// Present の中で止まらないようにする（同じスレッドの低レベルフックを止めないため）。
	// 作れなかった環境では nullptr（Present の中で待つ従来の動き）。
	HANDLE FrameWaitHandle() const { return m_frameWait; }
	// 次の絵を渡せるか（待たずに確かめる）。true なら必ず描くこと（印を消費するため）
	bool TryAcquireFrame();

	HWND Window() const { return m_hwnd; }
	int  Width()  const { return m_width; }
	int  Height() const { return m_height; }

private:
	friend class Renderer;   // 作る・描き先にする・Present するのは Renderer だけ

	HRESULT Init(ID3D11Device* device, IDCompositionDevice* dcomp, HWND hwnd, int width, int height);
	void    Uninit();
	ID3D11RenderTargetView* Rtv() const { return m_rtv.Get(); }
	void    Present();

	template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

	HWND   m_hwnd = nullptr;
	int    m_width = 0;
	int    m_height = 0;
	UINT   m_syncInterval = 1;      // Present の同期の間隔
	HANDLE m_frameWait = nullptr;   // 次の絵を渡せる印（待機オブジェクト）

	ComPtr<IDXGISwapChain1>        m_swapChain;
	ComPtr<ID3D11RenderTargetView> m_rtv;
	ComPtr<IDCompositionTarget>    m_dcompTarget;
	ComPtr<IDCompositionVisual>    m_dcompVisual;
};
