//============================================================
// MemeSticker の入口
//   ウィンドウを作って片付けるWinAPIの命令だけを置き、中身はAppに任せる
//   多重起動の確認→ウィンドウを作る→AppInit→AppRun→AppShutdown→ウィンドウを片付ける
//============================================================
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "App.h"


//------------------------------------------------------------
// エントリポイント
//------------------------------------------------------------
int WINAPI wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int)   // 注釈は Windows の宣言とそろえる
{
	// 多重起動を防止
	if (!IsFirstInstance()) {
		return 0;
	}

	// DPIスケーリング環境でも物理ピクセルで扱う宣言(マニフェストでも可)
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

	//--- ウィンドウクラス登録
	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = WndProc;
	wc.hInstance = hInstance;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.hIcon = LoadIconW(hInstance, L"APPICON");   // res\MemeSticker.rc
	wc.lpszClassName = kClassName;
	RegisterClassExW(&wc);

	// プライマリモニタだけを覆う(マルチモニタには対応していない)
	const int screenW = GetSystemMetrics(SM_CXSCREEN);
	const int screenH = GetSystemMetrics(SM_CYSCREEN);

	//--- ウィンドウ生成
	//  WS_EX_NOREDIRECTIONBITMAP : GDI描画面を作らない=表示内容はDCompが100%供給
	//  WS_EX_LAYERED             : クリック透過(WS_EX_TRANSPARENT)を機能させる土台
	//  WS_EX_TRANSPARENT         : 初期=全面素通し。フックが図形上で動的に外す
	//  WS_EX_TOPMOST             : 常に最前面
	//  WS_EX_TOOLWINDOW          : タスクバーに出さない(常駐アプリのため)
	HWND hWnd = CreateWindowExW(
		WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW,
		kClassName, L"MemeSticker Host",
		WS_POPUP,
		0, 0, screenW, screenH,
		nullptr, nullptr, hInstance, nullptr);
	if (!hWnd) return -1;

	//--- デスクトップ層のウィンドウ(一番下。常に手前にはしない＝他のアプリより奥に描ける)
	//  WS_EX_NOACTIVATE  : 触っても前面にならない
	//  WS_EX_TRANSPARENT : 初期=全面素通し。フックが、見えているステッカーの上で外す
	{
		WNDCLASSEXW dwc = wc;
		dwc.lpfnWndProc = DesktopWndProc;
		dwc.lpszClassName = kDesktopClassName;
		RegisterClassExW(&dwc);
	}
	HWND hDesktop = CreateWindowExW(
		WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
		kDesktopClassName, L"MemeSticker Desktop",
		WS_POPUP,
		0, 0, screenW, screenH,
		nullptr, nullptr, hInstance, nullptr);
	if (!hDesktop) return -1;

	//--- 疑似フルスクリーン層のウィンドウ(普通のウィンドウ。物がある間だけ出す)
	//  WS_EX_APPWINDOW          : Alt+Tab とタスクバーに出す(出している間だけ)
	//  WS_EX_NOREDIRECTIONBITMAP: 中身は DirectComposition が出す(GDI の描画面を作らない)
	//  レイヤードにしない：クリックは普通のウィンドウとして OS が届ける
	{
		WNDCLASSEXW fwc = wc;
		fwc.lpfnWndProc = FullWndProc;
		fwc.lpszClassName = kFullClassName;
		fwc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
		RegisterClassExW(&fwc);
	}
	HWND hFull = CreateWindowExW(
		WS_EX_APPWINDOW | WS_EX_NOREDIRECTIONBITMAP,
		kFullClassName, L"MemeSticker",
		WS_POPUP,
		0, 0, screenW, screenH,
		nullptr, nullptr, hInstance, nullptr);
	if (!hFull) return -1;

	// アプリケーション
	if (!AppInit(hInstance, hWnd, hDesktop, hFull, screenW, screenH)) return -1;
	AppRun();
	AppShutdown();

	// 作ったウィンドウとクラスを片付ける
	DestroyWindow(hDesktop);
	DestroyWindow(hFull);
	UnregisterClassW(kClassName, hInstance);
	UnregisterClassW(kDesktopClassName, hInstance);
	UnregisterClassW(kFullClassName, hInstance);
	return 0;
}
