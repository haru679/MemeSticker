#include "Renderer.h"
#include <cmath>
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
    float  frameIndex;  // 何コマ目か
    float  additive;    // 1=光を足す（出力のアルファを0にして、下に足させる）
    float2 pad;
    float4 tint;        // 色と濃さの掛け算（1,1,1,1 で元のまま）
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
    float4 c = tex.Sample(smp, float3(i.uv, frameIndex));
    // 色を掛け、濃さを掛ける（事前乗算なので色にも濃さを掛ける）
    float4 o = float4(c.rgb * tint.rgb * tint.a, c.a * tint.a);
    // 光を足す時はアルファを0にする。合成（ONE / INV_SRC_ALPHA）で下が残り、色だけが足される
    o.a *= (1.0f - additive);
    return o;
}
)";

//------------------------------------------------------------
HRESULT Renderer::Init()
{
	//--- 1. デバイス作成（1回だけ。全部の出力で共有する）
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

	//--- 2. 合成デバイス（ウィンドウとスワップチェーンの接続係）。出力ごとに作らず共有する
	ComPtr<IDXGIDevice> dxgiDevice;
	hr = m_device.As(&dxgiDevice);                                          if (FAILED(hr)) return hr;
	hr = DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&m_dcompDevice));
	if (FAILED(hr)) return hr;

	//--- 3. 切り抜き用のラスタライザ（シザーを常に有効。切らない時は出力全体を指定）
	D3D11_RASTERIZER_DESC rd = {};
	rd.FillMode = D3D11_FILL_SOLID;
	rd.CullMode = D3D11_CULL_NONE;
	rd.DepthClipEnable = TRUE;
	rd.ScissorEnable = TRUE;
	hr = m_device->CreateRasterizerState(&rd, &m_rasterizer);
	if (FAILED(hr)) return hr;

	//--- 4. 描画パイプライン
	hr = CreatePipeline();
	if (FAILED(hr)) return hr;
	return CreateTexturePipeline();
}

