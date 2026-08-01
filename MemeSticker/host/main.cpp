//============================================================
// MemeSticker ホスト基盤（最小構成）
//   - 全画面透明ウィンドウ（DirectComposition + WS_EX_LAYERED）
//   - クリック透過は低レベルマウスフック方式（WH_MOUSE_LL）
//     ・基本は全面素通し（WS_EX_TRANSPARENT）
//     ・カーソルが図形上に来た時だけTRANSPARENTを外して掴めるようにする
//   - ホットキー: Ctrl+Alt+Q 終了 / Ctrl+Alt+S 表示トグル / Ctrl+Alt+D 対話-鑑賞トグル
//
// ビルド: VS2026 / x64 / サブシステム:Windows / /utf-8
//============================================================
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include "Renderer.h"
#include "SurfaceManager.h"
#include "Placement.h"

#pragma comment(lib, "user32.lib")

namespace {

	const wchar_t* kClassName = L"MemeStickerHost";
	const int      kHotkeyQuitId = 1;   // Ctrl+Alt+Q で終了
	const int      kHotkeyToggleId = 2;   // Ctrl+Alt+S で表示/非表示トグル
	const int      kHotkeyInteractId = 3;   // Ctrl+Alt+D で 対話/鑑賞（フックON/OFF）トグル

	Renderer       g_renderer;
	SurfaceManager g_surfaces;
	bool           g_needsRedraw = true;    // ダーティフラグ（変化があった時だけ描画）
	bool           g_overlayVisible = true;    // オーバーレイの表示状態
	HHOOK          g_mouseHook = nullptr; // 低レベルマウスフックのハンドル
	HWND           g_hWnd = nullptr; // フックからスタイルを操作するために保持
	bool           g_hookActive = true;    // マウスフックが有効か（鑑賞モードでOFF）
	HMODULE		   g_pluginDll = nullptr;
	IPlugin		   g_plugin = {};
} // namespace

//------------------------------------------------------------
// 低レベルマウスフック（クリック透過の心臓部）
//   システム全体のマウス入力が目的地に届く前にここを通る。
//   カーソル座標を台帳(SurfaceManager)に問い合わせ、
//   矩形上ならTRANSPARENTを外して受ける／矩形外なら付けて素通し。
//   入力自体は常にCallNextHookExで通す（監視のみ・横取りしない）。
//   ※判定はSurfaceに丸投げし、フック内は矩形判定のみで軽量を厳守。
//------------------------------------------------------------
LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam)
{
	if (nCode == HC_ACTION) {
		MSLLHOOKSTRUCT* ms = (MSLLHOOKSTRUCT*)lParam;   // カーソル座標(スクリーン)
		int x = ms->pt.x;
		int y = ms->pt.y;

		// 台帳に「この座標は図形の上か？」を問い合わせる（軽い矩形判定のみ）
		bool onSurface = g_surfaces.HitTest(x, y) || g_surfaces.IsDragging();

		// 現在のスタイルを読み、必要な時だけ切り替える（毎回SetWindowLongしない）
		LONG_PTR ex = GetWindowLongPtrW(g_hWnd, GWL_EXSTYLE);
		bool isTransparent = (ex & WS_EX_TRANSPARENT) != 0;

		if (onSurface && isTransparent) {
			// 図形の上に入った → TRANSPARENTを外して受ける状態に
			SetWindowLongPtrW(g_hWnd, GWL_EXSTYLE, ex & ~WS_EX_TRANSPARENT);
		}
		else if (!onSurface && !isTransparent) {
			// 図形の外に出た → TRANSPARENTを付けて素通しに戻す
			SetWindowLongPtrW(g_hWnd, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
		}
	}
	return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);   // 入力は常に通す（監視のみ）
}

//------------------------------------------------------------
// マウスフックの登録/解除トグル（対話⇄鑑賞）
//------------------------------------------------------------
void SetHook(bool enable, HINSTANCE hInst)
{
	if (enable && !g_mouseHook) {
		g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, hInst, 0);
	}
	else if (!enable && g_mouseHook) {
		UnhookWindowsHookEx(g_mouseHook);
		g_mouseHook = nullptr;
		// フックを切る時、TRANSPARENTを付けた状態(全面素通し)に戻す
		LONG_PTR ex = GetWindowLongPtrW(g_hWnd, GWL_EXSTYLE);
		SetWindowLongPtrW(g_hWnd, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
	}
}

