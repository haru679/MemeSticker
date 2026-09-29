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
#include <vector>
#include <commdlg.h>
#include <atomic>
#include <thread>
#include "Renderer.h"
#include "SurfaceManager.h"
#include "RenderManager.h"
#include "AssetManager.h"
#include "PluginManager.h"
#include "Placement.h"
#include "AudioManager.h"
#include "InputState.h"
#include "FontManager.h"
#include "TextInput.h"
#include "Launcher.h"
#include "HotkeyManager.h"
#include "HotkeyPanel.h"
#include "StatusPanel.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "comdlg32.lib")

namespace {

	const wchar_t* kClassName = L"MemeStickerHost";

	Renderer       g_renderer;
	SurfaceManager g_surfaces;
	RenderManager  g_renderManager;   // 描画の実体（台帳から分離）
	PluginManager  g_pluginManager;
	TextInput      g_textInput;              // テキスト入力（ホストもDLLも使う）
	Launcher       g_launcher;               // プラグイン操作UI
	HotkeyManager  g_hotkeys;                // ホットキーの一覧と判定
	HotkeyPanel    g_hotkeyPanel;            // キーコンフィグ画面
	StatusPanel    g_statusPanel;            // 状態表示（フォーカス等）
	std::wstring   g_pluginDir;              // plugins フォルダ。再読み込みで使う
	std::wstring   g_configDir;              // config フォルダ。ユーザーの変更差分を置く
	int            g_cursorX = 0, g_cursorY = 0;   // 最後のカーソル位置（UIのホバー判定用）
	int            g_wheelNotches = 0;             // 貯めたホイール回転量。UIが読んだら main が消す
	// 画像台帳（常駐）。GPUアップロードは g_renderer に注入。
	// DLLもホストもこの1つを共有する（同じ画像は二重ロードされない）。
	AssetManager   g_assets([](const DecodedImage& img) -> int {
		return g_renderer.CreateTextureArray(img.pixels.data(), img.width, img.height, img.frameCount);
	});
	AudioManager   g_audio;                  // 音の管理・再生（ホストもDLLも使う）
	FontManager    g_font;                   // 文字描画（DirectWrite、ホストもDLLも使う）
	bool           g_needsRedraw = true;    // ダーティフラグ（変化があった時だけ描画）
	bool           g_overlayVisible = true;    // オーバーレイの表示状態
	bool           g_cursorVisible = true;    // カーソルの表示状態
	// モーダルなダイアログを出している間は true。
	// この間はフックでクリックを横取りしない（ダイアログが操作できなくなるため）。
	bool g_modalOpen = false;

	// メインループを毎ループカウント。監視はこれが止まっているかだけを見る。
	std::atomic<unsigned> g_heartbeat{ 0 };
	// 監視を終わらせる合図（正常終了時に立てる）。
	std::atomic<bool>     g_watchdogQuit{ false };

	namespace {
		// 何秒止まったら呼び出すか。短いと重い処理を誤検知するので長めに取る。
		const int  kWatchdogTimeoutSec = 10;
	}

