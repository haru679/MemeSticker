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
#include <string>
#include "Renderer.h"
#include "SurfaceManager.h"
#include "RenderManager.h"
#include "AssetManager.h"
#include "PluginManager.h"
#include "Placement.h"
#include "SpriteSheet.h"
#include "AnimationPlayer.h"
#include "AudioManager.h"
#include "InputState.h"
#include "FontManager.h"
#include "Launcher.h"
#include <vector>

#pragma comment(lib, "user32.lib")

namespace {

	const wchar_t* kClassName = L"MemeStickerHost";
	const int      kHotkeyQuitId = 1;   // Ctrl+Alt+Q で終了
	const int      kHotkeyToggleId = 2;   // Ctrl+Alt+S で表示/非表示トグル
	const int      kHotkeyInteractId = 3;   // Ctrl+Alt+D で 対話/鑑賞（フックON/OFF）トグル
	const int      kHotkeyReloadId = 4;   // Ctrl+Alt+R で plugins フォルダの再読み込み
	const int      kHotkeyLauncherId = 5;   // Ctrl+Alt+L でランチャーの表示切替

	Renderer       g_renderer;
	SurfaceManager g_surfaces;
	RenderManager  g_renderManager;   // 描画の実体（台帳から分離）
	PluginManager  g_pluginManager;
	Launcher       g_launcher;               // プラグイン操作UI
	std::wstring   g_pluginDir;              // plugins フォルダ。再読み込みで使う
	int            g_cursorX = 0, g_cursorY = 0;   // 最後のカーソル位置（UIのホバー判定用）
	// 画像台帳（常駐）。GPUアップロードは g_renderer に注入。
	// DLLもホストもこの1つを共有する（同じ画像は二重ロードされない）。
	AssetManager   g_assets([](const DecodedImage& img) -> int {
		return g_renderer.CreateTextureArray(img.pixels.data(), img.width, img.height, img.frameCount);
	});
	AudioManager   g_audio;                  // 音の管理・再生（ホストもDLLも使う）
	FontManager    g_font;                   // 文字描画（DirectWrite、ホストもDLLも使う）
	bool           g_needsRedraw = true;    // ダーティフラグ（変化があった時だけ描画）
	bool           g_overlayVisible = true;    // オーバーレイの表示状態

	// フォーカス中プラグインの表示名。DLLの名前は plugin.json 由来なので
	// PluginManager に問い合わせる（ロード順に依存しない）。
	std::string PluginNameOf(int id) {
		if (id == MEMESTICKER_NO_FOCUS)      return "(none)";
		if (id == MEMESTICKER_HOST_PLUGINID) return "Host";
		std::string n = g_pluginManager.DisplayNameOf(id);
		return n.empty() ? "(unknown)" : n;
	}

	// ホスト側のアニメ確認用シーン（ランチャー想定の最小版）。
	// アニメセットは共有の定義集、objは複数キャラ。各objが独立した経過時間を持つ。
	// ゲーム本体ではこの構造がDLL側に入る（ここはホストで同じ形を試すだけ）。
	AnimationSet                 g_animSet;
	std::vector<AnimatedObject>  g_animObjs;

	// ホスト自身の入力状態（ランチャー操作用）。DLLと同じ InputState を使う。
	// 基盤は生イベントを流すだけ、状態構築はホストもDLLも各自 InputState で行う。
	InputState                   g_hostInput;
	HHOOK          g_mouseHook = nullptr; // 低レベルマウスフックのハンドル
	HHOOK          g_keyHook = nullptr;   // 低レベルキーボードフックのハンドル
	HWND           g_hWnd = nullptr; // フックからスタイルを操作するために保持
	bool           g_hookActive = true;    // マウスフックが有効か（鑑賞モードでOFF）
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

		// 左ボタンを押したら、その位置のサーフェスの持ち主をキー入力の宛先にする
		// （普通のウィンドウの「触ったらアクティブ」と同じ。透過ゲームでもフォーカスは取る）
		if (wParam == WM_LBUTTONDOWN) {
			g_surfaces.UpdateFocus(x, y);
			g_needsRedraw = true;   // フォーカス変化を右上ラベルに反映
		}