//------------------------------------------------------------
// ウィンドウプロシージャ
//------------------------------------------------------------
LRESULT CALLBACK WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg)
	{


		//--------------------------------------------------------
		// マウス入力（TRANSPARENTを外している間＝図形上だけ届く）
		//--------------------------------------------------------
	case WM_LBUTTONDOWN:
	{
		int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
		if (g_surfaces.BeginDrag(x, y)) {
			SetCapture(hWnd);           // ウィンドウ外でもMOUSEMOVEを受け続ける
			g_needsRedraw = true;
		}
		return 0;
	}
	case WM_MOUSEMOVE:
	{
		if (g_surfaces.IsDragging()) {
			g_surfaces.UpdateDrag(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
			g_needsRedraw = true;       // 変化があったフレームだけ再描画される
		}
		return 0;
	}
	case WM_LBUTTONUP:
	{
		if (g_surfaces.IsDragging()) {
			g_surfaces.EndDrag();
			ReleaseCapture();
		}
		return 0;
	}

	//--------------------------------------------------------
	// グローバルホットキー（フォーカス不要・常時受付）
	//   Ctrl+Alt+Q: 終了 / Ctrl+Alt+S: 表示トグル / Ctrl+Alt+D: 対話-鑑賞トグル
	//--------------------------------------------------------
	case WM_HOTKEY:
		switch (wParam)
		{
		case kHotkeyQuitId:                                          // Ctrl+Alt+Q
			DestroyWindow(hWnd);
			break;

		case kHotkeyToggleId:                                        // Ctrl+Alt+S
			g_overlayVisible = !g_overlayVisible;                    // 表示状態を反転
			ShowWindow(hWnd, g_overlayVisible ? SW_SHOW : SW_HIDE);  // 反映
			break;
		case kHotkeyInteractId:                     // Ctrl+Alt+D
			g_hookActive = !g_hookActive;           // 対話⇄鑑賞をトグル
			SetHook(g_hookActive, GetModuleHandleW(nullptr));
			break;
		}
		return 0;

		//--------------------------------------------------------
		// 画面解像度・モニタ構成の変更（WM_DISPLAYCHANGE）
		//   基準モニタ矩形を取り直して台帳へ渡す。位置の真実は placement 側に
		//   あるので、基準を更新すれば次の描画で全サーフェスが角基準の
		//   正しい絶対位置へ収まる（台帳のデータ自体は触らない）。
		//   ※窓リサイズ／スワップチェーン再構築は別途（解像度対応の本実装で）。
		//--------------------------------------------------------
	case WM_DISPLAYCHANGE:
	{
		// 解像度変更 → 基準モニタ矩形を更新。台帳の真実は placement なので、
		// 基準を新しくするだけで次の描画で全サーフェスが正しい絶対位置へ収まる。
		const int w = GetSystemMetrics(SM_CXSCREEN);
		const int h = GetSystemMetrics(SM_CYSCREEN);
		g_surfaces.SetMonitorRect(RECT{ 0, 0, w, h });
		g_needsRedraw = true;
		return 0;
	}

	//------------------------------------------------------
	// 通常キー入力（自ウィンドウにフォーカスがある時のみ届く）
	//   ESC終了は保険。常駐時はフォーカスを持たないため確実ではない。
	//   確実な終了はグローバルホットキー Ctrl+Alt+Q 側が担う。
	//--------------------------------------------------------
	case WM_KEYDOWN:
		if (wParam == VK_ESCAPE) {
			DestroyWindow(hWnd);
		}
		return 0;

	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(hWnd, uMsg, wParam, lParam);
}

//------------------------------------------------------------
// エントリポイント
//------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int)
{
	// DPIスケーリング環境でも物理ピクセルで扱う宣言（マニフェストでも可）
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

	//--- ウィンドウクラス登録（1クラスのみ。判定用クラスは廃止）
	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = WndProc;
	wc.hInstance = hInstance;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.lpszClassName = kClassName;
	RegisterClassExW(&wc);

	// プライマリモニタ全面（マルチモニタ対応は後日: SM_XVIRTUALSCREEN系へ差し替え）
	const int screenW = GetSystemMetrics(SM_CXSCREEN);
	const int screenH = GetSystemMetrics(SM_CYSCREEN);

	//--- ウィンドウ生成
	//  WS_EX_NOREDIRECTIONBITMAP : GDI描画面を作らない=表示内容はDCompが100%供給
	//  WS_EX_LAYERED             : クリック透過(WS_EX_TRANSPARENT)を機能させる土台
	//  WS_EX_TRANSPARENT         : 初期=全面素通し。フックが図形上で動的に外す
	//  WS_EX_TOPMOST             : 常に最前面
	//  WS_EX_TOOLWINDOW          : タスクバーに出さない（常駐アプリのため）
	HWND hWnd = CreateWindowExW(
		WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW,
		kClassName, L"MemeSticker Host",
		WS_POPUP,
		0, 0, screenW, screenH,
		nullptr, nullptr, hInstance, nullptr);
	if (!hWnd) return -1;

	g_hWnd = hWnd;   // フック用に保存

	//--- レンダラ初期化（D3D11 + 合成用スワップチェーン + DirectComposition）
	if (FAILED(g_renderer.Init(hWnd, screenW, screenH))) {
		MessageBoxW(nullptr, L"Renderer初期化に失敗しました。", L"MemeSticker", MB_OK | MB_ICONERROR);
		return -1;
	}

	g_surfaces.SetMonitorRect(RECT{ 0, 0, screenW, screenH });   // 今はプライマリ1枚

	// --- プラグインDLLをロード（前図の①②③）
	g_pluginDll = LoadLibraryW(L"HelloSurface.dll"); // exeと同じフォルダに出る前提
	if (g_pluginDll) {
		auto create = (CreatePluginFn)GetProcAddress(g_pluginDll, MEMESTICKER_ENTRY_NAME);
		if (create && create(&g_plugin) == 0) {
			if (g_plugin.OnInit) g_plugin.OnInit(g_plugin.self);
			// このプラグインに紐づくサーフェスを1枚作る
			g_surfaces.Create(Placement{ Anchor::TopLeft, 300, 300, 240, 200 }, &g_plugin, 0);
		}
		else {
			OutputDebugStringW(L"[MemeSticker] CreatePlugin failed\n");
		}
	}
	else {
		OutputDebugStringW(L"[MemeSticker] LoadLibrary(HelloSurface.dll) failed\n");
	}

	// --- 切り分け用に色版も1枚残す（動かなかった時の基盤生存確認）
	g_surfaces.Create(Placement{ Anchor::BottomRight, 80, 80, 200, 150 }, 0.30f, 0.55f, 1.00f, 0.80f);

	// --- グローバルホットキー登録（Ctrl+Alt+Q/S/D）
	RegisterHotKey(hWnd, kHotkeyQuitId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'Q');
	RegisterHotKey(hWnd, kHotkeyToggleId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S');
	RegisterHotKey(hWnd, kHotkeyInteractId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'D');

	// マウスフックを起動（対話モードで開始）
	SetHook(true, hInstance);

	ShowWindow(hWnd, SW_SHOW);

	//--------------------------------------------------------
	// メインループ：イベント駆動 + ダーティフラグ
	//   何も起きていない間は MsgWaitForMultipleObjectsEx で完全に眠る。
	//   （プロトタイプのPeekMessageスピンループを廃止 → アイドル時CPUほぼ0%）
	//--------------------------------------------------------
	bool running = true;
	while (running)
	{
		// 再描画待ちがあれば待たずに処理へ、なければ入力が来るまで眠る
		const DWORD waitTime = g_needsRedraw ? 0 : INFINITE;
		MsgWaitForMultipleObjectsEx(0, nullptr, waitTime, QS_ALLINPUT, MWMO_INPUTAVAILABLE);

		MSG msg;
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
			if (msg.message == WM_QUIT) { running = false; break; }
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		if (!running) break;

		if (g_needsRedraw) {
			g_needsRedraw = false;
			g_renderer.BeginFrame();
			g_surfaces.Draw(g_renderer);   // 将来: 各プラグインの OnDraw 委譲に置き換え
			g_renderer.EndFrame();         // Present(1,0) … vsync同期
		}
		// アニメーションするサーフェスが出来たら、ここで
		// 「動いているものがある間は g_needsRedraw=true を維持」する設計に拡張する
	}

	UnregisterHotKey(hWnd, kHotkeyQuitId);
	if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);   // フックを確実に解除
	if (g_plugin.OnShutdown) g_plugin.OnShutdown(g_plugin.self);
	if (g_pluginDll) FreeLibrary(g_pluginDll);
	g_renderer.Uninit();
	UnregisterClassW(kClassName, hInstance);
	return 0;
}
