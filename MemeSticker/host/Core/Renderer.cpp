#include "Renderer.h"
#include <d3dcompiler.h>

//============================================================
// 埋め込みシェーダー
//   頂点: すでにNDC変換済みの座標＋色を素通し
//   PS  : ここがプリマルチプライドアルファの本体。
//         rgbにaを掛けて出力する（DWM合成の受け取り形式）
//============================================================
static const char kShaderSrc[] = R"(
struct VSIn  { float2 pos : POSITION; float4 col : COLOR; };
struct PSIn  { float4 pos : SV_POSITION; float4 col : COLOR; };

PSIn VSMain(VSIn i)
{
    PSIn o;
    o.pos = float4(i.pos, 0.0f, 1.0f);
    o.col = i.col;
    return o;
}

float4 PSMain(PSIn i) : SV_TARGET
{
    return float4(i.col.rgb * i.col.a, i.col.a);   // 事前乗算
}
)";

//============================================================
// 埋め込みシェーダー（テクスチャ配列）
//   静止画・GIF・スプライトを「複数コマのテクスチャ配列」で統一。
//   frameIndex(定数バッファ)で何コマ目を描くか指定する（静止画は0）。
//============================================================
static const char kTexShaderSrc[] = R"(
Texture2DArray tex : register(t0);
SamplerState   smp : register(s0);

cbuffer CB : register(b0)
{
    float frameIndex;   // 何コマ目か
    float3 pad;
};

struct VSIn  { float2 pos : POSITION; float2 uv : TEXCOORD; };
struct PSIn  { float4 pos : SV_POSITION; float2 uv : TEXCOORD; };

PSIn VSMain(VSIn i)
{
    PSIn o;
    o.pos = float4(i.pos, 0.0f, 1.0f);
    o.uv  = i.uv;
    return o;
}

float4 PSMain(PSIn i) : SV_TARGET
{
    // 配列テクスチャの frameIndex 層をサンプリング（格納時にプリマルチ済み）
    return tex.Sample(smp, float3(i.uv, frameIndex));
}
)";

//------------------------------------------------------------
HRESULT Renderer::Init(HWND hwnd, int width, int height)
{
	m_width = width;
	m_height = height;

	//--- 1. デバイス作成（1回だけ。プロトタイプの二重生成リークを解消）
	//    D3D11_CREATE_DEVICE_BGRA_SUPPORT は DirectComposition 連携の必須フラグ
	UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#if defined(_DEBUG)
	flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
	HRESULT hr = D3D11CreateDevice(
		nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
		nullptr, 0, D3D11_SDK_VERSION, &m_device, nullptr, &m_context);
#if defined(_DEBUG)
	if (FAILED(hr)) {   // デバッグレイヤ未導入の環境向けフォールバック
		flags &= ~D3D11_CREATE_DEVICE_DEBUG;
		hr = D3D11CreateDevice(
			nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
			nullptr, 0, D3D11_SDK_VERSION, &m_device, nullptr, &m_context);
	}
#endif
	if (FAILED(hr)) return hr;

	//--- 2. 合成用スワップチェーン
	//    CreateSwapChainForHwnd ではなく ForComposition を使うのがポイント。
	//    出力先ウィンドウを持たず、DCompのVisual経由で画面に載る。
	ComPtr<IDXGIDevice>  dxgiDevice;
	ComPtr<IDXGIAdapter> adapter;
	ComPtr<IDXGIFactory2> factory;
	hr = m_device.As(&dxgiDevice);                       if (FAILED(hr)) return hr;
	hr = dxgiDevice->GetAdapter(&adapter);               if (FAILED(hr)) return hr;
	hr = adapter->GetParent(IID_PPV_ARGS(&factory));     if (FAILED(hr)) return hr;

	DXGI_SWAP_CHAIN_DESC1 sd = {};
	sd.Width = width;
	sd.Height = height;
	sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;         // BGRA（変換ループ不要になる）
	sd.SampleDesc.Count = 1;
	sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	sd.BufferCount = 2;                                  // フリップモデルは2枚以上必須
	sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
	sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;      // ★透明ウィンドウの鍵
	// 「次の絵を渡せる」ことを待てる印（待機オブジェクト）を使う。
	// Present の中で待つと、同じスレッドの低レベルフックが止まり、OS全体のマウスや
	// キーが遅れる。待機オブジェクトならメッセージと一緒に待てるので、待っている間も
	// フックは動き続ける（設計メモ：フレームレート）。
	sd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
	hr = factory->CreateSwapChainForComposition(m_device.Get(), &sd, nullptr, &m_swapChain);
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
	hr = m_swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));          if (FAILED(hr)) return hr;
	hr = m_device->CreateRenderTargetView(backBuffer.Get(), nullptr, &m_rtv);
	if (FAILED(hr)) return hr;

	//--- 3. DirectComposition でウィンドウと接続
	hr = DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&m_dcompDevice));
	if (FAILED(hr)) return hr;
	hr = m_dcompDevice->CreateTargetForHwnd(hwnd, TRUE, &m_dcompTarget); if (FAILED(hr)) return hr;
	hr = m_dcompDevice->CreateVisual(&m_dcompVisual);                    if (FAILED(hr)) return hr;
	hr = m_dcompVisual->SetContent(m_swapChain.Get());                   if (FAILED(hr)) return hr;
	hr = m_dcompTarget->SetRoot(m_dcompVisual.Get());                    if (FAILED(hr)) return hr;
	hr = m_dcompDevice->Commit();                                        if (FAILED(hr)) return hr;

	//--- 4. 描画パイプライン
	hr = CreatePipeline();
	if (FAILED(hr)) return hr;
	return CreateTexturePipeline();
}