		// カーソル位置を控える（UIのホバー判定などで使う。描画側から読む）
		g_cursorX = x;
		g_cursorY = y;

		// マウスボタンもキーと同じ InputState に流す。仮想キーコードに
		// VK_LBUTTON 等が用意されているので、キーと同じ仕組みで扱える
		// （押した瞬間/押してる間/離した瞬間、ホットキー割り当ても同じ経路）。
		{
			int  vk = 0;
			bool down = false, up = false;
			switch (wParam) {
			case WM_LBUTTONDOWN: vk = VK_LBUTTON;  down = true; break;
			case WM_LBUTTONUP:   vk = VK_LBUTTON;  up = true;   break;
			case WM_RBUTTONDOWN: vk = VK_RBUTTON;  down = true; break;
			case WM_RBUTTONUP:   vk = VK_RBUTTON;  up = true;   break;
			case WM_MBUTTONDOWN: vk = VK_MBUTTON;  down = true; break;
			case WM_MBUTTONUP:   vk = VK_MBUTTON;  up = true;   break;
			default: break;
			}
			if (down || up) {
				g_hostInput.OnKey(vk, down);          // ホスト（ランチャーUI）
				int fid = g_surfaces.FocusedPluginId();
				if (fid != MEMESTICKER_NO_FOCUS && fid != MEMESTICKER_HOST_PLUGINID)
					g_pluginManager.DispatchKey(fid, vk, down);   // フォーカス中DLLへ
				g_needsRedraw = true;
			}
		}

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
// 低レベルキーボードフック：基盤がキー入力を一元取得する。
//   クリック透過のオーバーレイでもキーを拾えるようフック方式（フォアグラウンド不問）。
//   OSのキーリピート（押しっぱなしの連打）は除去し、状態が変化した瞬間だけ流す。
//   宛先：フォーカス中プラグインの OnKey ＋ ホスト自身の InputState（ランチャー用）。
//------------------------------------------------------------
LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam)
{
	if (nCode == HC_ACTION) {
		KBDLLHOOKSTRUCT* kb = (KBDLLHOOKSTRUCT*)lParam;
		int  vk = (int)kb->vkCode;
		bool down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
		bool up = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);

		if ((down || up) && vk >= 0 && vk < 256) {
			// OSリピート除去：状態が変化した瞬間だけDLL/ホストに流す
			static bool s_keyDown[256] = {};
			int fid = g_surfaces.FocusedPluginId();   // フォーカス中のプラグインID
			if (down && !s_keyDown[vk]) {
				s_keyDown[vk] = true;
				// 宛先：0=無し(流さない) / 基盤=ホスト入力 / それ以外=そのDLL
				if (fid == MEMESTICKER_HOST_PLUGINID)      g_hostInput.OnKey(vk, true);
				else if (fid != MEMESTICKER_NO_FOCUS)      g_pluginManager.DispatchKey(fid, vk, true);
			}
			else if (up && s_keyDown[vk]) {
				s_keyDown[vk] = false;
				if (fid == MEMESTICKER_HOST_PLUGINID)      g_hostInput.OnKey(vk, false);
				else if (fid != MEMESTICKER_NO_FOCUS)      g_pluginManager.DispatchKey(fid, vk, false);
			}
		}
	}
	// キーは常に通す（監視のみ）。入力の横取りはマウスのクリック判定が担うため、
	// キーボード側で消費はしない（掴めるサーフェスにいる間は下にフォーカスが無い）。
	return CallNextHookEx(g_keyHook, nCode, wParam, lParam);
}

