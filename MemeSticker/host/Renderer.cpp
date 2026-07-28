#include "Renderer.h"
#include <d3dcompiler.h>

//============================================================
// 埋め込みシェーダー
//   頂点: すでにNDC変換済みの座標＋色を素通し
//   PS  : ★ここがプリマルチプライドアルファの本体。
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

//------------------------------------------------------------
HRESULT Renderer::Init(HWND hwnd, int width, int height)
{
    m_width  = width;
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
    sd.Width       = width;
    sd.Height      = height;
    sd.Format      = DXGI_FORMAT_B8G8R8A8_UNORM;         // BGRA（変換ループ不要になる）
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;                                  // フリップモデルは2枚以上必須
    sd.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    sd.AlphaMode   = DXGI_ALPHA_MODE_PREMULTIPLIED;      // ★透明ウィンドウの鍵
    hr = factory->CreateSwapChainForComposition(m_device.Get(), &sd, nullptr, &m_swapChain);
    if (FAILED(hr)) return hr;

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
    return CreatePipeline();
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
    bd.ByteWidth      = sizeof(Vertex) * 6 * kMaxQuads;
    bd.Usage          = D3D11_USAGE_DYNAMIC;
    bd.BindFlags      = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = m_device->CreateBuffer(&bd, nullptr, &m_vertexBuffer);
    if (FAILED(hr)) return hr;

    //--- プリマルチプライドアルファ用ブレンド
    //    out = src.rgb(乗算済) + dst.rgb * (1 - src.a)
    D3D11_BLEND_DESC blend = {};
    blend.RenderTarget[0].BlendEnable           = TRUE;
    blend.RenderTarget[0].SrcBlend              = D3D11_BLEND_ONE;
    blend.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
    blend.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
    blend.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
    blend.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
    blend.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = m_device->CreateBlendState(&blend, &m_blendPremul);
    if (FAILED(hr)) return hr;

    m_frameVerts.reserve(6 * 64);
    return S_OK;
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

    m_context->IASetInputLayout(m_inputLayout.Get());
    m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_context->VSSetShader(m_vs.Get(), nullptr, 0);
    m_context->PSSetShader(m_ps.Get(), nullptr, 0);
    m_context->OMSetBlendState(m_blendPremul.Get(), nullptr, 0xffffffff);

    m_frameVerts.clear();
}

//------------------------------------------------------------
void Renderer::DrawQuad(const RECT& px, float r, float g, float b, float a)
{
    if (m_frameVerts.size() / 6 >= kMaxQuads) return;

    // ピクセル座標 → NDC（-1〜+1、Yは上が+）
    const float x0 =  (float)px.left   / m_width  * 2.0f - 1.0f;
    const float x1 =  (float)px.right  / m_width  * 2.0f - 1.0f;
    const float y0 =  1.0f - (float)px.top    / m_height * 2.0f;
    const float y1 =  1.0f - (float)px.bottom / m_height * 2.0f;

    const Vertex lt = { x0, y0, r, g, b, a };
    const Vertex rt = { x1, y0, r, g, b, a };
    const Vertex lb = { x0, y1, r, g, b, a };
    const Vertex rb = { x1, y1, r, g, b, a };

    m_frameVerts.push_back(lt); m_frameVerts.push_back(rt); m_frameVerts.push_back(lb);
    m_frameVerts.push_back(lb); m_frameVerts.push_back(rt); m_frameVerts.push_back(rb);
}

//------------------------------------------------------------
void Renderer::EndFrame()
{
    if (!m_frameVerts.empty())
    {
        D3D11_MAPPED_SUBRESOURCE mapped;
        if (SUCCEEDED(m_context->Map(m_vertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            memcpy(mapped.pData, m_frameVerts.data(), sizeof(Vertex) * m_frameVerts.size());
            m_context->Unmap(m_vertexBuffer.Get(), 0);

            const UINT stride = sizeof(Vertex), offset = 0;
            ID3D11Buffer* vb = m_vertexBuffer.Get();
            m_context->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
            m_context->Draw((UINT)m_frameVerts.size(), 0);
        }
    }

    // GPU上の絵がそのままDWM合成へ渡る。CPUコピー・GDIは一切なし。
    m_swapChain->Present(1, 0);
}

//------------------------------------------------------------
void Renderer::Uninit()
{
    // ComPtrが解放を自動処理。明示破棄が必要になったらここへ。
    if (m_context) m_context->ClearState();
}
