#include "RenderOutput.h"

//------------------------------------------------------------
HRESULT RenderOutput::Init(ID3D11Device* device, IDCompositionDevice* dcomp, HWND hwnd, int width, int height)
{
	m_hwnd = hwnd;
	m_width = width;
	m_height = height;

	ComPtr<IDXGIDevice>   dxgiDevice;
	ComPtr<IDXGIAdapter>  adapter;
	ComPtr<IDXGIFactory2> factory;
	HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&dxgiDevice)); if (FAILED(hr)) return hr;
	hr = dxgiDevice->GetAdapter(&adapter);                           if (FAILED(hr)) return hr;
	hr = adapter->GetParent(IID_PPV_ARGS(&factory));                 if (FAILED(hr)) return hr;

	//--- 合成用スワップチェーン
	//    CreateSwapChainForHwnd ではなく ForComposition を使うのがポイント。
	//    出力先ウィンドウを持たず、DCompのVisual経由で画面に載る。
	DXGI_SWAP_CHAIN_DESC1 sd = {};
	sd.Width = width;
	sd.Height = height;
	sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;         // BGRA（変換ループ不要になる）
	sd.SampleDesc.Count = 1;
	sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	sd.BufferCount = 2;                              // フリップモデルは2枚以上必須
	sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
	sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;   // ★透明ウィンドウの鍵
	// 「次の絵を渡せる」ことを待てる印（待機オブジェクト）を使う。
	// Present の中で待つと、同じスレッドの低レベルフックが止まり、OS全体のマウスや
	// キーが遅れる。待機オブジェクトならメッセージと一緒に待てるので、待っている間も
	// フックは動き続ける（設計メモ：フレームレート）。
	sd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
	hr = factory->CreateSwapChainForComposition(device, &sd, nullptr, &m_swapChain);
	if (FAILED(hr)) return hr;

	// 待ち行列を1枚にする（既定は3枚）。入力から画面までの遅れが短くなり、
	// 描く間隔がモニターの書き換えに揃う。待機オブジェクトは作り直さず使い回す
	{
		ComPtr<IDXGISwapChain2> sc2;
		if (SUCCEEDED(m_swapChain.As(&sc2))) {
			sc2->SetMaximumFrameLatency(1);
			m_frameWait = sc2->GetFrameLatencyWaitableObject();
		}
	}

	ComPtr<ID3D11Texture2D> backBuffer;
	hr = m_swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));   if (FAILED(hr)) return hr;
	hr = device->CreateRenderTargetView(backBuffer.Get(), nullptr, &m_rtv);
	if (FAILED(hr)) return hr;

	//--- DirectComposition でウィンドウと接続（合成デバイスは Renderer が共有で持つ）
	hr = dcomp->CreateTargetForHwnd(hwnd, TRUE, &m_dcompTarget); if (FAILED(hr)) return hr;
	hr = dcomp->CreateVisual(&m_dcompVisual);                    if (FAILED(hr)) return hr;
	hr = m_dcompVisual->SetContent(m_swapChain.Get());           if (FAILED(hr)) return hr;
	hr = m_dcompTarget->SetRoot(m_dcompVisual.Get());            if (FAILED(hr)) return hr;
	return dcomp->Commit();
}

//------------------------------------------------------------
void RenderOutput::Present()
{
	// GPU上の絵がそのままDWM合成へ渡る。CPUコピー・GDIは一切なし。
	// 同期の間隔：書き換え何回につき1回出すか（描画の上限で決まる。既定は毎回）
	if (m_swapChain) m_swapChain->Present(m_syncInterval, 0);
}

//------------------------------------------------------------
// 次の絵を渡せるか（待たずに確かめる）。渡せる時は true で、その権利を使うこと
// （確かめると印が消費されるので、true の後は必ず描く）。
// 待機オブジェクトが無い環境では常に true（Present の中で待つ従来の動き）。
bool RenderOutput::TryAcquireFrame()
{
	if (!m_frameWait) return true;
	return WaitForSingleObjectEx(m_frameWait, 0, FALSE) == WAIT_OBJECT_0;
}

//------------------------------------------------------------
void RenderOutput::Uninit()
{
	if (m_frameWait) { CloseHandle(m_frameWait); m_frameWait = nullptr; }
	m_dcompVisual.Reset();
	m_dcompTarget.Reset();
	m_rtv.Reset();
	m_swapChain.Reset();
}