//------------------------------------------------------------
RenderOutput* Renderer::CreateOutput(HWND hwnd, int width, int height)
{
	if (!m_device || !m_dcompDevice) return nullptr;
	auto out = std::make_unique<RenderOutput>();
	if (FAILED(out->Init(m_device.Get(), m_dcompDevice.Get(), hwnd, width, height))) return nullptr;
	m_outputs.push_back(std::move(out));
	return m_outputs.back().get();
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
int Renderer::CreateTextureArray(const uint8_t* rgba, int width, int height, int frameCount,
	bool premultiplied)
{
	ComPtr<ID3D11ShaderResourceView> srv = BuildTextureArray(rgba, width, height, frameCount, premultiplied);
	if (!srv) return -1;
	m_textures.push_back(TexEntry{ srv, frameCount });
	return (int)m_textures.size();   // 1始まり。取り出す側は -1 で引く
}

int Renderer::ReserveTexture()
{
	m_textures.push_back(TexEntry{ nullptr, 0 });   // 中身が入るまでは描かない
	return (int)m_textures.size();
}

bool Renderer::FillTextureArray(int texIndex, const uint8_t* rgba, int width, int height, int frameCount,
	bool premultiplied)
{
	const int i = texIndex - 1;
	if (i < 0 || i >= (int)m_textures.size() || m_textures[i].srv) return false;
	ComPtr<ID3D11ShaderResourceView> srv = BuildTextureArray(rgba, width, height, frameCount, premultiplied);
	if (!srv) return false;
	m_textures[i] = TexEntry{ srv, frameCount };
	return true;
}

Renderer::ComPtr<ID3D11ShaderResourceView> Renderer::BuildTextureArray(const uint8_t* rgba, int width, int height,
	int frameCount, bool premultiplied)
{
	if (!rgba || width <= 0 || height <= 0 || frameCount <= 0 || !m_device) return nullptr;

	// 全コマをプリマルチ済みに変換（DWM合成・ブレンドがプリマルチ前提）。掛け済みならそのまま使う
	const size_t frameBytes = (size_t)width * height * 4;
	std::vector<uint8_t> premulBuf;
	const uint8_t* pixels = rgba;
	if (!premultiplied) {
		premulBuf.resize(frameBytes * frameCount);
		for (size_t i = 0; i < premulBuf.size(); i += 4) {
			float a = rgba[i + 3] / 255.0f;
			premulBuf[i + 0] = (uint8_t)(rgba[i + 0] * a);
			premulBuf[i + 1] = (uint8_t)(rgba[i + 1] * a);
			premulBuf[i + 2] = (uint8_t)(rgba[i + 2] * a);
			premulBuf[i + 3] = rgba[i + 3];
		}
		pixels = premulBuf.data();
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
		subs[f].pSysMem = pixels + frameBytes * f;
		subs[f].SysMemPitch = width * 4;
	}

	ComPtr<ID3D11Texture2D> tex;
	if (FAILED(m_device->CreateTexture2D(&td, subs.data(), &tex))) return nullptr;

	// 配列テクスチャとして見るSRV
	D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
	srvDesc.Format = td.Format;
	srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
	srvDesc.Texture2DArray.MipLevels = 1;
	srvDesc.Texture2DArray.ArraySize = frameCount;

	ComPtr<ID3D11ShaderResourceView> srv;
	if (FAILED(m_device->CreateShaderResourceView(tex.Get(), &srvDesc, &srv))) return nullptr;
	return srv;
}

int Renderer::TextureFrameCount(int texIndex) const
{
	const int i = texIndex - 1;
	if (i < 0 || i >= (int)m_textures.size()) return 0;
	return m_textures[i].frameCount;
}

//------------------------------------------------------------
void Renderer::DrawTexturedQuad(const RECT& dst, int texIndex, int frameIndex,
	const float* tint, bool additive)
{
	const float corners[4][2] = {
		{ (float)dst.left,  (float)dst.top },    { (float)dst.right, (float)dst.top },
		{ (float)dst.left,  (float)dst.bottom }, { (float)dst.right, (float)dst.bottom },
	};
	DrawTexturedCorners(corners, texIndex, frameIndex, tint, additive);
}

//------------------------------------------------------------
// 中心の周りに4つの角を回してから描く。回すのは角の位置だけで、貼る絵（uv）はそのまま
void Renderer::DrawTexturedQuadRotated(float cx, float cy, float w, float h, float rotation,
	int texIndex, int frameIndex, const float* tint, bool additive)
{
	const float c = cosf(rotation), s = sinf(rotation);
	const float hw = w * 0.5f, hh = h * 0.5f;
	// 中心から見た角の位置（左上・右上・左下・右下）
	const float local[4][2] = { { -hw, -hh }, { hw, -hh }, { -hw, hh }, { hw, hh } };
	float corners[4][2];
	for (int k = 0; k < 4; ++k) {
		// 画面は下が +y なので、この式で時計回りに回る
		corners[k][0] = cx + local[k][0] * c - local[k][1] * s;
		corners[k][1] = cy + local[k][0] * s + local[k][1] * c;
	}
	DrawTexturedCorners(corners, texIndex, frameIndex, tint, additive);
}

//------------------------------------------------------------
void Renderer::DrawTexturedCorners(const float cornerPx[4][2], int texIndex, int frameIndex,
	const float* tint, bool additive)
{
	if (!m_cur) return;   // BeginFrame の外では描かない
	const float w = (float)m_cur->Width(), h = (float)m_cur->Height();

	// texIndexは1始まり。実配列は0始まりなので -1 して引く。
	const int i = texIndex - 1;
	if (i < 0 || i >= (int)m_textures.size()) return;
	if (!m_textures[i].srv) return;   // 番号だけ取って、まだ中身が無い（別の作業で読んでいる）

	// frameIndexを範囲内にクランプ（不正なコマ番号でも落ちない）
	int fc = m_textures[i].frameCount;
	if (frameIndex < 0) frameIndex = 0;
	if (frameIndex >= fc) frameIndex = fc - 1;

	// ピクセル座標 → NDC（いま描いている出力の大きさで割る）
	float nx[4], ny[4];
	for (int k = 0; k < 4; ++k) {
		nx[k] = cornerPx[k][0] / w * 2.0f - 1.0f;
		ny[k] = 1.0f - cornerPx[k][1] / h * 2.0f;
	}

	// 0=左上 1=右上 2=左下 3=右下 を、三角形2枚に分けて並べる
	const TexVertex verts[6] = {
		{ nx[0], ny[0], 0.0f, 0.0f }, { nx[1], ny[1], 1.0f, 0.0f }, { nx[2], ny[2], 0.0f, 1.0f },
		{ nx[2], ny[2], 0.0f, 1.0f }, { nx[1], ny[1], 1.0f, 0.0f }, { nx[3], ny[3], 1.0f, 1.0f },
	};

	D3D11_MAPPED_SUBRESOURCE mapped;
	if (FAILED(m_context->Map(m_texVertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
	memcpy(mapped.pData, verts, sizeof(verts));
	m_context->Unmap(m_texVertexBuffer.Get(), 0);

	// frameIndexを定数バッファへ
	TexConst cb{};
	cb.frameIndex = (float)frameIndex;
	cb.additive = additive ? 1.0f : 0.0f;
	for (int k = 0; k < 4; ++k) cb.tint[k] = tint ? tint[k] : 1.0f;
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
void Renderer::BeginFrame(RenderOutput& out, const float* clear)
{
	m_cur = &out;

	// 既定は完全透明でクリア。アルファ0のピクセル＝下（デスクトップや他のアプリ）がそのまま見える。
	// 疑似フルスクリーンのように不透明であるべき出力は、色を渡す
	const float transparent[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	ID3D11RenderTargetView* rtv = out.Rtv();
	m_context->OMSetRenderTargets(1, &rtv, nullptr);
	m_context->ClearRenderTargetView(rtv, clear ? clear : transparent);

	D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)out.Width(), (float)out.Height(), 0.0f, 1.0f };
	m_context->RSSetViewports(1, &vp);
	m_context->RSSetState(m_rasterizer.Get());
	SetClip(nullptr);   // 切り抜きは出力全体から始める

	// パイプライン（シェーダー等）は各Draw*が自分で設定する。
	// ここでは描画先・ビューポート・切り抜きだけ用意する。
}

//------------------------------------------------------------
// 描く範囲を絞る。出力からはみ出す分は削る。nullptr は出力全体
void Renderer::SetClip(const RECT* clip)
{
	if (!m_cur) return;
	D3D11_RECT r = { 0, 0, m_cur->Width(), m_cur->Height() };
	if (clip) {
		r.left = (clip->left > r.left) ? clip->left : r.left;
		r.top = (clip->top > r.top) ? clip->top : r.top;
		r.right = (clip->right < r.right) ? clip->right : r.right;
		r.bottom = (clip->bottom < r.bottom) ? clip->bottom : r.bottom;
		if (r.right < r.left) r.right = r.left;     // 重なりが無ければ何も描かない
		if (r.bottom < r.top) r.bottom = r.top;
	}
	m_clip = r;
	m_context->RSSetScissorRects(1, &r);
}

void Renderer::SetDrawClip(const RECT* clip)
{
	if (!m_cur) return;
	D3D11_RECT r = m_clip;
	if (clip) {
		if (clip->left > r.left) r.left = clip->left;
		if (clip->top > r.top) r.top = clip->top;
		if (clip->right < r.right) r.right = clip->right;
		if (clip->bottom < r.bottom) r.bottom = clip->bottom;
		if (r.right < r.left) r.right = r.left;
		if (r.bottom < r.top) r.bottom = r.top;
	}
	m_context->RSSetScissorRects(1, &r);
}

//------------------------------------------------------------
void Renderer::DrawQuad(const RECT& px, float r, float g, float b, float a)
{
	if (!m_cur) return;   // BeginFrame の外では描かない
	const float w = (float)m_cur->Width(), h = (float)m_cur->Height();

	// ピクセル座標 → NDC（-1〜+1、Yは上が+）
	const float x0 = (float)px.left / w * 2.0f - 1.0f;
	const float x1 = (float)px.right / w * 2.0f - 1.0f;
	const float y0 = 1.0f - (float)px.top / h * 2.0f;
	const float y1 = 1.0f - (float)px.bottom / h * 2.0f;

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
	// 各Drawが即描画するため、ここでまとめて描く処理は不要。描き先の出力を Present する
	if (!m_cur) return;
	m_cur->Present();
	m_cur = nullptr;
}

//------------------------------------------------------------
void Renderer::Uninit()
{
	m_cur = nullptr;
	m_outputs.clear();   // 出力（スワップチェーン・待機オブジェクト）を先に片付ける
	// ComPtrが解放を自動処理。明示破棄が必要になったらここへ。
	if (m_context) m_context->ClearState();
}