	// ホスト側のアニメ確認用シーン（ランチャー想定の最小版）。
	// アニメセットは共有の定義集、objは複数キャラ。各objが独立した経過時間を持つ。
	// ゲーム本体ではこの構造がDLL側に入る（ここはホストで同じ形を試すだけ）。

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
			g_needsRedraw = true;   // フォーカス変化を表示側（状態表示等）に反映
		}

		// カーソル位置を控える（UIのホバー判定などで使う。描画側から読む）
		g_cursorX = x;
		g_cursorY = y;

		// ホイールは貯めておき、UI側がフレームごとに読む（1回転=WHEEL_DELTA）
		if (wParam == WM_MOUSEWHEEL) {
			g_wheelNotches += GET_WHEEL_DELTA_WPARAM(ms->mouseData) / WHEEL_DELTA;
			g_needsRedraw = true;
		}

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
	// ダイアログを出している間は判定もせず素通し。
	// 「割り当てた物だけ横取りし、それ以外は完全に素通し」の考え方の延長。
	if (g_modalOpen) return CallNextHookEx(nullptr, nCode, wParam, lParam);

	if (nCode == HC_ACTION) {
		KBDLLHOOKSTRUCT* kb = (KBDLLHOOKSTRUCT*)lParam;
		int  vk = (int)kb->vkCode;
		bool down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
		bool up = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);

		// キーコンフィグでキー待ち中なら、押されたキーをそこへ渡す。
		// 既存の割り当てと重なっていても発動させたくないので、判定より先に見る。
		if (down && g_hotkeyPanel.IsCapturing()) {
			// 修飾キーは消費せず通す。ここで消すとOSが押下状態を記録せず、
			// 続けて押した主キーの時に Ctrl/Alt が押されていない扱いになる。
			const bool isMod =
				(vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
				 vk == VK_MENU    || vk == VK_LMENU    || vk == VK_RMENU ||
				 vk == VK_SHIFT   || vk == VK_LSHIFT   || vk == VK_RSHIFT);
			if (!isMod) {
				int mods = 0;
				if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= kHotkeyModCtrl;
				if (GetAsyncKeyState(VK_MENU) & 0x8000)    mods |= kHotkeyModAlt;
				if (GetAsyncKeyState(VK_SHIFT) & 0x8000)   mods |= kHotkeyModShift;
				g_hotkeyPanel.OnCaptureKey(mods, vk);
				g_needsRedraw = true;
				return 1;   // 主キーだけ消費して他へ流さない
			}
		}

		// ホットキー判定。通常のタイピングを邪魔しないよう、修飾キーが1つも
		// 押されていなければここで終える（比較を一切しない）。
		// 一致した時だけ消費し、実際の処理はメインループへ回す（フック内で
		// 重い処理をすると全アプリの入力が止まるため）。
		if (down) {
			int mods = 0;
			if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= kHotkeyModCtrl;
			if (GetAsyncKeyState(VK_MENU) & 0x8000)    mods |= kHotkeyModAlt;
			if (GetAsyncKeyState(VK_SHIFT) & 0x8000)   mods |= kHotkeyModShift;

			if (mods != kHotkeyModNone) {
				const bool hit = g_hotkeys.OnKeyDown(mods, vk, [](int owner) {
					// 基盤は常に有効。DLLは動作中のものだけ受け取る
					return owner == MEMESTICKER_HOST_PLUGINID
						|| g_pluginManager.IsRunning(owner);
					});
				if (hit) return 1;   // 消費して下へ流さない
			}
		}

		if ((down || up) && vk >= 0 && vk < 256) {
			// OSリピート除去：状態が変化した瞬間だけDLL/ホストに流す
			static bool s_keyDown[256] = {};
			int fid = g_surfaces.FocusedPluginId();   // フォーカス中のプラグインID
			if (down && !s_keyDown[vk]) {
				// 文字入力中は押した瞬間を配らない。文字を消すつもりの Delete で
				// DLLの操作（選択の削除など）が動かないように。
				// 押した記録も付けないので、対になる「離した」も配られない。
				// 入力前から押していたキーの「離した」は配られる（押しっぱなしで残らない）。
				if (!g_textInput.IsAnyActive()) {
					s_keyDown[vk] = true;
					// 宛先：0=無し(流さない) / 基盤=ホスト入力 / それ以外=そのDLL
					if (fid == MEMESTICKER_HOST_PLUGINID)      g_hostInput.OnKey(vk, true);
					else if (fid != MEMESTICKER_NO_FOCUS)      g_pluginManager.DispatchKey(fid, vk, true);
				}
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
// フックの登録・解除
//   キーボードフックは常に生かす。ホットキーの判定を担っているので、
//   これを切ると鑑賞モードから戻る手段まで失われる。
//   鑑賞モードで切るのはマウスフックだけ（目的はマウス操作を奪わないこと）。
//
//   低レベルフックは処理が遅いとOSに黙って外されることがあり、ハンドルだけ
//   残って「有効に見えるのに効かない」状態になる。付け直す時は必ず作り直す。
//------------------------------------------------------------
void SetKeyHook(bool enable, HINSTANCE hInst)
{
	if (g_keyHook) { UnhookWindowsHookEx(g_keyHook); g_keyHook = nullptr; }
	if (!enable) return;

	g_keyHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, hInst, 0);
	if (!g_keyHook)
		OutputDebugStringW(L"[MemeSticker] キーボードフックの登録に失敗\n");
}

void SetHook(bool enable, HINSTANCE hInst)
{
	// 付け直す時は必ず作り直す（黙って外されていた場合に復帰するため）
	if (g_mouseHook) { UnhookWindowsHookEx(g_mouseHook); g_mouseHook = nullptr; }

	if (enable) {
		g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, hInst, 0);
		if (!g_mouseHook)
			OutputDebugStringW(L"[MemeSticker] マウスフックの登録に失敗\n");
	}

	// 透過スタイルは常に「全面素通し」へ戻す。
	// 対話モードでは、この後マウスフックが図形の上で動的に外す。
	// 鑑賞モードではフックが動かないので、素通しのまま保たれる。
	const LONG_PTR ex = GetWindowLongPtrW(g_hWnd, GWL_EXSTYLE);
	SetWindowLongPtrW(g_hWnd, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
}

//------------------------------------------------------------
// ホットキーを押した瞬間の、カーソルの下にある最前面サーフェスの持ち主。
//   カーソル位置はフックの控え(g_cursorX/Y)ではなくその場で取る。
//   鑑賞モードではマウスフックが止まっていて、控えが古いままになるため。
//------------------------------------------------------------
int CursorTargetPluginId()
{
	POINT pt;
	if (!GetCursorPos(&pt)) return MEMESTICKER_NO_FOCUS;
	return g_surfaces.TopmostPluginIdAt(pt.x, pt.y);
}

//------------------------------------------------------------
// 文字入力の見張り。毎フレーム1回。
//   持ち主が入力を続けられない状態になっていたら取り消す（DLLの外で
//   起きたことは一律で取り消す）。停止・退避・サーフェス破棄・フォーカス移動・
//   非表示・前面喪失を、それぞれの処理に書き足さずにここ1か所で拾う。
//------------------------------------------------------------
void ValidateTextInput()
{
	if (!g_textInput.IsAnyActive()) return;

	const int owner = g_textInput.Owner();
	const bool alive = (owner == MEMESTICKER_HOST_PLUGINID)
		|| (g_pluginManager.IsRunning(owner) && g_pluginManager.IsPluginVisible(owner));

	const bool ok = alive
		&& g_overlayVisible
		&& GetForegroundWindow() == g_hWnd
		&& g_surfaces.FocusedPluginId() == owner
		&& g_surfaces.PluginIdOf(g_textInput.SurfaceId()) == owner;

	if (!ok) {
		g_textInput.Cancel();
		g_needsRedraw = true;
	}
}

void RunHotkey(const std::string& id)
{
	if (id == "quit") {
		DestroyWindow(g_hWnd);
	}
	else if (id == "overlay") {
		g_overlayVisible = !g_overlayVisible;
		ShowWindow(g_hWnd, g_overlayVisible ? SW_SHOW : SW_HIDE);
		// 非表示ポーズ：隠したら描画を止める（keepDrawingのサーフェスは残る）。
		// ホスト自身の処理は止めない。
		g_surfaces.SetHiddenPause(!g_overlayVisible);
		g_needsRedraw = true;
	}
	else if (id == "interact") {
		g_hookActive = !g_hookActive;           // 対話⇄鑑賞をトグル
		SetHook(g_hookActive, GetModuleHandleW(nullptr));
	}
	else if (id == "reload") {
		// plugins フォルダを再走査し、増減したDLLだけを反映する。
		// 動作中のプラグインは触らないので、遊んでいる最中でも押せる。
		g_pluginManager.Reload(g_pluginDir, g_surfaces, g_assets, g_audio);
		g_launcher.Refresh();
		g_hotkeyPanel.RefreshRows();
		g_needsRedraw = true;
	}
	else if (id == "hotkeys") {
		g_hotkeyPanel.SetVisible(!g_hotkeyPanel.IsVisible());
		g_needsRedraw = true;
	}
	else if (id == "launcher") {
		g_launcher.SetVisible(!g_launcher.IsVisible());
		g_needsRedraw = true;
	}
	else if (id == "stash") {
		// カーソルの下のDLLを退避。何も無ければ、最後に退避したものを1つ戻す
		// （退避と復帰をプラグイン単位で揃え、キー1つで往復できるようにする）。
		// 基盤のサーフェス（ランチャー等）の上では何もしない。
		// 一括復帰（RestoreAllStashed）は処理として残すが、ホットキーからは外した。
		const int target = CursorTargetPluginId();
		if (target == MEMESTICKER_NO_FOCUS)
			g_pluginManager.RestoreLastStashed();   // 戻したものにフォーカスも返る
		else if (target != MEMESTICKER_HOST_PLUGINID)
			g_pluginManager.StashPlugin(target);
		g_launcher.Refresh();
		g_needsRedraw = true;
	}
	else if (id == "stop_focus") {
		// カーソルの下のDLLを止める（退避と違い、進行状況は破棄される）。
		// id は config の上書きのキーなので、名前が実態とずれても変えない。
		const int target = CursorTargetPluginId();
		if (target != MEMESTICKER_NO_FOCUS && target != MEMESTICKER_HOST_PLUGINID)
			g_pluginManager.StopPlugin(target);
		g_launcher.Refresh();
		g_needsRedraw = true;
	}
	else if (id == "status") {
		g_statusPanel.SetVisible(!g_statusPanel.IsVisible());
		g_needsRedraw = true;
	}
	else if (id == "status_drag") {
		g_statusPanel.SetInteractive(!g_statusPanel.IsInteractive());
		g_needsRedraw = true;
	}
}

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
	// 文字入力（テキスト欄に打っている間だけ受ける）
	//   IMEの確定文字列も、OSが WM_CHAR にして送ってくる。
	//--------------------------------------------------------
	case WM_CHAR:
		if (g_textInput.OnChar(wParam)) { g_needsRedraw = true; return 0; }
		break;
	case WM_KEYDOWN:
		if (g_textInput.OnKeyDown(wParam)) { g_needsRedraw = true; return 0; }
		break;
	case WM_ACTIVATE:
		// 前面でなくなった（別アプリへ移った）ら、文字入力は取り消し
		if (LOWORD(wParam) == WA_INACTIVE && g_textInput.IsAnyActive()) {
			g_textInput.Cancel();
			g_needsRedraw = true;
		}
		break;
	case WM_SETCURSOR:
		if (!g_cursorVisible) { SetCursor(nullptr); return TRUE; }
		break;

	//--------------------------------------------------------
	// グローバルホットキー（フォーカス不要・常時受付）
	//   Ctrl+Alt+Q: 終了 / Ctrl+Alt+S: 表示トグル / Ctrl+Alt+D: 対話-鑑賞トグル
	//--------------------------------------------------------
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
	// 文字入力の受付。ここでオーバーレイのIMEを無効にしておく（既定は無効）
	g_textInput.Init(hWnd, &g_surfaces);
	g_pluginManager.SetTextInput(&g_textInput);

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
		if (!g_font.Init(fontPath, 18.0f, fontUpload, &g_renderer)) {
			OutputDebugStringW(L"[MemeSticker] font init 失敗（ttfのパス/名前を確認）\n");
		}
	}
	g_pluginDir = dir + L"\\plugins";      // ← その中の plugins\ だけ見る

	// ユーザーの変更差分の置き場。configは自動生成で、フォルダごと
	// コピーすれば設定を引き継げる（コピーしなければ初期状態から始まる）。
	// ホットキーの差分を読む前に決める（読む時に空だと、差分が当たらない）。
	g_configDir = dir + L"\\config";
	CreateDirectoryW(g_configDir.c_str(), nullptr);

	// 基盤のホットキーを先に読む。一覧の先頭＝発火も最優先になり、
	// 後から入ったDLLが基盤のキーを止められない（逃げ道の担保）。
	g_hotkeys.LoadFromFile(dir + L"\\hotkey.json", MEMESTICKER_HOST_PLUGINID);
	g_hotkeys.ApplyOverrides(g_configDir + L"\\host_hotkey.json", MEMESTICKER_HOST_PLUGINID);

	g_pluginManager.SetCursorSource(&g_cursorX, &g_cursorY);
	g_pluginManager.SetWheelSource(&g_wheelNotches);
	g_pluginManager.SetHotkeys(&g_hotkeys, g_configDir); // プラグインのホットキーを読ませる
	g_pluginManager.LoadAll(g_pluginDir, g_surfaces, g_assets, g_audio);


	// 出力ウィンドウにサーフェス枚数を表示（デバッグ用）
	wchar_t buf[64];
	swprintf_s(buf, L"[MemeSticker] surfaces after load = %d\n", g_surfaces.Count());
	OutputDebugStringW(buf);

	// プラグイン由来のサーフェスが0枚＝基盤だけ生きている状態。
	// 「基盤は動くがプラグインが来ていない」と切り分けるためのフォールバック表示。
	if (g_surfaces.Count() == 0) {
		OutputDebugStringW(L"[MemeSticker] no plugin surfaces; showing fallback\n");
	}

	// === 状態表示（フォーカス等。既定は非表示、ホットキーで出す）===
	g_statusPanel.Create(g_surfaces,
		[](int id) { return g_pluginManager.DisplayNameOf(id); });

	// === ランチャー（プラグイン一覧・再読み込み）===
	g_launcher.Create(g_surfaces, g_pluginManager, g_assets, g_audio,
		g_hostInput, g_cursorX, g_cursorY, g_wheelNotches, g_pluginDir);

	// === キーコンフィグ画面（既定では出さない。ホットキーで開く）===
	g_hotkeyPanel.Create(g_surfaces, g_hotkeys, g_hostInput,
		g_cursorX, g_cursorY, g_wheelNotches, g_configDir);
	// owner から表示名と name を引く手段を差す（見出しと config のファイル名に使う）
	g_hotkeyPanel.SetOwnerLookup(
		[](int owner, std::string& displayName, std::string& name) {
			for (const auto& p : g_pluginManager.ListPlugins()) {
				if (p.pluginId != owner) continue;
				displayName = p.displayName;
				name = p.name;
				return true;
			}
			return false;
		});
	
	// 一覧が変わったら画面側を取り直す。ランチャーのボタン以外（ホットキーでの
	// 起動、DLL自身の RequestStop）でも状態が変わるため、通知で追従させる。
	g_pluginManager.SetOnChanged([]() {
		g_launcher.Refresh();
		g_hotkeyPanel.RefreshRows();
		g_needsRedraw = true;
		});

	// カーソルの表示／非表示はホストのウィンドウの仕事。DLLは申請するだけ。
	g_pluginManager.SetCursorVisibilitySink([](bool visible) {
		g_cursorVisible = visible;
		SetCursor(visible ? LoadCursor(nullptr, IDC_ARROW) : nullptr);
		});

	// ファイル選択はホストが出す。オーバーレイを持ち主にして手前へ出し、
	// 開いている間はクリックの横取りを止める。
	g_pluginManager.SetFileDialogSink(
		[](const std::string& filter, std::string& outPath) -> bool {
			// "説明|*.png;*.jpg" を Win32 の \0 区切りへ組み直す。
			// 空なら「すべてのファイル」。
			std::wstring wfilter;
			{
				const std::string src = filter.empty()
					? std::string("All files|*.*") : filter;
				const int len = MultiByteToWideChar(CP_UTF8, 0, src.c_str(),
					(int)src.size(), nullptr, 0);
				std::wstring w((size_t)len, L'\0');
				MultiByteToWideChar(CP_UTF8, 0, src.c_str(), (int)src.size(),
					&w[0], len);
				for (wchar_t ch : w) wfilter += (ch == L'|') ? L'\0' : ch;
				wfilter += L'\0';
				wfilter += L'\0';
			}

			wchar_t buf[MAX_PATH] = {};
			OPENFILENAMEW ofn = {};
			ofn.lStructSize = sizeof(ofn);
			ofn.hwndOwner = g_hWnd;          // 最前面のオーバーレイより手前に出す
			ofn.lpstrFilter = wfilter.c_str();
			ofn.lpstrFile = buf;
			ofn.nMaxFile = MAX_PATH;
			ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

			g_modalOpen = true;
			const BOOL ok = GetOpenFileNameW(&ofn);
			g_modalOpen = false;
			g_needsRedraw = true;            // ダイアログが被っていた分を描き直す

			if (!ok) return false;

			const int n = WideCharToMultiByte(CP_UTF8, 0, buf, -1,
				nullptr, 0, nullptr, nullptr);
			if (n <= 0) return false;
			std::string utf8((size_t)n - 1, '\0');
			WideCharToMultiByte(CP_UTF8, 0, buf, -1, &utf8[0], n, nullptr, nullptr);
			outPath = utf8;
			return true;
		});

	// マウスフックを起動（対話モードで開始）
	SetKeyHook(true, hInstance);   // ホットキー判定。鑑賞モードでも切らない
	SetHook(true, hInstance);      // マウス（対話モードで開始）

	ShowWindow(hWnd, SW_SHOW);

	// メインループを監視。メインスレッドが固まっても、こちらは別スレッドなので動き続ける。
	std::thread watchdog([]() {
		unsigned last = g_heartbeat.load();
		int stalled = 0;
		bool asked = false;      // 一度断られたら二度と聞かない（毎秒出ると邪魔）

		while (!g_watchdogQuit.load()) {
			Sleep(1000);
			if (g_watchdogQuit.load()) break;

			const unsigned now = g_heartbeat.load();
			if (now != last) { last = now; stalled = 0; continue; }

			// ダイアログを出している間はメインループが止まるのが正常。
			// ここを数えると必ず誤爆する。
			if (g_modalOpen) { stalled = 0; continue; }

			if (++stalled < kWatchdogTimeoutSec || asked) continue;
			asked = true;

			// カーソルを消したまま固まっている場合があるので、先に戻す
			// （見えないと「はい」を押せない）。
			while (ShowCursor(TRUE) < 0) {}

			// 所有者は指定しない。メインスレッドのウィンドウを持ち主にすると、
			// 固まっている相手を待つことになる。最前面のオーバーレイに
			// 隠れないよう TOPMOST を付ける。
			const int r = MessageBoxW(nullptr,
				L"MemeSticker が応答していません。\n"
				L"プラグインが停止している可能性があります。終了しますか？",
				L"MemeSticker",
				MB_YESNO | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);

			if (r == IDYES) TerminateProcess(GetCurrentProcess(), 1);
		}
		});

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
		// 生きている印。番人はこれが進んでいるかだけを見る。
		g_heartbeat.fetch_add(1);

		// 【応急処置】アニメがある間は待たずに毎フレーム回す。
		// 本来のダーティ制御（隠れたら休止等）は AssetManager 整理後に見直す。
		// 今はアニメ中の再描画がマウスイベント依存でカクつく問題を潰すのが目的。
		bool hasAnimation = g_surfaces.HasAnimation() || g_pluginManager.HasPlugins();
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

		// 全プラグインのロジック更新（毎フレーム1回、描画前）。
		// ポーズ中は keepUpdating を立てたプラグインだけ更新される。
		g_pluginManager.UpdateAll(deltaMs, g_surfaces.IsPaused());
		// ホスト自身の入力状態も更新（ランチャー操作用。瞬間判定・リピートの基準更新）
		// ランチャーのUI状態を更新（入力の瞬間フラグを消す前に読む）
		// フックが積んだホットキーをここで実行する（入力経路に重い処理を置かない）
		for (const HotkeyFired& f : g_hotkeys.TakeFired()) {
			// ホットキーが来たら文字入力は取り消し（DLLの外で起きたことは一律で取り消す）
			if (g_textInput.IsAnyActive()) g_textInput.Cancel();
			if (f.owner == MEMESTICKER_HOST_PLUGINID) RunHotkey(f.id);
			else g_pluginManager.DispatchHotkey(f.owner, f.id.c_str(), f.deliverOnStart);
		}
		
		// 自分から停止を申し出たプラグインをここで片付ける
		g_pluginManager.ProcessPendingStops();
		ValidateTextInput();

		if (g_launcher.Update()) g_needsRedraw = true;
		if (g_hotkeyPanel.Update()) g_needsRedraw = true;
		if (g_statusPanel.Update()) g_needsRedraw = true;
		g_wheelNotches = 0;   // このフレームで使い切る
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

	// 監視を止めてから片付ける
	g_watchdogQuit.store(true);
	
	if (watchdog.joinable()) watchdog.join();
	if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);   // フックを確実に解除
	if (g_keyHook)   UnhookWindowsHookEx(g_keyHook);
	g_pluginManager.UnloadAll();
	g_font.Uninit();
	g_audio.Uninit();
	g_renderer.Uninit();
	UnregisterClassW(kClassName, hInstance);
	return 0;
}