//------------------------------------------------------------
// マウス＋キーボードフックの登録/解除トグル（対話⇄鑑賞）
//------------------------------------------------------------
void SetHook(bool enable, HINSTANCE hInst)
{
	if (enable && !g_mouseHook) {
		g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, hInst, 0);
		g_keyHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, hInst, 0);
	}
	else if (!enable && g_mouseHook) {
		UnhookWindowsHookEx(g_mouseHook);
		g_mouseHook = nullptr;
		if (g_keyHook) { UnhookWindowsHookEx(g_keyHook); g_keyHook = nullptr; }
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
			// 非表示ポーズ：隠したら描画を止める（keepDrawingのサーフェスは残る）。
			// 内部計算の停止はプラグイン限定でDLL窓口後。ホスト自身は絶対止めない。
			g_surfaces.SetHiddenPause(!g_overlayVisible);
			g_needsRedraw = true;
			break;
		case kHotkeyInteractId:                     // Ctrl+Alt+D
			g_hookActive = !g_hookActive;           // 対話⇄鑑賞をトグル
			SetHook(g_hookActive, GetModuleHandleW(nullptr));
			break;

		case kHotkeyLauncherId:                     // Ctrl+Alt+L
			g_launcher.SetVisible(!g_launcher.IsVisible());
			g_needsRedraw = true;
			break;

		case kHotkeyReloadId:                       // Ctrl+Alt+R
			// plugins フォルダを再走査し、増減したDLLだけを反映する。
			// 動作中のプラグインは触らないので、遊んでいる最中でも押せる。
			g_pluginManager.Reload(g_pluginDir, g_surfaces, g_assets, g_audio);
			g_needsRedraw = true;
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

	// 音の初期化（XAudio2）。失敗しても致命ではないので続行（無音になるだけ）。
	g_audio.Init();

	// exe のあるフォルダを基準に plugins\ を走査（カレントではなく exe 基準）
	wchar_t exePath[MAX_PATH];
	GetModuleFileNameW(nullptr, exePath, MAX_PATH);
	std::wstring dir = exePath;
	dir = dir.substr(0, dir.find_last_of(L"\\/"));   // exe のあるフォルダ

	// フォントの初期化（DirectWrite）。exe隣の Noto Sans JP を読む（可変フォント版）。
	// グリフのGPUアップロードは Renderer に委譲（画像と同じテクスチャ経路）。
	{
		auto fontUpload = [](const uint8_t* rgba, int w, int h, void* user) -> int {
			Renderer* r = (Renderer*)user;
			return r->CreateTextureArray(rgba, w, h, 1);   // 1コマのテクスチャ
		};
		std::wstring fontPath = dir + L"\\assets\\NotoSansJP-VariableFont_wght.ttf";
		if (!g_font.Init(fontPath, 28.0f, fontUpload, &g_renderer)) {
			OutputDebugStringW(L"[MemeSticker] font init 失敗（ttfのパス/名前を確認）\n");
		}
	}
	g_pluginDir = dir + L"\\plugins";      // ← その中の plugins\ だけ見る
	g_pluginManager.LoadAll(g_pluginDir, g_surfaces, g_assets, g_audio);

	// 出力ウィンドウにサーフェス枚数を表示（デバッグ用）
	wchar_t buf[64];
	swprintf_s(buf, L"[MemeSticker] surfaces after load = %d\n", g_surfaces.Count());
	OutputDebugStringW(buf);

	// プラグイン由来のサーフェスが0枚＝基盤だけ生きている状態。
	// 「基盤は動くがプラグインが来ていない」と切り分けるためのフォールバック表示。
	if (g_surfaces.Count() == 0) {
		g_surfaces.Create(Placement{ Anchor::BottomRight, 80, 80, 200, 150 },
			0.30f, 0.55f, 1.00f, 0.80f);
		OutputDebugStringW(L"[MemeSticker] no plugin surfaces; showing fallback\n");
	}

	// --- グローバルホットキー登録（Ctrl+Alt+○）
	RegisterHotKey(hWnd, kHotkeyQuitId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'Q');
	RegisterHotKey(hWnd, kHotkeyToggleId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S');
	RegisterHotKey(hWnd, kHotkeyInteractId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'D');
	RegisterHotKey(hWnd, kHotkeyReloadId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'R');
	RegisterHotKey(hWnd, kHotkeyLauncherId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'L');

	// === 画像をサーフェスとして台帳に登録（基盤のGIF/静止画表示デモ）===
	// exe隣のassets\test.png を常駐 g_assets でロード（DLLと共有・二重ロード防止）。
	// GIFならコマ数・遅延を g_assets が保持しているので、そこから取り出す。
	{
		std::wstring pngPath = dir + L"\\assets\\test.png";
		int h = g_assets.LoadFromFileW(pngPath);
		if (h != kInvalidAsset) {
			int texIndex = g_assets.GpuIdOf(h);
			g_surfaces.CreateImage(Placement{ Anchor::TopLeft, 50, 50, 256, 256 },
				texIndex, g_assets.FrameCountOf(h), g_assets.DelaysOf(h), true);
		} else {
			OutputDebugStringW(L"[MemeSticker] test.png NOT found\n");
		}
	}

	// === スプライト：複数キャラの独立再生デモ（台帳化の確認）===
	// adventurer-Sheet.png を分割してテクスチャ配列化し、アニメセットに
	// 名前で登録。同じセットを参照する複数の描画対象を独立再生する。
	// 分割は AssetManager が担う（LoadSpriteSheetW）。台帳は常駐 g_assets に統一。
	{
		std::wstring sheetPath = dir + L"\\assets\\adventurer-Sheet.png";
		int h = g_assets.LoadSpriteSheetW(sheetPath, 7, 11);   // 7×11格子
		if (h != kInvalidAsset) {
			int texIndex = g_assets.GpuIdOf(h);

			// アニメセットに名前で登録（共有の定義集）
			g_animSet.Add("idle", AnimationClip::Make(0, 3, 500, true));   // 待機
			g_animSet.Add("run",  AnimationClip::Make(8, 13, 700, true));  // 走り（別の行）

			auto makeObj = [&](int lx, int ly, const std::string& anim, double startOffset) {
				AnimatedObject o;
				o.texIndex = texIndex;
				o.place = Placement{ Anchor::TopLeft, lx, ly, 100, 74 };
				o.anims = &g_animSet;
				o.Play(anim);
				o.elapsedMs = startOffset;
				g_animObjs.push_back(o);
			};
			makeObj(10,  10, "idle", 0);
			makeObj(130, 10, "idle", 250);
			makeObj(70,  90, "run",  0);

			g_surfaces.CreateHostDraw(
				Placement{ Anchor::TopLeft, 350, 380, 260, 180 },
				[](const DrawContext* dc) {
					for (const AnimatedObject& o : g_animObjs) {
						dc->DrawImage(dc->impl, o.place, o.texIndex, o.CurrentFrame());
					}
					// フォント確認：日本語＋英数を描く（白）。/utf-8 でUTF-8になる。
					if (dc->DrawText) {
						dc->DrawText(dc->impl, "\xe3\x81\x93\xe3\x82\x93\xe3\x81\xab\xe3\x81\xa1\xe3\x81\xaf Hello 123", 10, 140);
					}
				});
		} else {
			OutputDebugStringW(L"[MemeSticker] adventurer-Sheet.png NOT found\n");
		}
	}

	// === 右上：今フォーカス中のサーフェスのDLL名を表示（host所有・文字だけ）===
	g_surfaces.CreateHostDraw(
		Placement{ Anchor::TopRight, 20, 20, 260, 40 },
		[](const DrawContext* dc) {
			int fid = g_surfaces.FocusedPluginId();
			char buf[96];
			sprintf_s(buf, "Focus: %s (id=%d)", PluginNameOf(fid).c_str(), fid);
			if (dc->DrawText) dc->DrawText(dc->impl, buf, 0, 0);
		});

	// === ランチャー（プラグイン一覧・再読み込み）===
	g_launcher.Create(g_surfaces, g_pluginManager, g_assets, g_audio,
		g_hostInput, g_cursorX, g_cursorY, g_pluginDir);

	// === 音のテスト（ホストからBGMを鳴らす）===
	// exe 隣の assets\test.wav をロードしてループ再生。音が出れば基盤OK。
	// ※ ホストの音は exe 基準（DLLの音はDLLフォルダ基準、画像と同じ規則）。
	{
		int bgm = g_audio.LoadFromFileW(dir + L"\\assets\\test.wav");
		if (bgm != kInvalidSound) {
			g_audio.PlayBGM(bgm);
		} else {
			OutputDebugStringW(L"[MemeSticker] test.wav NOT found\n");
		}
	}

	// マウスフックを起動（対話モードで開始）
	SetHook(true, hInstance);

	ShowWindow(hWnd, SW_SHOW);

	//--------------------------------------------------------
	// メインループ：イベント駆動 + ダーティフラグ
	//   何も起きていない間は MsgWaitForMultipleObjectsEx で完全に眠る。
	//   （プロトタイプのPeekMessageスピンループを廃止 → アイドル時CPUほぼ0%）
	//--------------------------------------------------------
	// アニメ再生用の時刻計測（時刻取得は1箇所に集約）
	LARGE_INTEGER perfFreq, prevCounter;
	QueryPerformanceFrequency(&perfFreq);
	QueryPerformanceCounter(&prevCounter);

	bool running = true;
	while (running)
	{
		// 【応急処置】アニメがある間は待たずに毎フレーム回す。
		// 本来のダーティ制御（隠れたら休止等）は AssetManager 整理後に見直す。
		// 今はアニメ中の再描画がマウスイベント依存でカクつく問題を潰すのが目的。
		bool hasAnimation = g_surfaces.HasAnimation() || !g_animObjs.empty()
		                    || g_pluginManager.HasPlugins();
		const DWORD waitTime = (g_needsRedraw || hasAnimation) ? 0 : INFINITE;
		MsgWaitForMultipleObjectsEx(0, nullptr, waitTime, QS_ALLINPUT, MWMO_INPUTAVAILABLE);

		MSG msg;
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
			if (msg.message == WM_QUIT) { running = false; break; }
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		if (!running) break;

		// 前フレームからの経過時間(ms)を計算（時刻取得はここ1箇所に集約）
		LARGE_INTEGER now;
		QueryPerformanceCounter(&now);
		double deltaMs = (double)(now.QuadPart - prevCounter.QuadPart) * 1000.0 / (double)perfFreq.QuadPart;
		prevCounter = now;

		// アニメを進める。アニメがあれば描画も回す
		bool animating = g_surfaces.AdvanceAnimations(deltaMs);

		// ホストのアニメ描画対象たちにも dt を配る（各obj が独立して累積）
		if (!g_animObjs.empty()) {
			for (AnimatedObject& o : g_animObjs) o.Update(deltaMs);
			animating = true;
		}

		// 全プラグインのロジック更新（毎フレーム1回、描画前）。
		// ポーズ中は keepUpdating を立てたプラグインだけ更新される。
		g_pluginManager.UpdateAll(deltaMs, g_surfaces.IsPaused());
		// ホスト自身の入力状態も更新（ランチャー操作用。瞬間判定・リピートの基準更新）
		// ランチャーのUI状態を更新（入力の瞬間フラグを消す前に読む）
		if (g_launcher.Update()) g_needsRedraw = true;
		g_hostInput.Update(deltaMs);
		// プラグインはアニメする前提で再描画を回す（DLLの動きを反映）
		if (g_pluginManager.HasPlugins()) animating = true;

		if (animating) g_needsRedraw = true;

		if (g_needsRedraw) {
			g_needsRedraw = false;
			g_renderer.BeginFrame();
			g_renderManager.Draw(g_surfaces, g_renderer, &g_font);   // 台帳の状態を読み取り描画（画像・文字含む）
			g_renderer.EndFrame();         // Present(1,0) … vsync同期
		}
	}

	UnregisterHotKey(hWnd, kHotkeyQuitId);
	if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);   // フックを確実に解除
	g_pluginManager.UnloadAll();
	g_font.Uninit();
	g_audio.Uninit();
	g_renderer.Uninit();
	UnregisterClassW(kClassName, hInstance);
	return 0;
}