//------------------------------------------------------------
HRESULT Renderer::CreatePipeline()
{
	HRESULT hr = S_OK;

	//--- シェーダーコンパイル（外部.hlsl不要の埋め込み方式）
	ComPtr<ID3DBlob> vsBlob, psBlob, err;
	hr = D3DCompile(kShaderSrc, sizeof(kShaderSrc) - 1, nullptr, nullptr, nullptr,
		"VSMain", "vs_4_0", 0, 0, &vsBlob, &err);
	if (FAILED(hr)) return hr;
	hr = D3DCompile(kShaderSrc, sizeof(kShaderSrc) - 1, nullptr, nullptr, nullptr,
		"PSMain", "ps_4_0", 0, 0, &psBlob, &err);
	if (FAILED(hr)) return hr;

	hr = m_device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &m_vs);
	if (FAILED(hr)) return hr;
	hr = m_device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &m_ps);
	if (FAILED(hr)) return hr;

	D3D11_INPUT_ELEMENT_DESC layout[] = {
		{ "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
	};
	hr = m_device->CreateInputLayout(layout, _countof(layout),
		vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &m_inputLayout);
	if (FAILED(hr)) return hr;

	//--- 動的頂点バッファ（フレーム内の全クワッドを一括アップロード）
	D3D11_BUFFER_DESC bd = {};
	bd.ByteWidth = sizeof(Vertex) * 6;   // 1クワッド(6頂点)。即描画なので1枚ぶんで足りる
	bd.Usage = D3D11_USAGE_DYNAMIC;
	bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	hr = m_device->CreateBuffer(&bd, nullptr, &m_vertexBuffer);
	if (FAILED(hr)) return hr;

	//--- プリマルチプライドアルファ用ブレンド
	//    out = src.rgb(乗算済) + dst.rgb * (1 - src.a)
	D3D11_BLEND_DESC blend = {};
	blend.RenderTarget[0].BlendEnable = TRUE;
	blend.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
	blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
	blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
	blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
	blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	hr = m_device->CreateBlendState(&blend, &m_blendPremul);
	if (FAILED(hr)) return hr;

	return S_OK;
}

