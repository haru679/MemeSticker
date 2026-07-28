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
#include <dxgi1_2.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <vector>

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

    int  Width()  const { return m_width; }
    int  Height() const { return m_height; }

private:
    HRESULT CreatePipeline();   // シェーダー・入力レイアウト・ブレンド等

    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    int m_width  = 0;
    int m_height = 0;

    // デバイス／スワップチェーン
    ComPtr<ID3D11Device>           m_device;
    ComPtr<ID3D11DeviceContext>    m_context;
    ComPtr<IDXGISwapChain1>        m_swapChain;
    ComPtr<ID3D11RenderTargetView> m_rtv;

    // DirectComposition（ウィンドウとスワップチェーンの接続係）
    ComPtr<IDCompositionDevice> m_dcompDevice;
    ComPtr<IDCompositionTarget> m_dcompTarget;
    ComPtr<IDCompositionVisual> m_dcompVisual;

    // 描画パイプライン
    ComPtr<ID3D11VertexShader> m_vs;
    ComPtr<ID3D11PixelShader>  m_ps;
    ComPtr<ID3D11InputLayout>  m_inputLayout;
    ComPtr<ID3D11Buffer>       m_vertexBuffer;   // 動的。フレーム内の全クワッドを一括転送
    ComPtr<ID3D11BlendState>   m_blendPremul;    // 事前乗算アルファ用ブレンド

    struct Vertex { float x, y; float r, g, b, a; };
    std::vector<Vertex> m_frameVerts;             // BeginFrame〜EndFrame間の蓄積
    static const UINT kMaxQuads = 1024;
};