//------------------------------------------------------------
HRESULT Renderer::CreateTexturePipeline()
{
	HRESULT hr = S_OK;

	// シェーダーコンパイル（テクスチャ用・埋め込み）
	ComPtr<ID3DBlob> vsBlob, psBlob, err;
	hr = D3DCompile(kTexShaderSrc, sizeof(kTexShaderSrc) - 1, nullptr, nullptr, nullptr,
		"VSMain", "vs_4_0", 0, 0, &vsBlob, &err);
	if (FAILED(hr)) return hr;
	hr = D3DCompile(kTexShaderSrc, sizeof(kTexShaderSrc) - 1, nullptr, nullptr, nullptr,
		"PSMain", "ps_4_0", 0, 0, &psBlob, &err);
	if (FAILED(hr)) return hr;

	hr = m_device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &m_texVs);
	if (FAILED(hr)) return hr;
	hr = m_device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &m_texPs);
	if (FAILED(hr)) return hr;

	D3D11_INPUT_ELEMENT_DESC layout[] = {
		{ "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	};
	hr = m_device->CreateInputLayout(layout, _countof(layout),
		vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &m_texInputLayout);
	if (FAILED(hr)) return hr;

	// 1クワッド(6頂点)ぶんの動的頂点バッファ
	D3D11_BUFFER_DESC bd = {};
	bd.ByteWidth = sizeof(TexVertex) * 6;
	bd.Usage = D3D11_USAGE_DYNAMIC;
	bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	hr = m_device->CreateBuffer(&bd, nullptr, &m_texVertexBuffer);
	if (FAILED(hr)) return hr;

	// frameIndexを渡す定数バッファ
	D3D11_BUFFER_DESC cbd = {};
	cbd.ByteWidth = sizeof(TexConst);
	cbd.Usage = D3D11_USAGE_DYNAMIC;
	cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	hr = m_device->CreateBuffer(&cbd, nullptr, &m_texConstBuffer);
	if (FAILED(hr)) return hr;

	// サンプラー（線形補間・端はクランプ）
	D3D11_SAMPLER_DESC sm = {};
	sm.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	sm.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
	sm.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
	sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sm.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sm.MaxLOD = D3D11_FLOAT32_MAX;
	hr = m_device->CreateSamplerState(&sm, &m_sampler);
	if (FAILED(hr)) return hr;

	return S_OK;
}

//------------------------------------------------------------
int Renderer::CreateTextureArray(const uint8_t* rgba, int width, int height, int frameCount)
{
	if (!rgba || width <= 0 || height <= 0 || frameCount <= 0) return -1;

	// 全コマをプリマルチ済みに変換（DWM合成・ブレンドがプリマルチ前提）
	const size_t frameBytes = (size_t)width * height * 4;
	std::vector<uint8_t> premul(frameBytes * frameCount);
	for (size_t i = 0; i < premul.size(); i += 4) {
		float a = rgba[i + 3] / 255.0f;
		premul[i + 0] = (uint8_t)(rgba[i + 0] * a);
		premul[i + 1] = (uint8_t)(rgba[i + 1] * a);
		premul[i + 2] = (uint8_t)(rgba[i + 2] * a);
		premul[i + 3] = rgba[i + 3];
	}

	// ArraySize=frameCount のテクスチャ配列（静止画はframeCount=1）
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = width;
	td.Height = height;
	td.MipLevels = 1;
	td.ArraySize = frameCount;
	td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_IMMUTABLE;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

	// 各コマを別サブリソースとして渡す
	std::vector<D3D11_SUBRESOURCE_DATA> subs(frameCount);
	for (int f = 0; f < frameCount; ++f) {
		subs[f].pSysMem = premul.data() + frameBytes * f;
		subs[f].SysMemPitch = width * 4;
	}

	ComPtr<ID3D11Texture2D> tex;
	if (FAILED(m_device->CreateTexture2D(&td, subs.data(), &tex))) return -1;

	// 配列テクスチャとして見るSRV
	D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
	srvDesc.Format = td.Format;
	srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
	srvDesc.Texture2DArray.MipLevels = 1;
	srvDesc.Texture2DArray.ArraySize = frameCount;

	ComPtr<ID3D11ShaderResourceView> srv;
	if (FAILED(m_device->CreateShaderResourceView(tex.Get(), &srvDesc, &srv))) return -1;

	m_textures.push_back(TexEntry{ srv, frameCount });
	return (int)m_textures.size();   // 1始まり。取り出す側は -1 で引く
}

int Renderer::TextureFrameCount(int texIndex) const
{
	const int i = texIndex - 1;
	if (i < 0 || i >= (int)m_textures.size()) return 0;
	return m_textures[i].frameCount;
}

//------------------------------------------------------------
void Renderer::DrawTexturedQuad(const RECT& dst, int texIndex, int frameIndex)
{
	// texIndexは1始まり。実配列は0始まりなので -1 して引く。
	const int i = texIndex - 1;
	if (i < 0 || i >= (int)m_textures.size()) return;

	// frameIndexを範囲内にクランプ（不正なコマ番号でも落ちない）
	int fc = m_textures[i].frameCount;
	if (frameIndex < 0) frameIndex = 0;
	if (frameIndex >= fc) frameIndex = fc - 1;

	// ピクセル座標 → NDC
	const float x0 = (float)dst.left / m_width * 2.0f - 1.0f;
	const float x1 = (float)dst.right / m_width * 2.0f - 1.0f;
	const float y0 = 1.0f - (float)dst.top / m_height * 2.0f;
	const float y1 = 1.0f - (float)dst.bottom / m_height * 2.0f;

	const TexVertex verts[6] = {
		{ x0, y0, 0.0f, 0.0f }, { x1, y0, 1.0f, 0.0f }, { x0, y1, 0.0f, 1.0f },
		{ x0, y1, 0.0f, 1.0f }, { x1, y0, 1.0f, 0.0f }, { x1, y1, 1.0f, 1.0f },
	};

	D3D11_MAPPED_SUBRESOURCE mapped;
	if (FAILED(m_context->Map(m_texVertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
	memcpy(mapped.pData, verts, sizeof(verts));
	m_context->Unmap(m_texVertexBuffer.Get(), 0);

	// frameIndexを定数バッファへ
	TexConst cb{ (float)frameIndex, {0,0,0} };
	if (SUCCEEDED(m_context->Map(m_texConstBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
		memcpy(mapped.pData, &cb, sizeof(cb));
		m_context->Unmap(m_texConstBuffer.Get(), 0);
	}

	// テクスチャパイプラインに切り替えて即Draw
	m_context->IASetInputLayout(m_texInputLayout.Get());
	m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	m_context->VSSetShader(m_texVs.Get(), nullptr, 0);
	m_context->PSSetShader(m_texPs.Get(), nullptr, 0);
	m_context->OMSetBlendState(m_blendPremul.Get(), nullptr, 0xffffffff);

	const UINT stride = sizeof(TexVertex), offset = 0;
	ID3D11Buffer* vb = m_texVertexBuffer.Get();
	m_context->IASetVertexBuffers(0, 1, &vb, &stride, &offset);

	ID3D11Buffer* cbuf = m_texConstBuffer.Get();
	m_context->PSSetConstantBuffers(0, 1, &cbuf);

	ID3D11ShaderResourceView* srv = m_textures[i].srv.Get();
	m_context->PSSetShaderResources(0, 1, &srv);
	ID3D11SamplerState* smp = m_sampler.Get();
	m_context->PSSetSamplers(0, 1, &smp);

	m_context->Draw(6, 0);
}

//------------------------------------------------------------
void Renderer::BeginFrame()
{
	// 完全透明でクリア。アルファ0のピクセル＝下のデスクトップがそのまま見える。
	const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	ID3D11RenderTargetView* rtv = m_rtv.Get();
	m_context->OMSetRenderTargets(1, &rtv, nullptr);
	m_context->ClearRenderTargetView(rtv, clear);

	D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)m_width, (float)m_height, 0.0f, 1.0f };
	m_context->RSSetViewports(1, &vp);

	// パイプライン（シェーダー等）は各Draw*が自分で設定する。
	// ここでは描画先とビューポートだけ用意する。
}

//------------------------------------------------------------
void Renderer::DrawQuad(const RECT& px, float r, float g, float b, float a)
{
	// ピクセル座標 → NDC（-1〜+1、Yは上が+）
	const float x0 = (float)px.left / m_width * 2.0f - 1.0f;
	const float x1 = (float)px.right / m_width * 2.0f - 1.0f;
	const float y0 = 1.0f - (float)px.top / m_height * 2.0f;
	const float y1 = 1.0f - (float)px.bottom / m_height * 2.0f;

	const Vertex verts[6] = {
		{ x0, y0, r, g, b, a }, { x1, y0, r, g, b, a }, { x0, y1, r, g, b, a },
		{ x0, y1, r, g, b, a }, { x1, y0, r, g, b, a }, { x1, y1, r, g, b, a },
	};

	D3D11_MAPPED_SUBRESOURCE mapped;
	if (FAILED(m_context->Map(m_vertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
	memcpy(mapped.pData, verts, sizeof(verts));
	m_context->Unmap(m_vertexBuffer.Get(), 0);

	// 色パイプラインを設定して即描画（台帳順＝描画順を保証）
	m_context->IASetInputLayout(m_inputLayout.Get());
	m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	m_context->VSSetShader(m_vs.Get(), nullptr, 0);
	m_context->PSSetShader(m_ps.Get(), nullptr, 0);
	m_context->OMSetBlendState(m_blendPremul.Get(), nullptr, 0xffffffff);

	const UINT stride = sizeof(Vertex), offset = 0;
	ID3D11Buffer* vb = m_vertexBuffer.Get();
	m_context->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
	m_context->Draw(6, 0);
}

//------------------------------------------------------------
void Renderer::EndFrame()
{
	// 各Drawが即描画するため、ここでまとめて描く処理は不要。
	// GPU上の絵がそのままDWM合成へ渡る。CPUコピー・GDIは一切なし。
	// 同期の間隔：書き換え何回につき1回出すか（描画の上限で決まる。既定は毎回）
	m_swapChain->Present(m_syncInterval, 0);
}

//------------------------------------------------------------
// 次の絵を渡せるか（待たずに確かめる）。渡せる時は true で、その権利を使うこと
// （確かめると印が消費されるので、true の後は必ず描く）。
// 待機オブジェクトが無い環境では常に true（Present の中で待つ従来の動き）。
bool Renderer::TryAcquireFrame()
{
	if (!m_frameWait) return true;
	return WaitForSingleObjectEx(m_frameWait, 0, FALSE) == WAIT_OBJECT_0;
}

void Renderer::Uninit()
{
	if (m_frameWait) { CloseHandle(m_frameWait); m_frameWait = nullptr; }
	// ComPtrが解放を自動処理。明示破棄が必要になったらここへ。
	if (m_context) m_context->ClearState();
}
