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
#include <shellapi.h>
#include <atomic>
#include <thread>
#include "Renderer.h"
#include "SurfaceManager.h"
#include "RenderManager.h"
#include "AssetManager.h"
#include "ImageDecoder.h"
#include "PluginManager.h"
#include "Placement.h"
#include "AudioManager.h"
#include "InputState.h"
#include "FontManager.h"
#include "FontLibrary.h"
#include "HostUiStyle.h"
#include "TextInput.h"
#include "PadInput.h"
#include "Launcher.h"
#include "HotkeyManager.h"
#include "HotkeyPanel.h"
#include "StatusPanel.h"
#include "NotificationCenter.h"
#include "HostLayout.h"
#include "AnchorSnap.h"
#include "PlacementResolve.h"
#include "SettingsPanel.h"
#include "UpdatePanel.h"
#include "Updater.h"
#include "AppVersion.h"
#include "HostSettings.h"
#include "ConfigPaths.h"
#include "DesktopZ.h"
#include "DesktopWatch.h"
#include "RectMath.h"
#include "AutoStart.h"
#include "TrayIcon.h"
#include <wtsapi32.h>

// GetTickCount の代わりに GetTickCount64 を使え、という解析の警告（C28159）を止める。
// フックの見張りは GetLastInputInfo の時刻（LASTINPUTINFO.dwTime、32bit の GetTickCount と同じ物差し）
// と比べるので、こちらも32bitにそろえる。差は符号なしの引き算で取るので、約49日で一周しても正しく出る。
#pragma warning(disable: 28159)
#pragma comment(lib, "wtsapi32.lib")

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "comdlg32.lib")

namespace {

	const wchar_t* kClassName = L"MemeStickerHost";
	// 多重起動を止める印（同じログインの中で1つ）と、2つ目が動いている方へ送る知らせ
	const wchar_t* kSingleInstanceName = L"Local\\MemeSticker.Host";
	UINT g_msgSecondLaunch = 0;
	const wchar_t* kDesktopClassName = L"MemeStickerDesktop";   // デスクトップ層のウィンドウ
	const wchar_t* kFullClassName = L"MemeStickerFullscreen";    // 疑似フルスクリーン層のウィンドウ
	// オーバーレイのタイマー：Win+D でデスクトップ層のウィンドウが隠された時に、少し後に出し直す
	const UINT_PTR kTimerRestoreDesktop = 1;
	const UINT_PTR kTimerHookWatch = 2;       // フックの見張り（2秒ごと）

	Renderer       g_renderer;
	RenderOutput*  g_overlayOut = nullptr;   // オーバーレイへの出力（Renderer が持つ。描く時の描き先）
	SurfaceManager g_surfaces;
	SurfaceIdSource g_surfaceIds;   // サーフェスIDの発行元（全部の台帳で共有。層を移ってもIDが変わらない）
	RenderManager  g_renderManager;   // 描画の実体（台帳から分離）
	PluginManager  g_pluginManager;
	TextInput      g_textInput;              // テキスト入力（ホストもDLLも使う）
	PadInput       g_pads;                   // ゲームパッド（DLL が GetPad を呼んでいる間だけ見張る）
	Launcher       g_launcher;               // プラグイン操作UI
	HotkeyManager  g_hotkeys;                // ホットキーの一覧と判定
	HotkeyPanel    g_hotkeyPanel;            // キーコンフィグ画面
	StatusPanel    g_statusPanel;
	// 層4：基盤専用の台帳（通常の台帳の上にくっつける。描画は後、当たり判定は先）。
	// 状態表示と通知を置く。DLLの窓口はこの台帳を見ないので、DLLは触れない
	SurfaceManager     g_systemSurfaces;
	// デスクトップ層：一番下の別ウィンドウに描く台帳（アイコンのすぐ上・他のアプリより奥）。
	// 別のウィンドウなので鎖にはつながない（オーバーレイとの重なり順はOSが決める）
	SurfaceManager     g_desktopSurfaces;
	HWND               g_hDesktopWnd = nullptr;
	RenderOutput*      g_desktopOut = nullptr;
	bool               g_desktopNeedsRedraw = true;   // デスクトップ層の描き直しが要る（オーバーレイとは別）
	bool               g_desktopFrameSlot = false;    // デスクトップ層の次の絵を渡す権利を持っている
	bool               g_desktopWantSlot = false;     // デスクトップ層を描きたいのに権利が無い
	// 疑似フルスクリーン層：普通のアプリと同じ重なり方をする、画面全体の不透明なウィンドウに描く台帳。
	// この層に物がある間だけウィンドウを出す（Alt+Tab・タスクバーに載るのはその間だけ）。
	// オーバーレイより奥、他のアプリとは普通に重なる。別のウィンドウなので鎖にはつながない
	SurfaceManager     g_fullSurfaces;
	HWND               g_hFullWnd = nullptr;
	RenderOutput*      g_fullOut = nullptr;
	bool               g_fullShown = false;          // ウィンドウを出しているか
	// キーボードを受け取る前に前面だった、他のアプリのウィンドウ。疑似フルスクリーンをしまった時に前面を返す
	HWND               g_prevForeground = nullptr;
	HICON              g_fullIcon = nullptr;         // 疑似フルスクリーンのウィンドウのアイコン（持ち主のプラグインのアイコン）
	bool               g_fullNeedsRedraw = true;
	bool               g_fullFrameSlot = false;
	bool               g_fullWantSlot = false;
	// 台帳の中身が最後に描いた時から変わったか（Revision を覚えておいて比べる）
	unsigned           g_seenRevSurfaces = 0, g_seenRevSystem = 0, g_seenRevDesktop = 0, g_seenRevFull = 0;
	NotificationCenter g_notify;
	HostLayout         g_layout;            // 状態表示・通知の置き場所（config/_host/layout.json）
	int                g_rejectedCount = 0; // 読み込めなかったプラグインの数（増えたら通知する）
	// 設定画面から位置を変更中か（この間に動かした位置だけを保存する）。
	// 状態表示の移動モード（ホットキー）は、邪魔な時にどけるためのもので保存しない
	bool               g_layoutEditStatus = false;
	bool               g_layoutEditNotify = false;            // 状態表示（フォーカス等）
	std::wstring   g_pluginDir;              // plugins フォルダ。再読み込みで使う
	std::wstring   g_userDir;                // user フォルダ。ユーザーの物（設定・保存データ）を全部置く
	std::wstring   g_configDir;              // user\config。ユーザーの変更差分を置く
	int            g_cursorX = 0, g_cursorY = 0;   // 最後のカーソル位置（UIのホバー判定用）
	int            g_wheelNotches = 0;             // 貯めたホイール回転量。UIが読んだら main が消す
	// 画像台帳（常駐）。GPUアップロードは g_renderer に注入。
	// DLLもホストもこの1つを共有する（同じ画像は二重ロードされない）。
	AssetManager   g_assets([](const DecodedImage& img) -> int {
		return g_renderer.CreateTextureArray(img.pixels.data(), img.width, img.height, img.frameCount,
			img.premultiplied);
	});
	// 別の作業（スレッド）で画像を読み終えた印。ループの待ちに入れて、すぐ受け取る
	HANDLE         g_assetEvent = nullptr;
	// 読み終えた画像をGPUへ渡すのに、1周で使ってよい時間(ms)。大きいGIFが続いても、
	// 同じループで回している入力の見張り（PC全体のマウス・キー）を長く止めない
	constexpr long long kAssetPumpBudgetMs = 4;
	AudioManager   g_audio;                  // 音の管理・再生（ホストもDLLも使う）
	FontManager    g_font;                   // 文字描画（DirectWrite、ホストもDLLも使う）
	FontLibrary    g_fonts;                  // DLLが読んだフォント（番号 0 は g_font）
	bool           g_needsRedraw = true;    // 描き直しが要る（変化があった時だけ描画）
	bool           g_wakeFrame = false;     // フレームを1回回す（入力で基盤のUIを更新する等）。描くとは限らない
	HostSettings   g_hostSettings;          // 基盤の設定（config/_host/config.json）
	bool           g_forceContinuous = false;   // 検証用：全体を常時描画（Ctrl+Alt+G。保存しない）

	// スリープ（ダーティの3段階目）。放置・ロック・画面の消灯で、描画と更新を止める
	bool           g_sleeping = false;
	bool           g_drawSleepFrame = false;   // 眠る直前に1回だけ描く（状態表示に「スリープ中」を出す）
	bool           g_statWindowReset = false;  // 状態表示の集計を始め直す（スリープの出入り）

	// 描画の上限（設計メモ：フレームレート）。モニターの書き換えが割り切れる値で描く
	int            g_refreshHz = 60;        // モニターのリフレッシュレート（起動時と解像度変更時に取り直す）
	long long      g_lastPresentMs = -1;    // 前回描いた時刻（次に描いてよい時刻の基準）
	// ループの待ちに使う高精度タイマー。timeBeginPeriod（OS全体の精度を変える）を使わずに、
	// 1ms程度の精度で起きるため。作れない環境（Windows 10 1803 より前）では nullptr のまま
	HANDLE         g_waitTimer = nullptr;
	// 次の絵を渡す権利を持っているか（待機オブジェクトで受け取った・確かめて得た）。
	// 描きたいのに権利が無い時は、待機オブジェクトもループの待ちに入れる
	bool           g_frameSlot = false;
	bool           g_wantFrameSlot = false;   // 描きたいのに権利が無い（次の待ちで権利を待つ）
	// フックが入力（マウス・キー）を見た。入力で起こされた周回を、全体の Loop から除くため
	bool           g_inputSeen = false;
	int            g_inputEvents = 0;      // フックが受けた入力の数（状態表示用。1秒ごとに数え直す）
	DWORD          g_lastHookTick = 0;     // フックが最後に入力を受けた時刻（GetTickCount。見張りに使う）
	long long      g_lastInputMs = 0;       // 最後にフックで入力を見た時刻（NowMs）
	bool           g_locked = false;        // ロック中
	bool           g_displayOff = false;    // 画面が消えている
	HPOWERNOTIFY   g_displayNotify = nullptr;
	// GUID_CONSOLE_DISPLAY_STATE（画面の点灯・消灯の通知）。initguid.h を使わずに済むよう値で持つ
	const GUID     kConsoleDisplayState =
		{ 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };
	SettingsPanel  g_settingsPanel;         // 設定画面
	UpdatePanel    g_updatePanel;           // 更新と引き継ぎの画面
	std::wstring   g_exeDir;                // exe のあるフォルダ（更新で入れ替える所）
	TrayIcon       g_tray;                  // 通知領域のアイコン
	long long      g_nowMs = 0;             // このフレームの時刻(ms)。NowMs() でループの頭に更新
	// 起動演出の間、ランチャーを出すのを待つ（SDK の MS_FEATURE_STARTUP_INTRO）
	int            g_introHoldId = 0;       // 流している起動演出のプラグイン（0=流していない）
	long long      g_introHoldUntilMs = 0;  // ここまで来たら、演出が終わっていなくても元に戻す
	bool           g_introHoldLauncher = false;   // ランチャーを出すのを待っているか
	int            g_introPrevFocus = 0;    // 演出の前にキー入力を受けていたプラグイン（終わったら返す）
	const long long kIntroHoldMaxMs = 15000;
	bool           g_overlayVisible = true;    // オーバーレイの表示状態
	bool           g_cursorVisible = true;    // カーソルの表示状態
	// モーダルなダイアログを出している間は true。
	// この間はフックでクリックを横取りしない（ダイアログが操作できなくなるため）。
	bool g_modalOpen = false;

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

// プロトタイプ宣言
// 多重起動
static bool IsFirstInstance();
// 起動引数と再起動
static bool LaunchArg(const wchar_t* name, std::wstring* value = nullptr);
static void RestartSelf(const std::wstring& args);
static void NotifyAfterRestart();
// スリープ
static void RegisterSleepNotify(HWND hWnd);
static void UnregisterSleepNotify(HWND hWnd);
void UpdateSleep();
static LRESULT OnSleepNotify(UINT uMsg, WPARAM wParam, LPARAM lParam);
// 画面と機器の変化
static int QueryRefreshHz();
static void UpdateRefreshHz();
static void OnDisplayChange();
static void OnDeviceChange(WPARAM wParam);
// 文字入力
static void InitTextInput(HWND hWnd);
static bool OnTextInputMessage(UINT uMsg, WPARAM wParam, LPARAM);
static void ValidateTextInput();
// 監視スレッド
static void WatchdogMain();
static void StartWatchdog();
static void StopWatchdog();
static void CountWatchdogLoop();
static void PauseWatchdog();
static void ResumeWatchdog();


//------------------------------------------------------------
// 時刻(ms)。時刻の取得はここ1か所に集約する（64bit・差分で扱う）。
//------------------------------------------------------------
long long NowMs()
{
	static LARGE_INTEGER freq = {};
	if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
	LARGE_INTEGER c;
	QueryPerformanceCounter(&c);
	return (long long)(c.QuadPart / (freq.QuadPart / 1000));
}

// 持ち主を起こす。基盤なら基盤のUIを更新するためにフレームを回し、
// DLLなら（段階1以上でも）そのDLLの OnUpdate を呼ばせる。
void WakeOwner(int owner)
{
	if (owner == MEMESTICKER_HOST_PLUGINID) g_wakeFrame = true;
	else if (owner >= MEMESTICKER_FIRST_DLL_ID) g_pluginManager.Wake(owner);
}


// 疑似フルスクリーンのウィンドウが、その点で他のアプリに隠れていないか（出していなければ false）。
// オーバーレイ側の物が手前にあるかは、呼ぶ側が先に見る
bool FullVisibleAt(int x, int y)
{
	if (!g_fullShown) return false;
	return DesktopZ::CoverAt(POINT{ x, y }, g_hFullWnd) == g_hFullWnd;
}

// その点で見えている、疑似フルスクリーン層の物の持ち主（無ければ 0）
int FullOwnerAt(int x, int y)
{
	if (!FullVisibleAt(x, y)) return MEMESTICKER_NO_FOCUS;
	return g_fullSurfaces.TopmostPluginIdAt(x, y);
}

// 疑似フルスクリーン層の物の持ち主（一番手前の物。無ければ 0）
int FullTopOwner()
{
	const std::vector<Surface>& all = g_fullSurfaces.Surfaces();
	for (auto it = all.rbegin(); it != all.rend(); ++it)
		if (it->visible) return it->pluginId;
	return MEMESTICKER_NO_FOCUS;
}

// 画像ファイル（PNG等）からアイコンを作る。読めなければ nullptr。
// 使い終わったら DestroyIcon する
HICON IconFromImageFile(const std::wstring& path)
{
	if (path.empty()) return nullptr;
	HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
	if (f == INVALID_HANDLE_VALUE) return nullptr;
	std::vector<uint8_t> bytes;
	LARGE_INTEGER size{};
	if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < 16 * 1024 * 1024) {
		bytes.resize((size_t)size.QuadPart);
		DWORD read = 0;
		if (!ReadFile(f, bytes.data(), (DWORD)bytes.size(), &read, nullptr) || read != bytes.size()) bytes.clear();
	}
	CloseHandle(f);
	DecodedImage img;
	if (bytes.empty() || !DecodeImage(bytes.data(), bytes.size(), img) || !img.IsValid()) return nullptr;

	// 32bit の色（BGRA・上から下）と、使わないマスクから作る。透明は色の濃さ（アルファ）で表す
	BITMAPV5HEADER bi{};
	bi.bV5Size = sizeof(bi);
	bi.bV5Width = img.width;
	bi.bV5Height = -img.height;
	bi.bV5Planes = 1;
	bi.bV5BitCount = 32;
	bi.bV5Compression = BI_BITFIELDS;
	bi.bV5RedMask = 0x00FF0000;
	bi.bV5GreenMask = 0x0000FF00;
	bi.bV5BlueMask = 0x000000FF;
	bi.bV5AlphaMask = 0xFF000000;
	void* bits = nullptr;
	HDC screen = GetDC(nullptr);
	HBITMAP color = CreateDIBSection(screen, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
	ReleaseDC(nullptr, screen);
	if (!color || !bits) return nullptr;
	uint8_t* dst = (uint8_t*)bits;
	const uint8_t* src = img.pixels.data();   // 1コマ目（RGBA）
	for (size_t i = 0, n = (size_t)img.width * img.height; i < n; ++i) {
		dst[i * 4 + 0] = src[i * 4 + 2];
		dst[i * 4 + 1] = src[i * 4 + 1];
		dst[i * 4 + 2] = src[i * 4 + 0];
		dst[i * 4 + 3] = src[i * 4 + 3];
	}
	HBITMAP mask = CreateBitmap(img.width, img.height, 1, 1, nullptr);
	ICONINFO ii{};
	ii.fIcon = TRUE;
	ii.hbmColor = color;
	ii.hbmMask = mask;
	HICON icon = CreateIconIndirect(&ii);
	DeleteObject(color);
	if (mask) DeleteObject(mask);
	return icon;
}

// 疑似フルスクリーンのウィンドウのアイコンを、持ち主のプラグインのアイコンにする（無ければ基盤のアイコン）
void ApplyFullWindowIcon(int owner)
{
	HICON next = (owner >= MEMESTICKER_FIRST_DLL_ID) ? IconFromImageFile(g_pluginManager.IconPathOf(owner)) : nullptr;
	SendMessageW(g_hFullWnd, WM_SETICON, ICON_BIG, (LPARAM)next);     // nullptr ならクラスのアイコン（基盤）に戻る
	SendMessageW(g_hFullWnd, WM_SETICON, ICON_SMALL, (LPARAM)next);
	if (g_fullIcon) DestroyIcon(g_fullIcon);
	g_fullIcon = next;
}

// 疑似フルスクリーンのウィンドウを出す・しまう。出す時は題名とアイコンを持ち主のプラグインのものにする
//（Alt+Tab・タスクバーに出る名前とアイコン）。activate なら前面にもする
void ShowFullWindow(bool show, bool activate = false)
{
	if (!g_hFullWnd) return;
	if (show && !g_fullShown) {
		std::wstring title = L"MemeSticker";
		const int owner = FullTopOwner();
		if (owner >= MEMESTICKER_FIRST_DLL_ID) {
			const std::string name = g_pluginManager.DisplayNameOf(owner);
			const int n = MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, nullptr, 0);
			if (n > 1) {
				std::wstring w((size_t)n - 1, L'\0');
				MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, &w[0], n);
				title = w;
			}
		}
		SetWindowTextW(g_hFullWnd, title.c_str());
		ApplyFullWindowIcon(owner);   // Alt+Tab・タスクバーに出るアイコン
		ShowWindow(g_hFullWnd, activate ? SW_SHOW : SW_SHOWNA);
		g_fullShown = true;
		g_fullNeedsRedraw = true;
	}
	else if (!show && g_fullShown) {
		const bool wasForeground = GetForegroundWindow() == g_hFullWnd;
		ShowWindow(g_hFullWnd, SW_HIDE);
		g_fullShown = false;
		// 前面だったなら、潜る前に使っていたアプリへ前面を返す（放っておくと、手前にあるオーバーレイが前面になりうる）
		if (wasForeground && g_prevForeground && IsWindow(g_prevForeground) && IsWindowVisible(g_prevForeground))
			SetForegroundWindow(g_prevForeground);
	}
	if (show && activate) SetForegroundWindow(g_hFullWnd);
}

// カーソルの下で、デスクトップ層のサーフェスが「見えていて」クリックを拾うか。
// 拾うならそのID、無い・他のアプリに隠れているなら 0。
// オーバーレイ側（通常・システムの台帳）が拾う場所かは、呼ぶ側が先に見る。
// Z順をたどるのは、デスクトップ層のサーフェスの上にいる時だけ（何も無い所では軽いまま）。
// フォーカス・ホバー・最前面かの問い合わせに使う。クリックの行き先には使わない
//（行き先は、ウィンドウの重なりを知っている OS に任せる）
int DesktopSurfaceAt(int x, int y)
{
	const int id = g_desktopSurfaces.TopmostIdAt(x, y);
	if (id == 0) return 0;
	if (RectMath::Contains(DesktopWatch::Pieces(), POINT{ x, y })) return id;   // オーバーレイが代わりに描いている所
	return DesktopZ::IsDesktopVisibleAt(POINT{ x, y }, g_fullShown ? g_hFullWnd : nullptr) ? id : 0;
}

// オーバーレイが代わりに描いている所（Win+D の間・タスクバーの上）の、デスクトップ層の物。
// ここは下のウィンドウには届かない（デスクトップかタスクバーの裏）ので、オーバーレイが受ける
int StandInSurfaceAt(int x, int y)
{
	return RectMath::Contains(DesktopWatch::Pieces(), POINT{ x, y }) ? g_desktopSurfaces.TopmostIdAt(x, y) : 0;
}

// オーバーレイが、デスクトップ層の物を代わりに描いているか。
// 前に描いていた物が範囲の外へ出た時も、消すために1回描き直す
bool g_overlayDrewDesktop = false;
bool OverlayDrawsDesktop()
{
	const std::vector<RECT>& pieces = DesktopWatch::Pieces();
	if (pieces.empty()) return false;
	if (DesktopWatch::Raised()) return true;
	for (const Surface& s : g_desktopSurfaces.Surfaces()) {
		if (!s.visible) continue;
		const RECT r = resolveToAbsolute(s.placement, g_desktopSurfaces.MonitorRect());
		for (const RECT& p : pieces) {
			RECT i;
			if (IntersectRect(&i, &r, &p)) return true;
		}
	}
	return false;
}
bool OverlayNeedsDesktopRedraw() { return g_overlayDrewDesktop || OverlayDrawsDesktop(); }

// ウィンドウのクリック素通し（WS_EX_TRANSPARENT）を、必要な時だけ切り替える
void SetClickThrough(HWND hWnd, bool through)
{
	if (!hWnd) return;
	const LONG_PTR ex = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
	const bool now = (ex & WS_EX_TRANSPARENT) != 0;
	if (through && !now) SetWindowLongPtrW(hWnd, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
	else if (!through && now) SetWindowLongPtrW(hWnd, GWL_EXSTYLE, ex & ~WS_EX_TRANSPARENT);
}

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
	static int s_hoverOwner = MEMESTICKER_NO_FOCUS;   // 前回カーソルの下にいた持ち主
	static int s_buttonsDown = 0;                     // 押されているマウスボタンの数
	if (nCode == HC_ACTION) {
		g_lastInputMs = NowMs();   // 放置の判定に使う（眠っていれば、次のループで起きる）
		g_inputSeen = true;
		++g_inputEvents;
		g_lastHookTick = GetTickCount();   // 見張り用（OSが受けた入力の時刻と比べる）
		MSLLHOOKSTRUCT* ms = (MSLLHOOKSTRUCT*)lParam;   // カーソル座標(スクリーン)
		int x = ms->pt.x;
		int y = ms->pt.y;

		// カーソル位置を控える（UIのホバー判定などで使う。描画側から読む）
		g_cursorX = x;
		g_cursorY = y;

		// 専有されたマウスボタン（右・中）：他のアプリへは渡さず、専有したプラグインへ届ける。
		// 押した時の相手を覚えておき、離した時も同じ相手へ（途中で専有が外れても押しっぱなしにしない）。
		// ファイル選択のダイアログを出している間は横取りしない
		if (!g_modalOpen) {
			int vk = 0;
			bool down = false;
			switch (wParam) {
			case WM_RBUTTONDOWN: vk = VK_RBUTTON; down = true; break;
			case WM_RBUTTONUP:   vk = VK_RBUTTON; break;
			case WM_MBUTTONDOWN: vk = VK_MBUTTON; down = true; break;
			case WM_MBUTTONUP:   vk = VK_MBUTTON; break;
			default: break;
			}
			if (vk) {
				static int s_claimedBy[2] = {};   // [0]=右 / [1]=中。押した時に専有していたプラグイン
				int& to = s_claimedBy[vk == VK_RBUTTON ? 0 : 1];
				if (down) to = g_pluginManager.ButtonClaimOwner(vk);
				const int target = to;
				if (!down) to = 0;
				if (target != 0) {
					g_pluginManager.DispatchKey(target, vk, down);
					g_wakeFrame = true;
					return 1;   // 横取り（下のアプリにもフォーカス中のDLLにも渡さない）
				}
			}
		}

		// 台帳に「この座標は誰の図形の上か？」を問い合わせる（判定だけ。描画はしない）
		//   1) オーバーレイ側（システム → 通常の台帳）。いちばん手前
		//   2) そこに何も無ければデスクトップ層。他のアプリに隠れていない時だけ拾う
		const bool overlayDragging = g_surfaces.IsDragging() || g_systemSurfaces.IsDragging();
		const int owner = g_surfaces.TopmostPluginIdAt(x, y);
		// 疑似フルスクリーンのウィンドウが見えている所か。クリックは OS がそのウィンドウへ届ける
		//（普通のウィンドウなので素通しの切り替えは要らない）。フォーカス・ホバーだけここで決める
		const bool fullHere = owner == MEMESTICKER_NO_FOCUS && !overlayDragging && FullVisibleAt(x, y);
		const int fullOwner = fullHere ? g_fullSurfaces.TopmostPluginIdAt(x, y) : MEMESTICKER_NO_FOCUS;
		// デスクトップ層にステッカーがある所か（隠れているかは見ない＝クリックの受け口を開けるだけ）。
		// 他のアプリが手前にあれば、OS がそのアプリへクリックを届ける（重なりは OS が知っている）
		const bool deskHit = owner == MEMESTICKER_NO_FOCUS && !overlayDragging && !fullHere
			&& g_desktopSurfaces.TopmostIdAt(x, y) != 0;
		// そのうち、見えている物の持ち主（フォーカス・ホバーに使う）
		const int deskId = deskHit ? DesktopSurfaceAt(x, y) : 0;
		// オーバーレイが代わりに描いている所の物（オーバーレイが受ける）
		const int standId = deskHit ? StandInSurfaceAt(x, y) : 0;
		const int deskOwner = deskId ? g_desktopSurfaces.PluginIdOf(deskId) : MEMESTICKER_NO_FOCUS;
		const int hoverOwner = (owner != MEMESTICKER_NO_FOCUS) ? owner : (fullHere ? fullOwner : deskOwner);

		// 左ボタンを押したら、その位置のサーフェスの持ち主をキー入力の宛先にする
		// （普通のウィンドウの「触ったらアクティブ」と同じ。透過ゲームでもフォーカスは取る）。
		// フォーカスはオーバーレイとデスクトップ層を通して1つ（通常の台帳が持つ）
		if (wParam == WM_LBUTTONDOWN) {
			if (owner == MEMESTICKER_NO_FOCUS && fullOwner != MEMESTICKER_NO_FOCUS)
				g_surfaces.SetFocus(fullOwner);
			else if (owner == MEMESTICKER_NO_FOCUS && deskOwner != MEMESTICKER_NO_FOCUS)
				g_surfaces.SetFocus(deskOwner);
			else
				g_surfaces.UpdateFocus(x, y);
			g_wakeFrame = true;     // フォーカス変化を表示側（状態表示等）が拾えるように回す
		}

		// ホイールは貯めておき、UI側がフレームごとに読む（1回転=WHEEL_DELTA）
		if (wParam == WM_MOUSEWHEEL) {
			g_wheelNotches += GET_WHEEL_DELTA_WPARAM(ms->mouseData) / WHEEL_DELTA;
			g_wakeFrame = true;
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
					g_pluginManager.DispatchKey(fid, vk, down);   // フォーカス中DLLへ（起こすのも込み）
				g_wakeFrame = true;
				if (down) ++s_buttonsDown;
				else if (s_buttonsDown > 0) --s_buttonsDown;
			}
		}

		// 掴んでいる間は、掴んだ側のウィンドウだけがクリックを受ける
		//（デスクトップ層の物を、オーバーレイの物の上まで引きずっても持ち替えない）
		const bool desktopDragging = g_desktopSurfaces.IsDragging();
		const bool overlayHoldsDesktop = desktopDragging && GetCapture() == g_hWnd;   // オーバーレイで掴んだ
		// オーバーレイが代わりに描いている所（Win+D の間・タスクバーの上）は、デスクトップ層の物も
		// オーバーレイが受ける（下のウィンドウはデスクトップかタスクバーの裏で、クリックが届かない）
		const bool raised = DesktopWatch::Raised();
		const bool onSurface = overlayDragging || (!desktopDragging && owner != MEMESTICKER_NO_FOCUS)
			|| overlayHoldsDesktop || standId != 0;
		const bool onDesktop = !raised && !overlayHoldsDesktop && (desktopDragging || (!onSurface && deskHit));

		// 判定と描画を分ける：誰かを起こす必要がある時だけフレームを回す。
		// 何も無い所でマウスを動かしても、ここで終わって描画は走らない。
		//   ・乗った／離れた … 両方を起こす（ホバー表示の出入り）
		//   ・上で動いた     … その持ち主を起こす（ホバー位置の変化）
		//   ・押している間   … フォーカス中を起こす（ドラッグでの選択等。外へ出ても追う）
		if (hoverOwner != s_hoverOwner) {
			WakeOwner(s_hoverOwner);
			WakeOwner(hoverOwner);
			s_hoverOwner = hoverOwner;
		}
		else if (wParam == WM_MOUSEMOVE) {
			WakeOwner(hoverOwner);
		}
		if (wParam == WM_MOUSEMOVE && s_buttonsDown > 0) WakeOwner(g_surfaces.FocusedPluginId());
		if (wParam == WM_MOUSEWHEEL) WakeOwner(hoverOwner);

		// 図形の上だけクリックを受け、それ以外は素通しにする（必要な時だけ切り替える）。
		// オーバーレイが拾う場所ではデスクトップ層は素通し（手前が優先）
		SetClickThrough(g_hWnd, !onSurface);
		SetClickThrough(g_hDesktopWnd, !onDesktop);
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
		g_lastInputMs = NowMs();   // 放置の判定に使う
		g_inputSeen = true;
		++g_inputEvents;
		g_lastHookTick = GetTickCount();   // 見張り用（OSが受けた入力の時刻と比べる）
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
	SetClickThrough(g_hWnd, true);
	SetClickThrough(g_hDesktopWnd, true);   // デスクトップ層も同じ（作る前なら何もしない）
}

//------------------------------------------------------------
// フックの見張り（2秒ごと。WM_TIMER から呼ぶ）
//   低レベルのフックは、処理が遅れた時（デバッガで止めた等）に Windows に黙って外されたり、
//   後から付いた別のアプリのフックに入力を止められたりする（後から付けた物が先に呼ばれる）。
//   ・入力はあるのに（GetLastInputInfo）、フックがしばらく何も受けていない → 付け直す
//   ・前面のアプリが変わった → 付け直す（基盤のフックを、また一番先に呼ばれる順へ戻す）
//   付け直しても取れないアプリ（別の経路で入力を受ける・不正対策で止める）は追わない。
//   相手のアプリには手を出さず、自分の側でできることだけをする。
//------------------------------------------------------------
static void HookWatch()
{
	if (g_modalOpen) return;   // ダイアログ中はフックが判定を飛ばすので、見張らない

	static HWND s_lastForeground = nullptr;
	const HWND fg = GetForegroundWindow();
	const bool foregroundChanged = (fg != s_lastForeground) && fg != g_hWnd && fg != g_hDesktopWnd && fg != g_hFullWnd;
	s_lastForeground = fg;

	bool starved = false;
	LASTINPUTINFO li{};
	li.cbSize = sizeof(li);
	if (GetLastInputInfo(&li)) {
		const DWORD now = GetTickCount();
		const bool recentInput = (now - li.dwTime) < 4000;
		const int  missedMs = (int)(li.dwTime - g_lastHookTick);
		// 鑑賞モードはマウスのフックを外しているので、マウスだけの入力でも取りこぼしに見える。
		// その間は前面の変化だけで付け直す。
		starved = g_hookActive && recentInput && missedMs > 1500;
	}
	if (!foregroundChanged && !starved) return;

	const HINSTANCE inst = GetModuleHandleW(nullptr);
	SetKeyHook(true, inst);
	if (g_hookActive) SetHook(true, inst);
	g_lastHookTick = GetTickCount();
	OutputDebugStringW(starved
		? L"[MemeSticker] フックが入力を受けていないので付け直した\n"
		: L"[MemeSticker] 前面のアプリが変わったのでフックを付け直した\n");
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
	const int owner = g_surfaces.TopmostPluginIdAt(pt.x, pt.y);
	if (owner != MEMESTICKER_NO_FOCUS) return owner;
	// 次に、見えている疑似フルスクリーンの物
	const int fullOwner = FullOwnerAt(pt.x, pt.y);
	if (fullOwner != MEMESTICKER_NO_FOCUS) return fullOwner;
	// どちらにも無ければ、見えているデスクトップ層の物
	const int deskId = DesktopSurfaceAt(pt.x, pt.y);
	return deskId ? g_desktopSurfaces.PluginIdOf(deskId) : MEMESTICKER_NO_FOCUS;
}

//------------------------------------------------------------
// 層4（基盤専用の台帳）の画面の置き場所
//------------------------------------------------------------
// 通知の既定の位置：下の中央、タスクバーの少し上。タスクバーの高さは、
// 画面の下端と作業領域の下端の差で求める（上や横に置いていれば0になり、下端から少し上）
Placement NotifyDefaultPlacement()
{
	RECT work{};
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
	const RECT mon = g_systemSurfaces.MonitorRect();
	int taskbar = (int)(mon.bottom - work.bottom);
	if (taskbar < 0) taskbar = 0;
	return Placement{ Anchor::BottomCenter, 0, taskbar + 24,
		NotificationCenter::Width(), NotificationCenter::Height() };
}

// 保存してある置き場所（無ければ既定）を画面に当てる。起動時・解像度の変更・Reset で呼ぶ
void ApplyPanelPositions()
{
	Placement sp{};
	if (g_systemSurfaces.GetPlacement(g_statusPanel.SurfaceId(), sp)) {   // 大きさは今のまま
		if (g_layout.status.custom) { sp.anchor = g_layout.status.anchor; sp.offX = g_layout.status.offX; sp.offY = g_layout.status.offY; }
		else                        { sp.anchor = Anchor::TopRight; sp.offX = 20; sp.offY = 20; }
		g_systemSurfaces.SetPlacement(g_statusPanel.SurfaceId(), sp);
	}
	Placement np = NotifyDefaultPlacement();
	if (g_layout.notify.custom) { np.anchor = g_layout.notify.anchor; np.offX = g_layout.notify.offX; np.offY = g_layout.notify.offY; }
	g_systemSurfaces.SetPlacement(g_notify.SurfaceId(), np);
	g_needsRedraw = true;
}

// ドラッグを離した時：動かした方の位置を、近い方向（9方向）を基準に付け替えて保存する。
// 右下に置いたものは右下基準で残るので、解像度が変わっても右下に残る
void SaveDraggedPanel(int surfaceId)
{
	// 設定画面から位置を変更している時だけ保存する（ホットキーでどけただけなら残さない）
	const bool editing = (surfaceId == g_statusPanel.SurfaceId() && g_layoutEditStatus)
		|| (surfaceId == g_notify.SurfaceId() && g_layoutEditNotify);
	if (!editing) return;

	Placement pl{};
	if (!g_systemSurfaces.GetPlacement(surfaceId, pl)) return;
	// 見た目の位置は同じまま、近い方向の基準に付け替える
	const Placement np = ReanchorPlacement(pl, g_systemSurfaces.MonitorRect());

	PanelPosition pos;
	pos.custom = true;
	pos.anchor = np.anchor;
	pos.offX = np.offX;
	pos.offY = np.offY;
	if (surfaceId == g_statusPanel.SurfaceId())  g_layout.status = pos;
	else if (surfaceId == g_notify.SurfaceId())  g_layout.notify = pos;
	else return;

	g_systemSurfaces.SetPlacement(surfaceId, np);
	g_layout.Save(g_configDir);
}

// 読み込めなかったプラグインが増えていたら、ランチャーへの逃げ道を付けて知らせる
void NotifyRejectedIfIncreased()
{
	int count = 0;
	for (const PluginManager::PluginInfo& p : g_pluginManager.ListPlugins(true))
		if (!p.valid && !p.blocked) ++count;   // 読み込まない設定で見送った物は失敗ではない
	if (count > g_rejectedCount) {
		g_notify.Show("読み込めないプラグインがあります（ランチャーの「読込失敗も表示」で確認）",
			{ "ランチャーを開く" }, [](int index) {
				if (index == 0) { g_launcher.SetVisible(true); g_needsRedraw = true; }
			});
	}
	g_rejectedCount = count;
}

// 台帳の中身が前回見た時から変わったか。変わっていたら覚え直して true。
// DLLが描き直しを頼み忘れても、消えた・動いた・層を移ったサーフェスの古い絵を残さない
bool LedgerChanged(const SurfaceManager& m, unsigned& seen)
{
	if (m.Revision() == seen) return false;
	seen = m.Revision();
	return true;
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
		g_systemSurfaces.SetHiddenPause(!g_overlayVisible);
		// デスクトップ層も一緒に隠す（メメステの表示を丸ごと消すキー）
		ShowWindow(g_hDesktopWnd, g_overlayVisible ? SW_SHOWNOACTIVATE : SW_HIDE);
		g_desktopSurfaces.SetHiddenPause(!g_overlayVisible);
		// 疑似フルスクリーンも一緒に（ウィンドウの出し入れはループで、物があるかと合わせて決める）
		g_fullSurfaces.SetHiddenPause(!g_overlayVisible);
		g_fullNeedsRedraw = true;
		g_needsRedraw = true;
		g_desktopNeedsRedraw = true;
	}
	else if (id == "interact") {
		g_hookActive = !g_hookActive;           // 対話⇄鑑賞をトグル
		SetHook(g_hookActive, GetModuleHandleW(nullptr));
		g_notify.ShowMode(g_hookActive ? "クリック透過：OFF（描かれている所はクリックを拾う）"
		                               : "クリック透過：ON（全部を素通し）");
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
	else if (id == "settings") {
		// 既定では割り当て無し（ランチャーの Settings から開ける）。割り当てれば直接出せる
		g_settingsPanel.SetVisible(!g_settingsPanel.IsVisible());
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
		const int target = CursorTargetPluginId();
		if (target == MEMESTICKER_NO_FOCUS) {
			if (!g_pluginManager.RestoreLastStashed())   // 戻したものにフォーカスも返る
				g_notify.Show("戻すものがありません");
		}
		else if (target != MEMESTICKER_HOST_PLUGINID)
			g_pluginManager.StashPlugin(target);
		g_launcher.Refresh();
		g_needsRedraw = true;
	}
	else if (id == "stash_all") {
		// 表示中の物があれば全部しまい、無ければしまった物を全部戻す（キー1つで往復）
		if (g_pluginManager.StashAll() == 0 && g_pluginManager.RestoreAllStashed() == 0)
			g_notify.Show("戻すものがありません");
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
	else if (id == "render_continuous") {
		// 検証用：常時描画。最適化のせいで描かれない不具合かを切り分ける
		// （切り替えて直るなら、描き直しの申請漏れ）。設定UIができたらそちらへ移す
		// 全体を切り替える。その場限りで保存しない（プラグインごとの設定は設定画面で保存する）
		g_forceContinuous = !g_forceContinuous;
		g_notify.ShowMode(g_forceContinuous ? "常時描画：ON（検証用・保存しない）" : "常時描画：OFF");
		g_needsRedraw = true;
	}
	else if (id == "layer_toggle") {
		// 検証用：カーソルの下のDLLのサーフェスを、もう一方の層へ移す。
		// DLLが自分で層を選ぶ窓口（③-6）ができたら外す
		POINT pt;
		if (!GetCursorPos(&pt)) return;
		bool toDesktop = true;
		int sid = g_surfaces.TopmostIdAt(pt.x, pt.y);       // オーバーレイ側を先に見る（手前）
		if (sid == 0) { sid = g_desktopSurfaces.TopmostIdAt(pt.x, pt.y); toDesktop = false; }
		if (sid == 0) { g_notify.Show("カーソルの下にサーフェスがありません"); return; }
		SurfaceManager& from = toDesktop ? g_surfaces : g_desktopSurfaces;
		SurfaceManager& to   = toDesktop ? g_desktopSurfaces : g_surfaces;
		if (from.PluginIdOf(sid) < MEMESTICKER_FIRST_DLL_ID) { g_notify.Show("基盤の画面は移せません"); return; }
		if (SurfaceManager::Transfer(from, to, sid))
			g_notify.ShowMode(toDesktop ? "デスクトップ層へ移しました（検証用）" : "オーバーレイへ戻しました（検証用）");
	}
	else if (id == "status_drag") {
		// 状態表示の移動モード：邪魔な時にどけるためのもの（動かした位置は保存しない）。
		// 位置を決めて残したい時は、設定画面の「状態表示の位置」から変更する
		g_statusPanel.SetInteractive(!g_statusPanel.IsInteractive());
		g_needsRedraw = true;
	}
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	// 2つ目の MemeSticker を起動しようとした時の知らせ（wWinMain）。動いている方でランチャーを出し、
	// 動いていることを伝える（起動し直したつもりの人が、何も出ずに迷わないように）
	if (g_msgSecondLaunch != 0 && uMsg == g_msgSecondLaunch) {
		if (!g_overlayVisible) RunHotkey("overlay");
		g_launcher.SetVisible(true);   // 出ていても一番手前へ
		g_notify.Show("MemeSticker はもう動いています");
		g_needsRedraw = true;
		return 0;
	}

	switch (uMsg)
	{


		//--------------------------------------------------------
		// マウス入力（TRANSPARENTを外している間＝図形上だけ届く）
		//--------------------------------------------------------
	case WM_MOUSEACTIVATE:
	{
		// 代わりに描いているデスクトップ層の物を触っても、オーバーレイを前面にしない
		//（前面が変わると、デスクトップの持ち上がりが解けうる。下のウィンドウと同じ扱い）
		POINT pt;
		if (GetCursorPos(&pt)
			&& g_surfaces.TopmostPluginIdAt(pt.x, pt.y) == MEMESTICKER_NO_FOCUS
			&& StandInSurfaceAt(pt.x, pt.y) != 0)
			return MA_NOACTIVATE;
		break;
	}
	case WM_TIMER:
		if (wParam == kTimerHookWatch) {
			HookWatch();
			return 0;
		}
		if (wParam == kTimerRestoreDesktop) {
			// 他にウィンドウが無い時の Win+D で隠されたデスクトップ層を出し直す（表示トグルで隠した時は除く）
			KillTimer(hWnd, kTimerRestoreDesktop);
			if (g_overlayVisible && !IsWindowVisible(g_hDesktopWnd)) {
				ShowWindow(g_hDesktopWnd, SW_SHOWNOACTIVATE);
				g_desktopNeedsRedraw = true;
			}
			return 0;
		}
		break;
	case WM_LBUTTONDOWN:
	{
		int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
		// 手前の台帳（層4）から掴む。拾わなければ通常の台帳。
		// 代わりに描いている所では、オーバーレイ側に何も無ければデスクトップ層の物も掴む
		const bool grabbed = g_systemSurfaces.BeginDrag(x, y) || g_surfaces.BeginDrag(x, y)
			|| (g_surfaces.TopmostPluginIdAt(x, y) == MEMESTICKER_NO_FOCUS
				&& StandInSurfaceAt(x, y) != 0 && g_desktopSurfaces.BeginDrag(x, y));
		if (grabbed) {
			SetCapture(hWnd);           // ウィンドウ外でもMOUSEMOVEを受け続ける
			g_needsRedraw = true;
		}
		return 0;
	}
	case WM_MOUSEMOVE:
	{
		if (g_systemSurfaces.IsDragging()) {
			g_systemSurfaces.UpdateDrag(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
			g_needsRedraw = true;
		}
		else if (g_surfaces.IsDragging()) {
			g_surfaces.UpdateDrag(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
			g_needsRedraw = true;       // 変化があったフレームだけ再描画される
		}
		else if (g_desktopSurfaces.IsDragging() && GetCapture() == hWnd) {
			// オーバーレイで掴んだデスクトップ層の物（描き直しは Revision で）
			g_desktopSurfaces.UpdateDrag(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
		}
		return 0;
	}
	case WM_LBUTTONUP:
	{
		if (g_systemSurfaces.IsDragging()) {
			// 基盤の画面（状態表示・通知）は、離した位置をすぐ保存する
			const int id = g_systemSurfaces.DraggingId();
			g_systemSurfaces.EndDrag();
			ReleaseCapture();
			SaveDraggedPanel(id);
		}
		else if (g_surfaces.IsDragging()) {
			g_surfaces.EndDrag();
			ReleaseCapture();
		}
		else if (g_desktopSurfaces.IsDragging() && GetCapture() == hWnd) {
			g_desktopSurfaces.EndDrag();
			ReleaseCapture();
		}
		// 掴んでいた物が途中で消えた・層を移った時は、ドラッグだけ先に終わっている。
		// マウスのキャプチャが残らないように、ここで必ず外す
		if (GetCapture() == hWnd) ReleaseCapture();
		return 0;
	}
	//--------------------------------------------------------
	// 文字入力（テキスト欄に打っている間だけ受ける）
	//--------------------------------------------------------
	case WM_CHAR:
	case WM_KEYDOWN:
	case WM_ACTIVATE:
		if (OnTextInputMessage(uMsg, wParam, lParam)) return 0;
		break;

	//--------------------------------------------------------
	// カーソルの表示（プラグインが隠すよう頼んでいる間は出さない）
	//--------------------------------------------------------
	case WM_SETCURSOR:
		if (!g_cursorVisible) { SetCursor(nullptr); return TRUE; }
		break;


	//--------------------------------------------------------
	// スリープの合図：ロック・解除、画面の消灯・点灯
	//--------------------------------------------------------
	case WM_WTSSESSION_CHANGE:
	case WM_POWERBROADCAST:
		return OnSleepNotify(uMsg, wParam, lParam);

	//--------------------------------------------------------
	// 画面と機器の変化
	//--------------------------------------------------------
	case WM_DISPLAYCHANGE:
		OnDisplayChange();
		return 0;
	case WM_DEVICECHANGE:
		OnDeviceChange(wParam);
		break;

	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(hWnd, uMsg, wParam, lParam);
}

//------------------------------------------------------------
// デスクトップ層のウィンドウ（一番下・触っても前に出ない）
//   検証（DesktopProbe）と同じ作り。他のアプリのウィンドウとの重なりはOSが正しく扱う。
//   ふだんは全面素通し。見えているステッカーの上だけ、マウスフックが素通しを外す。
//------------------------------------------------------------
LRESULT CALLBACK DesktopWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg)
	{
	case WM_MOUSEACTIVATE:
		return MA_NOACTIVATE;   // 触ってもアクティブにならない（前に出てこない）

	//--- マウス（素通しを外している間＝見えているステッカーの上だけ届く）
	//    オーバーレイと同じく、掴んだらキャプチャして、ウィンドウの外へ出ても追う。
	//    他のアプリの下に潜っても、OSが重なりを描くので、奥を動いているように見える
	case WM_LBUTTONDOWN:
	{
		const int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
		// ここに届いた＝OSが「この点ではデスクトップ層が見えている」と判断した。
		// フックの判定（Z順）と食い違っていたら、フォーカスはこちらを正として直し、
		// 食い違いの相手を記録する（Z順の判定で数え方を直すため）
		const int sid = g_desktopSurfaces.TopmostIdAt(x, y);
		if (sid) {
			const int owner = g_desktopSurfaces.PluginIdOf(sid);
			if (g_surfaces.FocusedPluginId() != owner) {
				g_surfaces.SetFocus(owner);
				g_wakeFrame = true;
				wchar_t who[256];
				DesktopZ::Describe(DesktopZ::CoverAt(POINT{ x, y }), who, 256);
				wchar_t line[320];
				swprintf_s(line, L"[DesktopZ] 隠れていると判定したが、クリックはデスクトップ層に届いた: %s\n", who);
				OutputDebugStringW(line);
			}
		}
		if (g_desktopSurfaces.BeginDrag(x, y)) SetCapture(hWnd);
		return 0;
	}
	case WM_MOUSEMOVE:
		if (g_desktopSurfaces.IsDragging())
			g_desktopSurfaces.UpdateDrag(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));   // 描き直しは Revision で
		return 0;
	case WM_LBUTTONUP:
		if (g_desktopSurfaces.IsDragging()) g_desktopSurfaces.EndDrag();
		if (GetCapture() == hWnd) ReleaseCapture();
		return 0;
	case WM_SETCURSOR:
		if (!g_cursorVisible) { SetCursor(nullptr); return TRUE; }
		break;

	case WM_WINDOWPOSCHANGING:
	{
		// 常に一番下。並びを変えられそうになっても一番下に戻す
		WINDOWPOS* wp = (WINDOWPOS*)lParam;
		if (!(wp->flags & SWP_NOZORDER)) wp->hwndInsertAfter = HWND_BOTTOM;
		return 0;
	}
	}
	return DefWindowProcW(hWnd, uMsg, wParam, lParam);
}

//------------------------------------------------------------
// 疑似フルスクリーン層のウィンドウ（普通のアプリと同じ重なり方。Alt+Tab に出る）
//   不透明で画面全体を覆う。クリックは OS がそのまま届ける（素通しの切り替えは無い）。
//   キーは他の層と同じく、低レベルフックからフォーカス中のプラグインへ配る。
//   前面になった・外れたら、持ち主を起こす（IsKeyboardFocused を見てポーズ・再開できるように）。
//------------------------------------------------------------
LRESULT CALLBACK FullWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg)
	{
	case WM_ACTIVATE:
	{
		const int owner = FullTopOwner();
		if (LOWORD(wParam) != WA_INACTIVE && owner != MEMESTICKER_NO_FOCUS)
			g_surfaces.SetFocus(owner);   // Alt+Tab で戻った時も、キーの宛先をゲームへ
		WakeOwner(owner);
		g_wakeFrame = true;
		break;
	}
	case WM_SETCURSOR:
		if (LOWORD(lParam) == HTCLIENT && !g_cursorVisible) { SetCursor(nullptr); return TRUE; }
		break;
	case WM_ERASEBKGND:
		return 1;   // 描くのは Direct3D（GDI で塗ってちらつかせない）
	case WM_CLOSE:
		return 0;   // Alt+F4 では閉じない（終わるのはプラグインが層から物を出した時）
	case WM_SYSCOMMAND:
		if ((wParam & 0xFFF0) == SC_KEYMENU || (wParam & 0xFFF0) == SC_CLOSE) return 0;   // Alt でメニューに入らない
		break;
	case WM_KEYDOWN:
	case WM_KEYUP:
	case WM_SYSKEYDOWN:
	case WM_SYSKEYUP:
		if (wParam != VK_F4) return 0;   // キーは低レベルフックで配る。ここでは鳴らさない
		break;
	}
	return DefWindowProcW(hWnd, uMsg, wParam, lParam);
}

//------------------------------------------------------------
// 通知領域のアイコンのメニュー（左クリックはランチャー）
//   表示を丸ごと隠している時に画面を開いたら、表示も戻す（開いても見えないのを防ぐ）
//------------------------------------------------------------
void OnTrayCommand(TrayIcon::Command cmd)
{
	g_lastInputMs = NowMs();   // 眠っていたら起こす
	const bool opensPanel = cmd == TrayIcon::kLauncher || cmd == TrayIcon::kSettings || cmd == TrayIcon::kHotkeys;
	if (opensPanel && !g_overlayVisible) RunHotkey("overlay");

	switch (cmd) {
	case TrayIcon::kLauncher: g_launcher.SetVisible(true); break;
	case TrayIcon::kSettings: g_settingsPanel.SetVisible(true); break;
	case TrayIcon::kHotkeys:  g_hotkeyPanel.SetVisible(true); break;
	case TrayIcon::kRestart:  RestartSelf(L"--after-restart"); break;
	case TrayIcon::kQuit:     DestroyWindow(g_hWnd); break;
	}
	g_needsRedraw = true;
}

// zip を選ばせる（開く・保存する）。基盤の窓を持ち主にして、オーバーレイより手前に出す
static bool AskZipPath(bool save, const wchar_t* title, const std::wstring& defName, std::wstring& out)
{
	wchar_t buf[MAX_PATH] = {};
	if (!defName.empty()) wcsncpy_s(buf, defName.c_str(), _TRUNCATE);
	OPENFILENAMEW ofn = {};
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = g_hWnd;
	ofn.lpstrFilter = L"zip\0*.zip\0\0";
	ofn.lpstrFile = buf;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrTitle = title;
	ofn.lpstrDefExt = L"zip";
	ofn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
	// ダイアログを閉じるまでの間、フックは横取りせず、監視スレッドは計測を止める
	g_modalOpen = true;
	PauseWatchdog();
	const BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
	ResumeWatchdog();
	g_modalOpen = false;
	g_needsRedraw = true;
	if (!ok) return false;
	out = buf;
	return true;
}

// 更新・引き継ぎの入口（ランチャーの「更新…」と、設定の3つの項目）
static void StartUserAction(const std::string& key)
{
	if (g_updatePanel.IsBusy()) { g_notify.Show("ほかの作業の途中です"); return; }
	std::wstring path;
	if (key == "update") {
		if (AskZipPath(false, L"追加・更新するzipを選ぶ", L"", path)) g_updatePanel.OpenUpdate(path);
	}
	else if (key == "importUser") {
		if (AskZipPath(false, L"読み込む引き継ぎのzipを選ぶ", L"", path)) g_updatePanel.OpenImport(path);
	}
	else if (key == "exportUser") {
		SYSTEMTIME t{};
		GetLocalTime(&t);
		wchar_t name[64];
		swprintf_s(name, L"MemeSticker_引き継ぎ_%04d%02d%02d.zip", t.wYear, t.wMonth, t.wDay);
		if (AskZipPath(true, L"引き継ぎの書き出し先", name, path)) g_updatePanel.StartExport(path);
	}
	g_needsRedraw = true;
}

//------------------------------------------------------------
// 起動引数と再起動
// 起動時に付けられた引数を読み、それに合わせて、基盤を起動し直す
// LaunchArg         ：起動時に付けられた引数を調べる
// RestartSelf       ：再起動
// NotifyAfterRestart：再起動後に表示する通知
//------------------------------------------------------------

/// <summary>
/// 起動時に付けられた引数を調べる。
/// valueを渡すと、見つけた引数のすぐ後ろの引数も入る
/// </summary>
/// <param name="name">探す引数（--after-updateなど）</param>
/// <param name="value">後ろの引数を入れる先</param>
/// <returns>true：あった　false：無かった</returns>
static bool LaunchArg(const wchar_t* name, std::wstring* value)
{
	int argc = 0;
	LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	if (!argv) return false;
	bool found = false;
	for (int i = 1; i < argc; ++i) {
		if (lstrcmpiW(argv[i], name) != 0) continue;
		found = true;
		if (value) *value = (i + 1 < argc) ? argv[i + 1] : L"";
		break;
	}
	LocalFree(argv);
	return found;
}

/// <summary>
/// 基盤の再起動。
/// 渡された引数を付けて新しく起動してから、終了。
/// </summary>
/// <param name="args">新しい方に付ける起動引数</param>
static void RestartSelf(const std::wstring& args)
{
	wchar_t exe[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, exe, MAX_PATH);   // 起動した時の場所。更新では、ここに新しい exe が置かれている
	std::wstring cmd = L"\"" + std::wstring(exe) + L"\" " + args;
	STARTUPINFOW si{};
	si.cb = sizeof(si);
	PROCESS_INFORMATION pi{};
	if (!CreateProcessW(exe, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, g_exeDir.c_str(), &si, &pi)) {
		g_notify.Show("再起動できませんでした。もう一度起動してください");
		return;
	}
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	DestroyWindow(g_hWnd);
}

/// <summary>
///	再起動後に起動引数を見て、イベント通知を出す。
/// </summary>
static void NotifyAfterRestart()
{
	std::wstring from;
	if (LaunchArg(L"--after-update", &from)) {
		std::string f(from.begin(), from.end());
		g_notify.Show(f.empty() ? "更新しました（" + AppVersionNumber() + "）" : "更新しました（" + f + " → " + AppVersionNumber() + "）");
	}
	else if (LaunchArg(L"--after-import")) g_notify.Show("引き継ぎを読み込みました");
}

//------------------------------------------------------------
// 多重起動
//   多重起動を防止
//   IsFirstInstance：最初の起動かを調べ、既に起動中なら起動中の方へ合図を送る
//------------------------------------------------------------

/// <summary>
/// 最初の起動かを調べる。最初なら起動中を示すMutexを持ち続け、既に起動中なら起動中の方へ合図を送る。
/// 再起動（起動時の引数で判断）では、前の基盤が終わるのを待つ
/// </summary>
/// <returns>true：最初の起動　false：既に起動中</returns>
static bool IsFirstInstance()
{
	// もう一度起動しようとしたことを、起動中の方に知らせる合図の番号。
	// MemeSticker同士で同じ番号になるよう、名前を渡してWindowsからもらう
	g_msgSecondLaunch = RegisterWindowMessageW(L"MemeSticker.SecondLaunch");

	// 再起動の時は、前の基盤のMutexが消えるのを待つ
	const bool afterRestart = LaunchArg(L"--after-update")   // 更新の後
		|| LaunchArg(L"--after-import")                       // 引き継ぎの後
		|| LaunchArg(L"--after-restart");                     // トレイなどからの再起動の後

	HANDLE single = nullptr;
	for (int tries = 0; ; ++tries) {
		// 調べると作るを1回でやるので、同時に起動しても両方が最初にならない
		single = CreateMutexW(nullptr, FALSE, kSingleInstanceName);
		if (!(single && GetLastError() == ERROR_ALREADY_EXISTS)) break;   // まだ無かった＝最初の起動

		// 既に起動中（再起動なら、待ちきれなかった時）。起動中の方へ合図を送る
		if (!afterRestart || tries >= 100) {
			if (HWND running = FindWindowW(kClassName, nullptr)) PostMessageW(running, g_msgSecondLaunch, 0, 0);
			CloseHandle(single);
			return false;
		}

		// 開いたまま待つとMutexが消えないので、閉じてから待つ
		CloseHandle(single);
		Sleep(100);
	}

	// Mutexは閉じずに持ち続け、後から起動した物に起動中だと知らせる
	return true;
}

//------------------------------------------------------------
// スリープ
//   誰も見ていない間は、無駄に回さずに基盤を眠らせる
//   RegisterSleepNotify  ：ロックと画面の消灯の通知を、Windowsに頼む
//   OnSleepNotify        ：通知を受け取り、ロック中・消灯中のフラグを書き換える
//   UpdateSleep          ：フラグと放置の時間を見て、眠るか起きるかを決める
//   UnregisterSleepNotify：通知を頼むのをやめる
//   眠るかの判定はUpdateSleepの1か所で行う。OnSleepNotifyはフラグを書くだけにして、
//   3つの条件をまとめて、ループの決まった所で1回だけ判断する
//   眠っている間は、基盤もプラグインも描かない。更新も止まり、
//   keepUpdatingのプラグインだけを頼まれた時刻に起こす
//------------------------------------------------------------

/// <summary>
/// ロック・解除と、画面の消灯・点灯を、このウィンドウに知らせてもらうよう、Windowsに登録する
/// </summary>
static void RegisterSleepNotify(HWND hWnd)
{
	WTSRegisterSessionNotification(hWnd, NOTIFY_FOR_THIS_SESSION);
	g_displayNotify = RegisterPowerSettingNotification(hWnd, &kConsoleDisplayState,
		DEVICE_NOTIFY_WINDOW_HANDLE);
}

/// <summary>
/// ロック・解除と、画面の消灯・点灯の通知を受け取り、ロック中・消灯中のフラグを書き換える。
/// 解除・点灯の時は、最後の入力時刻を今にする。
/// WndProcから、WM_WTSSESSION_CHANGEとWM_POWERBROADCASTの時に呼ぶ。
/// </summary>
/// <returns>WndProcがWindowsへ返す値</returns>
static LRESULT OnSleepNotify(UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg) {
	case WM_WTSSESSION_CHANGE:
		if (wParam == WTS_SESSION_LOCK) g_locked = true;
		else if (wParam == WTS_SESSION_UNLOCK) { g_locked = false; g_lastInputMs = NowMs(); }
		return 0;
	case WM_POWERBROADCAST:
		if (wParam == PBT_POWERSETTINGCHANGE) {
			const POWERBROADCAST_SETTING* ps = (const POWERBROADCAST_SETTING*)lParam;
			if (ps && ps->PowerSetting == kConsoleDisplayState && ps->DataLength >= sizeof(DWORD)) {
				const DWORD state = *(const DWORD*)ps->Data;   // 0=消灯 / 1=点灯 / 2=暗くなっただけ
				g_displayOff = (state == 0);
				if (state != 0) g_lastInputMs = NowMs();
			}
		}
		return TRUE;
	}
	return 0;
}

/// <summary>
/// 眠るか起きるかを決める。メインループの中で、時刻を取った直後に呼ぶ。
/// ロック中か画面が消えていれば、設定に関係なく眠る。放置は、設定の時間を超えたら眠る（0なら無効）。
/// 眠る・起きるが変わった時だけ、プラグインと状態表示に伝え、描き直しを頼む。
/// </summary>
void UpdateSleep()
{
	bool idle = IdleExpired(g_nowMs, g_lastInputMs, g_hostSettings.sleepSeconds);
	if (idle) {
		// フックは、管理者権限で動くアプリへの入力などを受け取れない。
		// 使われているのに放置と判断しないよう、OS全体の最後の入力時刻でも確かめる。
		// GetLastInputInfoの時刻は32bitで、約49.7日で一周して0に戻る。
		// ただ、32bit同士の差（今 − 最後の入力）は、一周を跨いでも正しく出るので、差だけを使って64bitの時刻に直す。
		LASTINPUTINFO li{ sizeof(li) };
		if (GetLastInputInfo(&li)) {
			const DWORD since = GetTickCount() - li.dwTime;
			const long long osLast = g_nowMs - (long long)since;
			if (osLast > g_lastInputMs) {
				g_lastInputMs = osLast;
				idle = IdleExpired(g_nowMs, g_lastInputMs, g_hostSettings.sleepSeconds);
			}
		}
	}

	const bool want = g_locked || g_displayOff || idle;
	if (want == g_sleeping) return;
	g_sleeping = want;
	g_pluginManager.SetAsleep(want);
	g_statusPanel.SetSleeping(want);
	if (want) g_drawSleepFrame = true;   // 眠る直前に1回だけ描かせて状態表示を「スリープ中」にする
	else      g_needsRedraw = true;      // 起きたら1回描き直す
	g_statWindowReset = true;            // 集計は眠っていた時間を含めずに始め直す
}

/// <summary>
/// ロック・解除と、画面の消灯・点灯の通知を解除する
/// </summary>
static void UnregisterSleepNotify(HWND hWnd)
{
	WTSUnRegisterSessionNotification(hWnd);
	if (g_displayNotify) UnregisterPowerSettingNotification(g_displayNotify);
}

//------------------------------------------------------------
// 画面と機器の変化
//   画面や機器が変わっても、基盤がそのまま使えるようにする
//   QueryRefreshHz  ：モニターのリフレッシュレート(Hz)を取得
//   UpdateRefreshHz ：描画計算をリフレッシュレートに合わせる
//   OnDisplayChange ：モニターの状態変化に合わせて、画面を更新
//   OnDeviceChange  ：ゲームパッドが抜き差しされた時に、再検索
//------------------------------------------------------------

/// <summary>
/// モニターのリフレッシュレート(Hz)を取得。取れなければ60とみなす。
/// Windowsが整数で返すので、小数のリフレッシュレートも整数で扱う。
/// </summary>
static int QueryRefreshHz()
{
	DEVMODEW dm = {};
	dm.dmSize = sizeof(dm);
	if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
		return (int)dm.dmDisplayFrequency;
	return 60;
}

/// <summary>
/// 描画計算をリフレッシュレートに合わせる。
/// </summary>
static void UpdateRefreshHz()
{
	g_refreshHz = QueryRefreshHz();
	g_settingsPanel.SetRefreshHz(g_refreshHz);
}

/// <summary>
/// 解像度などが変わった時に、画面の大きさに関わる物を合わせ直す。
/// 画面に出す物は画面からの相対位置で持っているので、画面の大きさを渡し直せば正しい位置に収まる
/// </summary>
static void OnDisplayChange()
{
	const int w = GetSystemMetrics(SM_CXSCREEN);
	const int h = GetSystemMetrics(SM_CYSCREEN);
	g_surfaces.SetMonitorRect(RECT{ 0, 0, w, h });
	g_systemSurfaces.SetMonitorRect(RECT{ 0, 0, w, h });
	g_desktopSurfaces.SetMonitorRect(RECT{ 0, 0, w, h });
	g_fullSurfaces.SetMonitorRect(RECT{ 0, 0, w, h });
	g_fullNeedsRedraw = true;
	DesktopWatch::SetScreen(RECT{ 0, 0, w, h });
	g_desktopNeedsRedraw = true;
	// 解像度と一緒に、リフレッシュレートも変わることがある
	UpdateRefreshHz();
	// 基盤の画面の既定の位置は、画面の大きさとタスクバーで決まるので、置き直す
	ApplyPanelPositions();
	g_needsRedraw = true;
}

/// <summary>
/// ゲームパッドが抜き差しされた時に、再検索。
/// (DirectInputは再検索が必要なため、XInputは不要)
/// </summary>
static void OnDeviceChange(WPARAM wParam)
{
	if (wParam == 0x0007 /* DBT_DEVNODES_CHANGED */) g_pads.DevicesChanged();
}

//------------------------------------------------------------
// 文字入力
//   入力欄（ランチャーの検索欄や、プラグインの文字を打つ欄）に打っている間だけ、キーと文字を受け取る。
//   InitTextInput     ：使うウィンドウ（IMEとクリップボード用）と、入力欄の場所を調べるSurfaceManagerを渡し、IMEを無効にして始める
//   OnTextInputMessage：WndProcから、文字・キー・前面の切り替わりを受け取る
//   ValidateTextInput ：今の状態が、文字入力を続けられる条件を満たしているかを調べ、満たしていなければ終わらせる
//   他の機能（フック、ホットキー、設定画面）は、文字入力を使うだけで、ここには置かない
//------------------------------------------------------------

/// <summary>
/// オーバーレイのウィンドウ（IMEとクリップボード用）と、入力欄の場所を調べるSurfaceManagerを渡し、IMEを無効にして始める
/// </summary>
static void InitTextInput(HWND hWnd)
{
	// 入力欄にいない時にキーを押しても、IMEの変換窓が出ないように、最初は無効にする
	g_textInput.Init(hWnd, &g_surfaces);
	g_textInput.SetDesktopSurfaces(&g_desktopSurfaces);	// デスクトップ層の入力欄でも打てるように
	g_pluginManager.SetTextInput(&g_textInput);	// プラグインからも文字入力を使えるようにする
}

/// <summary>
/// 文字・キー・前面の切り替わりを受け取る
/// </summary>
/// <returns>true：処理した（WndProcは0を返す）　false：処理していない（Windowsの普通の処理に任せる）</returns>
static bool OnTextInputMessage(UINT uMsg, WPARAM wParam, LPARAM)
{
	switch (uMsg) {
	case WM_CHAR: // 打たれた文字。IMEで確定した文字列も、WindowsがWM_CHARにして送ってくる
		// 入力欄の持ち主に起きるフラグを立てる。次の更新で持ち主が文字を受け取り、入力欄を描き直す（変化がない時は更新しない作りのため）
		if (g_textInput.OnChar(wParam)) { WakeOwner(g_textInput.Owner()); return true; }
		return false;
	case WM_KEYDOWN: // 文字にならないキー（Backspace、矢印など）
		if (g_textInput.OnKeyDown(wParam)) { WakeOwner(g_textInput.Owner()); return true; }
		return false;
	case WM_ACTIVATE: // 別のアプリへ移ったら、打っている途中でも取り消す。Windowsの普通の処理も要るのでfalse
		if (LOWORD(wParam) == WA_INACTIVE && g_textInput.IsAnyActive()) {
			g_textInput.Cancel();
			g_needsRedraw = true;
		}
		return false;
	}
	return false;
}

/// <summary>
/// 今の状態が、文字入力を続けられる条件を満たしているかを調べ、満たしていなければ終わらせる（変換途中の文字を捨て、IMEを無効に戻す）。
/// 終わらせる判断はここに一任するので、止める・しまう等の処理の側で終わらせる必要はない。メインループで毎回呼ぶ。
/// </summary>
static void ValidateTextInput()
{
	if (!g_textInput.IsAnyActive()) return;     // 文字入力していない時は調べない

	// 入力欄の持ち主が、まだ文字を受け取れる状態か。基盤の画面は常に受け取れる。プラグインは、動いていて画面に見えている時だけ
	const int owner = g_textInput.Owner();
	const bool alive = (owner == MEMESTICKER_HOST_PLUGINID)
		|| (g_pluginManager.IsRunning(owner) && g_pluginManager.IsPluginVisible(owner));

	// 入力欄の持ち主を、オーバーレイとデスクトップ層の両方から探す（層を移っても入力を続けるため）
	const int sid = g_textInput.SurfaceId();
	const int surfaceOwner = g_surfaces.Contains(sid) ? g_surfaces.PluginIdOf(sid)
		: g_desktopSurfaces.PluginIdOf(sid);
	const bool ok = alive
		&& g_overlayVisible                          // オーバーレイが表示されている
		&& GetForegroundWindow() == g_hWnd           // オーバーレイが前面にいる（前面でないと文字が届かない）
		&& g_surfaces.FocusedPluginId() == owner     // フォーカスが入力欄の持ち主にある
		&& surfaceOwner == owner;                    // 入力欄がまだあり、持ち主の物のまま

	if (!ok) {
		g_textInput.Cancel();
		g_needsRedraw = true;                        // 入力欄が閉じた見た目にする
	}
}

//------------------------------------------------------------
// 監視スレッド
//   メインループの固まりを検知し、終了するか聞く（プラグインの無限ループなどで操作できなくなるのを防ぐ）
//   WatchdogMain     ：スレッドの本体
//   StartWatchdog    ：スレッドを始める
//   StopWatchdog     ：終わりの合図を出し、終わるまで待機
//   CountWatchdogLoop：メインループが回っていることを伝える
//   PauseWatchdog    ：固まったと判断するのを止める（止まる処理の前）
//   ResumeWatchdog   ：止めた判断を戻す（止まる処理の後）
//------------------------------------------------------------

// メインループが回っているかを、監視スレッドが知るためのカウント。前回読んだ値から変化していれば回っている
static std::atomic<unsigned> g_loopCount{ 0 };
// 0より大きい間は、ループカウントが変化しなくても固まったと判断しない（PauseWatchdog・ResumeWatchdogで増減する）
static std::atomic<int>      g_pauseCount{ 0 };
// 監視スレッドを終わらせる合図
static std::atomic<bool>     g_watchdogQuit{ false };

// 何秒変化がなければ固まったと判断するか。短いと、重い処理を固まったと間違える
static const int  kWatchdogTimeoutSec = 10;
// 監視スレッド。StartWatchdogで作り、StopWatchdogで終わるのを待つ
static std::thread g_watchdogThread;

/// <summary>
/// メインループが固まっていないかを見張る、監視スレッドの本体。
/// ループカウントが一定時間変化しなければ、固まったと判断して終了するか聞く（PauseWatchdogで止められている間は除く）
/// </summary>
static void WatchdogMain()
{
	unsigned last = g_loopCount.load();
	int stalled = 0;         // 変化がなかった秒数
	bool asked = false;      // 断られた後に再度ダイアログを出さない

	while (!g_watchdogQuit.load()) {
		Sleep(1000);
		if (g_watchdogQuit.load()) break;

		const unsigned now = g_loopCount.load();
		if (now != last) { last = now; stalled = 0; continue; }

		// PauseWatchdogで止められている間は数えない
		if (g_pauseCount.load() > 0) { stalled = 0; continue; }

		if (++stalled < kWatchdogTimeoutSec || asked) continue;
		asked = true;

		// ダイアログを出す前に消したカーソルを戻す。(プラグインなどで消されている場合があるため)
		while (ShowCursor(TRUE) < 0) {}

		// 持ち主のウィンドウは指定しない。固まったメインスレッドのウィンドウを持ち主にすると、こちらも止まる。
		// TOPMOSTは、オーバーレイに隠れないため
		const int r = MessageBoxW(nullptr,
			L"MemeSticker が応答していません。\n"
			L"プラグインが停止している可能性があります。終了しますか？",
			L"MemeSticker",
			MB_YESNO | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);

		// メインループが固まっていて片付けられないので、そのまま終わらせる
		if (r == IDYES) TerminateProcess(GetCurrentProcess(), 1);
	}
}

/// <summary>監視スレッドを始める</summary>
static void StartWatchdog()
{
	g_watchdogThread = std::thread(WatchdogMain);
}

/// <summary>監視スレッドに終わりの合図を出し、終わるまで待つ</summary>
static void StopWatchdog()
{
	g_watchdogQuit.store(true);
	// 待たずに終わると、スレッドが動いたまま変数が消えて強制終了になる
	if (g_watchdogThread.joinable()) g_watchdogThread.join();
}

/// <summary>メインループが回っていることを、監視スレッドに伝える。メインループの頭で毎回呼ぶ</summary>
static void CountWatchdogLoop()
{
	g_loopCount.fetch_add(1);
}

/// <summary>
/// 監視スレッドが、固まったと判断するのを止める。止まる処理の前に呼び、終わったらResumeWatchdogを呼ぶ。
/// 重なっても、全部Resumeされるまで止めたまま。メインスレッドからだけ呼ぶ
/// </summary>
static void PauseWatchdog()
{
	g_pauseCount.fetch_add(1);
}

/// <summary>
/// PauseWatchdogで止めた判断を戻す。メインスレッドからだけ呼ぶ
/// </summary>
static void ResumeWatchdog()
{
	if (g_pauseCount.load() <= 0) {
		OutputDebugStringW(L"[MemeSticker] PauseWatchdogより多くResumeWatchdogが呼ばれた\n");
		return;   // 0より下げない（下げると、次のPauseで止まらなくなる）
	}
	g_pauseCount.fetch_sub(1);
}

//------------------------------------------------------------
// エントリポイント
//------------------------------------------------------------
int WINAPI wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int)   // 注釈は Windows の宣言とそろえる
{
	// 多重起動を防止
	if (!IsFirstInstance()) {
		return 0;
	}

	// DPIスケーリング環境でも物理ピクセルで扱う宣言（マニフェストでも可）
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

	//--- ウィンドウクラス登録（1クラスのみ。判定用クラスは廃止）
	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = WndProc;
	wc.hInstance = hInstance;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.hIcon = LoadIconW(hInstance, L"APPICON");   // res\MemeSticker.rc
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

	//--- デスクトップ層のウィンドウ（一番下。常に手前にはしない＝他のアプリより奥に描ける）
	//  WS_EX_NOACTIVATE  : 触っても前面にならない
	//  WS_EX_TRANSPARENT : 初期=全面素通し。フックが、見えているステッカーの上で外す
	{
		WNDCLASSEXW dwc = wc;
		dwc.lpfnWndProc = DesktopWndProc;
		dwc.lpszClassName = kDesktopClassName;
		RegisterClassExW(&dwc);
	}
	g_hDesktopWnd = CreateWindowExW(
		WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
		kDesktopClassName, L"MemeSticker Desktop",
		WS_POPUP,
		0, 0, screenW, screenH,
		nullptr, nullptr, hInstance, nullptr);
	if (!g_hDesktopWnd) return -1;

	//--- 疑似フルスクリーン層のウィンドウ（普通のウィンドウ。物がある間だけ出す）
	//  WS_EX_APPWINDOW          : Alt+Tab とタスクバーに出す（出している間だけ）
	//  WS_EX_NOREDIRECTIONBITMAP: 中身は DirectComposition が出す（GDI の描画面を作らない）
	//  レイヤードにしない：クリックは普通のウィンドウとして OS が届ける
	{
		WNDCLASSEXW fwc = wc;
		fwc.lpfnWndProc = FullWndProc;
		fwc.lpszClassName = kFullClassName;
		fwc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
		RegisterClassExW(&fwc);
	}
	g_hFullWnd = CreateWindowExW(
		WS_EX_APPWINDOW | WS_EX_NOREDIRECTIONBITMAP,
		kFullClassName, L"MemeSticker",
		WS_POPUP,
		0, 0, screenW, screenH,
		nullptr, nullptr, hInstance, nullptr);
	if (!g_hFullWnd) return -1;

	// スリープ通知の登録
	RegisterSleepNotify(hWnd);

	// 文字入力の受付
	InitTextInput(hWnd);

	//--- レンダラ初期化（D3D11 + DirectComposition）と、オーバーレイへの出力（合成用スワップチェーン）
	if (FAILED(g_renderer.Init()) || !(g_overlayOut = g_renderer.CreateOutput(hWnd, screenW, screenH))) {
		MessageBoxW(nullptr, L"Renderer初期化に失敗しました。", L"MemeSticker", MB_OK | MB_ICONERROR);
		return -1;
	}
	// デスクトップ層への出力（デバイスと画像はオーバーレイと共有）
	g_desktopOut = g_renderer.CreateOutput(g_hDesktopWnd, screenW, screenH);
	if (!g_desktopOut) {
		MessageBoxW(nullptr, L"デスクトップ層の初期化に失敗しました。", L"MemeSticker", MB_OK | MB_ICONERROR);
		return -1;
	}
	// 疑似フルスクリーン層への出力（作れなければ、この層を使えない基盤として続ける）
	g_fullOut = g_renderer.CreateOutput(g_hFullWnd, screenW, screenH);
	if (!g_fullOut) OutputDebugStringW(L"[MemeSticker] 疑似フルスクリーン層の初期化に失敗。この層は使えない\n");

	g_surfaces.SetMonitorRect(RECT{ 0, 0, screenW, screenH });   // 今はプライマリ1枚
	g_systemSurfaces.SetMonitorRect(RECT{ 0, 0, screenW, screenH });
	g_surfaces.SetAbove(&g_systemSurfaces);   // 層4を通常の台帳の上にくっつける
	g_surfaces.SetIdSource(&g_surfaceIds);         // IDは全部の台帳で通し番号
	g_systemSurfaces.SetIdSource(&g_surfaceIds);
	g_systemSurfaces.SetLayer(Layer::System);
	g_desktopSurfaces.SetMonitorRect(RECT{ 0, 0, screenW, screenH });
	g_desktopSurfaces.SetIdSource(&g_surfaceIds);
	g_desktopSurfaces.SetLayer(Layer::Desktop);
	g_pluginManager.SetDesktopSurfaces(&g_desktopSurfaces);   // DLLの窓口が両方の台帳を引けるように
	// デスクトップ層の物が、その点で他のアプリに隠れていないか（IsTopmostAt で使う）
	g_pluginManager.SetDesktopVisibleQuery([](int x, int y) {
		return RectMath::Contains(DesktopWatch::Pieces(), POINT{ x, y })
			|| DesktopZ::IsDesktopVisibleAt(POINT{ x, y }, g_fullShown ? g_hFullWnd : nullptr);
	});
	g_fullSurfaces.SetMonitorRect(RECT{ 0, 0, screenW, screenH });
	g_fullSurfaces.SetIdSource(&g_surfaceIds);
	g_fullSurfaces.SetLayer(Layer::Game);
	if (g_fullOut) {
		g_pluginManager.SetFullscreenSurfaces(&g_fullSurfaces);
		g_pluginManager.SetFullscreenVisibleQuery([](int x, int y) { return FullVisibleAt(x, y); });
	}

	// 音の初期化（XAudio2）。失敗しても致命ではないので続行（無音になるだけ）。
	g_audio.Init();

	// exe のあるフォルダを基準に plugins\ を走査（カレントではなく exe 基準）
	wchar_t exePath[MAX_PATH];
	GetModuleFileNameW(nullptr, exePath, MAX_PATH);
	std::wstring dir = exePath;
	dir = dir.substr(0, dir.find_last_of(L"\\/"));   // exe のあるフォルダ
	g_exeDir = dir;
	// 前の更新の残り（入れ替えた古い exe・DLL）を消す。動いている間は消せないので、起動した時に
	Updater::CleanupLeftovers(std::filesystem::path(dir));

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
		g_fonts.Init(&g_font, fontPath, fontUpload, &g_renderer);
		// 基盤の画面の文字の大きさの役割（本文は g_font の 18px）。読めなければ本文の大きさで描く
		UiStyle& hs = HostUiStyle();
		hs.fontTitle = g_fonts.Load(L"", 20);
		hs.fontText  = g_fonts.Load(L"", 16);
		hs.fontSmall = g_fonts.Load(L"", 14);
	}
	g_pluginDir = dir + L"\\plugins";      // ← その中の plugins\ だけ見る

	// ユーザーの物（設定・保存データ）の置き場。user\ は自動で作られ、フォルダごと
	// コピーすれば引き継げる（コピーしなければ初期状態から始まる）。配布物とは混ぜない。
	// ホットキーの差分を読む前に決める（読む時に空だと、差分が当たらない）。
	g_userDir = UserDirPrepare(dir);
	g_configDir = g_userDir + L"\\config";
	CreateDirectoryW(g_configDir.c_str(), nullptr);
	g_pluginManager.SetDataRoot(g_userDir + L"\\data");
	g_hostSettings.Load(g_configDir);       // 基盤の設定（無ければ既定のまま）

	// 基盤のホットキーを先に読む。一覧の先頭＝発火も最優先になり、
	// 後から入ったDLLが基盤のキーを止められない（逃げ道の担保）。
	g_hotkeys.LoadFromFile(dir + L"\\hotkey.json", MEMESTICKER_HOST_PLUGINID, kAppDevBuild);   // 開発版の基盤だけ、開発用のキーも読む
	// 差分の置き場所は config/_host/hotkey.json（以前の置き場所も読む）
	g_hotkeys.ApplyOverrides(ConfigHotkeyReadPath(g_configDir, kHostConfigName), MEMESTICKER_HOST_PLUGINID);

	g_pluginManager.SetCursorSource(&g_cursorX, &g_cursorY);
	g_pluginManager.SetWheelSource(&g_wheelNotches);
	g_pluginManager.SetFonts(&g_fonts);
	g_pluginManager.SetHotkeys(&g_hotkeys, g_configDir); // プラグインのホットキーを読ませる
	// 別の作業で画像を読む口（DLLの LoadImageAsync）。番号は先に取り、中身はループで入れる
	g_assetEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	g_assets.SetAsyncHooks(
		[]() { return g_renderer.ReserveTexture(); },
		[](int gpuId, const DecodedImage& img) {
			return g_renderer.FillTextureArray(gpuId, img.pixels.data(), img.width, img.height,
				img.frameCount, img.premultiplied);
		},
		[]() { if (g_assetEvent) SetEvent(g_assetEvent); });
	g_pluginManager.SetBlockedTags(g_hostSettings.blockedTags);   // 中身の注意で読み込まない物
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
	g_statusPanel.SetInput(g_cursorX, g_cursorY, g_wheelNotches);
	g_statusPanel.Create(g_systemSurfaces);   // 層4（基盤専用・いちばん手前）

	// === 通知（層4。下の中央、タスクバーの少し上）===
	g_notify.Create(g_systemSurfaces, g_hostInput, g_cursorX, g_cursorY);
	g_layout.Load(g_configDir);
	ApplyPanelPositions();

	// === ランチャー（プラグイン一覧・再読み込み）===
	g_launcher.Create(g_surfaces, g_pluginManager, g_assets, g_audio,
		g_hostInput, g_cursorX, g_cursorY, g_wheelNotches, g_pluginDir);
	// PC起動時の自動起動では出さない（通知領域のアイコンかホットキーで出す）
	if (AutoStart::LaunchedAtStartup()) g_launcher.SetVisible(false);
	// 起動演出を受け持つプラグインがいれば、演出が終わるまで、それを一番前に置く。
	// 後から起動した物（チュートリアル等）より手前に並べ、キー入力も渡し、ランチャーは出すのを待つ。
	// 並べるのは基盤で、プラグインには他の物を触らせない（SDK の MS_FEATURE_STARTUP_INTRO）
	g_introHoldId = g_pluginManager.FindRunningWithFeature(MS_FEATURE_STARTUP_INTRO);
	if (g_introHoldId) {
		g_introHoldUntilMs = NowMs() + kIntroHoldMaxMs;
		g_introPrevFocus = g_surfaces.FocusedPluginId();   // 起動したら操作できる状態にする物（focusOnStart）
		g_pluginManager.BringPluginToFront(g_introHoldId);
		g_surfaces.SetFocus(g_introHoldId);
		g_introHoldLauncher = g_launcher.IsVisible();
		if (g_introHoldLauncher) g_launcher.SetVisible(false);
	}

	// === キーコンフィグ画面（既定では出さない。ホットキーで開く）===
	g_hotkeyPanel.Create(g_surfaces, g_hotkeys, g_hostInput,
		g_cursorX, g_cursorY, g_wheelNotches, g_configDir);
	g_hotkeyPanel.SetTextInput(&g_textInput);   // 検索の欄に打てるように（基盤の持ち主として使う）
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

	// === 設定画面（既定では出さない。ランチャーの Settings から開く）===
	UpdateRefreshHz();
	g_settingsPanel.Create(g_surfaces, g_pluginManager, g_hostSettings, g_hostInput,
		g_cursorX, g_cursorY, g_wheelNotches, g_configDir);
	g_settingsPanel.SetTextInput(&g_textInput);   // 検索の欄に打てるように（基盤の持ち主として使う）

	// ランチャーのヘッダから設定画面・キー設定画面を開けるようにする
	// （ホットキーを覚えていなくても辿り着ける。既に出ていれば手前に出すだけ）
	g_settingsPanel.SetLayout(&g_layout, []() { ApplyPanelPositions(); },
		[](const std::string& key, bool on) {
			// 設定画面から位置の変更を始める・終える。この間に動かした位置は保存される
			if (key == "statusPos") { g_layoutEditStatus = on; g_statusPanel.SetInteractive(on); }
			else if (key == "notifyPos") { g_layoutEditNotify = on; g_notify.SetMoveMode(on); }
			g_needsRedraw = true;
		});
	// ホットキー一覧の「実行」：ホットキーを押したのと同じ経路で実行する
	g_hotkeyPanel.SetOnRun([](int owner, const std::string& id) {
		if (g_textInput.IsAnyActive()) g_textInput.Cancel();
		if (owner == MEMESTICKER_HOST_PLUGINID) { RunHotkey(id); return; }
		bool deliverOnStart = false;
		for (const HotkeyEntry& e : g_hotkeys.Entries())
			if (e.owner == owner && e.id == id) { deliverOnStart = e.deliverOnStart; break; }
		g_pluginManager.DispatchHotkey(owner, id.c_str(), deliverOnStart);
		g_needsRedraw = true;
	});
	g_settingsPanel.SetOnSaved([]() {
		// 中身の注意が変わったら、当てはまるプラグインを外す・読み込み直す（一覧は SetOnChanged で取り直す）
		if (!HostSettings::SameTags(g_pluginManager.BlockedTags(), g_hostSettings.blockedTags))
			g_pluginManager.ApplyBlockedTags(g_hostSettings.blockedTags, g_pluginDir, g_surfaces, g_assets, g_audio);
		g_notify.Show("設定を保存しました");
		g_needsRedraw = true;
	});
	g_settingsPanel.SetOnQuit([]() { DestroyWindow(g_hWnd); });
	g_settingsPanel.SetOnAction([](const std::string& key) { StartUserAction(key); });

	// === 更新と引き継ぎの画面（既定では出さない）===
	{
		UpdatePanel::Hooks hooks;
		hooks.notify = [](const std::string& s) { g_notify.Show(s); g_needsRedraw = true; };
		hooks.reloadPlugins = []() {
			g_pluginManager.Reload(g_pluginDir, g_surfaces, g_assets, g_audio);
			g_launcher.Refresh();
			g_needsRedraw = true;
		};
		hooks.restart = [](const std::wstring& args) { RestartSelf(args); };
		hooks.wake = []() { PostMessageW(g_hWnd, WM_NULL, 0, 0); };   // 別の作業から。ループを起こす
		g_updatePanel.Create(g_surfaces, g_pluginManager, g_hostInput, g_cursorX, g_cursorY,
			g_exeDir, AppVersionNumber(), std::move(hooks));
	}
	g_hotkeyPanel.SetOnSaved([]() { g_notify.Show("キー設定を保存しました"); });
	g_pluginManager.SetOpenHotkeySettings([](int owner, const std::string& id) {
		const bool ok = g_hotkeyPanel.OpenAt(owner, id);
		g_needsRedraw = true;
		return ok;
	});
	g_pluginManager.SetOpenSettings([](int owner, const std::string& key) {
		const bool ok = g_settingsPanel.OpenAt(owner, key);
		g_needsRedraw = true;
		return ok;
	});
	g_hotkeyPanel.SetOnReload([]() {
		g_pluginManager.Reload(g_pluginDir, g_surfaces, g_assets, g_audio);
		g_launcher.Refresh();
		g_needsRedraw = true;
	});
	g_launcher.SetOpenSettings([]() { g_settingsPanel.SetVisible(true); g_needsRedraw = true; });
	g_launcher.SetOpenHotkeys([]() { g_hotkeyPanel.SetVisible(true); g_needsRedraw = true; });
	g_launcher.SetOnUpdate([]() { StartUserAction("update"); });
	
	// 一覧が変わったら画面側を取り直す。ランチャーのボタン以外（ホットキーでの
	// 起動、DLL自身の RequestStop）でも状態が変わるため、通知で追従させる。
	g_pluginManager.SetOnChanged([]() {
		g_launcher.Refresh();
		g_hotkeyPanel.RefreshRows();
		g_settingsPanel.RefreshRows();
		NotifyRejectedIfIncreased();   // 再読み込みで読めないものが増えたら知らせる
		g_needsRedraw = true;
		});
	NotifyRejectedIfIncreased();       // 起動時に読めなかったもの
	NotifyAfterRestart();              // 再起動後に通知を出す

	// === 通知領域のアイコン ===
	g_tray.Create(hInstance, L"APPICON", L"MemeSticker（メメステ）", OnTrayCommand);
	g_tray.SetOnMenuOpen(PauseWatchdog);
	g_tray.SetOnMenuClose(ResumeWatchdog);

	// カーソルの表示／非表示はホストのウィンドウの仕事。DLLは申請するだけ。
	// キーボードの受け取り。全画面で遊ぶプラグインが、キーを他のアプリへ流さないために使う
	g_pluginManager.SetKeyboardFocusSink(
		[](bool fullscreen) {
			// 他のアプリから受け取る時は、そのアプリを覚えておく（疑似フルスクリーンをしまう時に返す）
			const HWND fg = GetForegroundWindow();
			if (fg && fg != g_hWnd && fg != g_hDesktopWnd && fg != g_hFullWnd) g_prevForeground = fg;
			if (!fullscreen) return SetForegroundWindow(g_hWnd) != FALSE;
			ShowFullWindow(true, true);   // 層に移した直後でまだ出していなくても、ここで出して前面に
			return GetForegroundWindow() == g_hFullWnd;
		},
		[]() { const HWND fg = GetForegroundWindow(); return fg == g_hWnd || (fg && fg == g_hFullWnd); });
	// ゲームパッド。読むのは別の作業で、ここでは最後に読めた物を写すだけ
	g_pads.SetWindow(g_hWnd);
	g_pluginManager.SetPadSource([](int index, MsPadState& out) { return g_pads.Get(index, out); });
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

			// ダイアログを閉じるまでの間、フックは横取りせず、監視スレッドは計測を止める
			g_modalOpen = true;
			PauseWatchdog();
			const BOOL ok = GetOpenFileNameW(&ofn);
			ResumeWatchdog();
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
	SetTimer(g_hWnd, kTimerHookWatch, 2000, nullptr);   // フックの見張り（外された・負けたら付け直す）
	SetHook(true, hInstance);      // マウス（対話モードで開始）

	ShowWindow(hWnd, SW_SHOW);
	ShowWindow(g_hDesktopWnd, SW_SHOWNOACTIVATE);
	SetWindowPos(g_hDesktopWnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
	// デスクトップ層の見え方を見張る（Win+D・全体が隠れている）。OSの通知で調べる
	DesktopWatch::Start(g_hDesktopWnd, g_hWnd, RECT{ 0, 0, screenW, screenH });

	StartWatchdog();
	//--------------------------------------------------------
	// メインループ：イベント駆動 + ダーティフラグ
	//   何も起きていない間は MsgWaitForMultipleObjectsEx で完全に眠る。
	//   （プロトタイプのPeekMessageスピンループを廃止 → アイドル時CPUほぼ0%）
	//--------------------------------------------------------
	// 時刻はループの頭で1回取る。DLLの RequestUpdateAfter もこの値を基準にする
	g_nowMs = NowMs();
	g_pluginManager.SetClockSource(&g_nowMs);
	long long prevMs = g_nowMs;

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
	// 高精度の待機タイマー（初期化時に1回だけ作る）
	g_waitTimer = CreateWaitableTimerExW(nullptr, nullptr,
		CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
	if (!g_waitTimer) OutputDebugStringW(L"[MemeSticker] 高精度タイマーが使えない環境。通常の待ち方にする\n");
	g_lastInputMs = g_nowMs;   // 起動した時を最後の入力とみなす

	// 状態表示の数値（1秒ごとに集計）
	long long statStart = g_nowMs;
	// 全体の回数。Loop は入力で起こされた周回を除く（マウスを動かすだけで大きく増え、
	// 「止まっているか」が読めなくなるため）。入力そのものの数は別に数える
	int statLoops = 0, statUpdates = 0, statDraws = 0;
	int statFocusId = MEMESTICKER_NO_FOCUS;   // 集計を始めた時のフォーカス
	long long statFocusUpd = 0, statFocusDraw = 0;   // その時点のフォーカス中プラグインの累計

	bool running = true;
	while (running)
	{
		CountWatchdogLoop();

		//----------------------------------------------------
		// どれだけ眠るか（設計メモ：ダーティ制御）
		//   すぐ回す … 描き直しが溜まっている・入力で起こされた・毎フレーム要るDLLがいる
		//   時刻まで … DLLの申請（GIFのコマ・点滅等）、状態表示の集計
		//   一定間隔 … 退避中も動き続けるDLL（描かないので垂直同期で抑えられない）
		//   それ以外 … 入力かメッセージが来るまで眠る
		//----------------------------------------------------
		g_nowMs = NowMs();
		UpdateSleep();
		const bool paused = g_surfaces.IsPaused();
		// 全体の常時描画（検証用）。プラグインごとの常時描画は設定画面で、PluginManager が扱う
		const bool forceContinuous = g_forceContinuous;
		long long nextAt = g_pluginManager.NextWakeAt(paused);

		// 描画の上限：モニターの書き換え何回につき1回描くか。4回以下なら Present の
		// 同期の間隔だけで均等になる。それ以上の時だけ、次に描いてよい時刻で抑える
		const int divisor = RenderDivisor(g_refreshHz, g_hostSettings.renderLimit);
		g_overlayOut->SetSyncInterval(RenderSyncInterval(divisor));
		g_desktopOut->SetSyncInterval(RenderSyncInterval(divisor));
		if (g_fullOut) g_fullOut->SetSyncInterval(RenderSyncInterval(divisor));
		const long long gateAt = RenderGateAt(g_lastPresentMs, g_refreshHz, divisor);
		// デスクトップ層は、全体が隠れている間は描かない（見えない物は止める）
		const bool desktopVisible = !DesktopWatch::Covered();
		const bool frameWanted = g_needsRedraw || (g_desktopNeedsRedraw && desktopVisible)
			|| (g_fullNeedsRedraw && g_fullShown)
			|| g_surfaces.HasAnimation()   // 基盤の画像アニメ（今は使っていない。あれば毎フレーム）
			|| (g_desktopSurfaces.HasAnimation() && desktopVisible)
			|| g_pluginManager.NeedsEveryFrame(paused, forceContinuous);
		// 入力で起こされた時はすぐ回す（更新はすぐ、描くのは枠が来てから）
		bool runNow = g_wakeFrame;
		// 描きたいのに次の絵を渡す権利が無い時は、待機オブジェクトで起きる（空回りしない）
		// 出力はウィンドウごと（オーバーレイ・デスクトップ層）に権利を持つ
		const bool waitingSlot = (g_wantFrameSlot && !g_frameSlot && g_overlayOut->FrameWaitHandle())
			|| (g_desktopWantSlot && !g_desktopFrameSlot && g_desktopOut->FrameWaitHandle())
			|| (g_fullWantSlot && !g_fullFrameSlot && g_fullOut && g_fullOut->FrameWaitHandle());
		if (frameWanted) {
			if (gateAt != WakeTimer::kNone && gateAt > g_nowMs) {
				if (nextAt == WakeTimer::kNone || gateAt < nextAt) nextAt = gateAt;
			}
			else if (!waitingSlot) runNow = true;
		}
		long long wait = 0;
		if (g_sleeping) {
			// 眠っている間：入力・ロック解除・画面の点灯か、keepUpdating のDLLが頼んだ時刻まで眠る。
			// ただし眠る直前の1回の描画がまだなら、待たずにそれを済ませる
			//（毎フレーム回っていた時は、ここで眠りに入るので、描かずに眠ってしまう）
			wait = (g_drawSleepFrame && !waitingSlot) ? 0 : ComputeWaitMs(g_nowMs, false, false, nextAt);
		}
		else {
			if (g_statusPanel.IsVisible()) {
				const long long statusAt = statStart + 1000;
				if (nextAt == WakeTimer::kNone || statusAt < nextAt) nextAt = statusAt;
			}
			// 通知が消える時刻
			const long long notifyAt = g_notify.NextExpireAt();
			if (notifyAt >= 0 && (nextAt == WakeTimer::kNone || notifyAt < nextAt)) nextAt = notifyAt;
			// 放置の時間に達する時刻にだけ起きて確かめる（見張り続けない）
			const long long idleAt = IdleCheckAt(g_lastInputMs, g_hostSettings.sleepSeconds);
			if (idleAt != WakeTimer::kNone && (nextAt == WakeTimer::kNone || idleAt < nextAt)) nextAt = idleAt;
			wait = ComputeWaitMs(g_nowMs, runNow, g_pluginManager.NeedsPacedUpdate(paused), nextAt);
		}

		// 待つもの：メッセージ（入力）・高精度タイマー・次の絵を渡せる印（描きたいのに
		// 権利が無い時だけ）。どれか1つで起きる。Present の中では待たない
		//（同じスレッドの低レベルフックを止めて、OS全体の入力を遅らせないため）
		HANDLE handles[5];
		DWORD  count = 0;
		DWORD  frameIndex = (DWORD)-1;
		bool   timerSet = false;
		if (wait > 0 && g_waitTimer) {
			LARGE_INTEGER due;
			due.QuadPart = -(LONGLONG)wait * 10000;   // 100ns単位・負＝今からの相対時間
			SetWaitableTimer(g_waitTimer, &due, 0, nullptr, nullptr, FALSE);
			handles[count++] = g_waitTimer;
			timerSet = true;
		}
		HANDLE frameHandle = g_overlayOut->FrameWaitHandle();
		if (g_wantFrameSlot && !g_frameSlot && frameHandle && (!g_sleeping || g_drawSleepFrame)) {
			frameIndex = count;
			handles[count++] = frameHandle;
		}
		DWORD  desktopIndex = (DWORD)-1;
		HANDLE desktopHandle = g_desktopOut->FrameWaitHandle();
		if (g_desktopWantSlot && !g_desktopFrameSlot && desktopHandle && !g_sleeping) {
			desktopIndex = count;
			handles[count++] = desktopHandle;
		}
		DWORD  fullIndex = (DWORD)-1;
		HANDLE fullHandle = g_fullOut ? g_fullOut->FrameWaitHandle() : nullptr;
		if (g_fullWantSlot && !g_fullFrameSlot && fullHandle && !g_sleeping) {
			fullIndex = count;
			handles[count++] = fullHandle;
		}
		if (g_assetEvent) handles[count++] = g_assetEvent;   // 画像を読み終えたら起きる
		const DWORD timeout = timerSet ? INFINITE : (wait < 0 ? INFINITE : (DWORD)wait);
		// 入力などが来るまで待つ周回か（待つ間はメインループが止まるので、監視に数えさせない）
		const bool idleWait = wait != 0 && frameIndex == (DWORD)-1 && desktopIndex == (DWORD)-1 && fullIndex == (DWORD)-1;
		if (idleWait) PauseWatchdog();
		const DWORD r = MsgWaitForMultipleObjectsEx(count, count ? handles : nullptr, timeout,
			QS_ALLINPUT, MWMO_INPUTAVAILABLE);
		if (timerSet) CancelWaitableTimer(g_waitTimer);
		if (frameIndex != (DWORD)-1 && r == WAIT_OBJECT_0 + frameIndex) g_frameSlot = true;   // 権利を受け取った
		if (desktopIndex != (DWORD)-1 && r == WAIT_OBJECT_0 + desktopIndex) g_desktopFrameSlot = true;
		if (fullIndex != (DWORD)-1 && r == WAIT_OBJECT_0 + fullIndex) g_fullFrameSlot = true;
		// 待っていたのに、入力のメッセージで起きた周回か（予定の時刻・毎フレームで回った周回は含めない）
		const bool wokeByMessage = (wait != 0) && (r == WAIT_OBJECT_0 + count);
		if (idleWait) ResumeWatchdog();

		// メッセージを捌く。フックもここで呼ばれ、起こす相手が決まる
		MSG msg;
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
			if (msg.message == WM_QUIT) { running = false; break; }
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		if (!running) break;

		// デスクトップ層の見え方が変わった（Win+D で持ち上がった・戻った、全体が隠れた・現れた）。
		// オーバーレイは代わりに描く物が変わり、下のウィンドウは描くかどうかが変わる
		if (DesktopWatch::TakeChanged()) { g_needsRedraw = true; g_desktopNeedsRedraw = true; }
		if (DesktopWatch::TakeHidden() && g_overlayVisible) SetTimer(g_hWnd, kTimerRestoreDesktop, 150, nullptr);

		// 前フレームからの経過（基盤の分）。DLLには各自の前回からの経過を渡す
		g_nowMs = NowMs();
		UpdateSleep();   // 待っている間の入力・ロック解除で起きる
		const double deltaMs = (double)(g_nowMs - prevMs);
		prevMs = g_nowMs;
		g_wakeFrame = false;
		// この周回は入力で起きたものか（フックが入力を見て、メッセージで起きた）
		const bool inputLoop = wokeByMessage && g_inputSeen;
		g_inputSeen = false;
		if (!inputLoop) ++statLoops;

		// 基盤の画像アニメを進める。アニメがあれば描画も回す
		bool animating = g_surfaces.AdvanceAnimations(deltaMs);
		if (g_fullSurfaces.AdvanceAnimations(deltaMs)) g_fullNeedsRedraw = true;
		if (g_desktopSurfaces.AdvanceAnimations(deltaMs)) {
			g_desktopNeedsRedraw = true;
			if (OverlayNeedsDesktopRedraw()) g_needsRedraw = true;   // オーバーレイが代わりに描いている
		}

		// 別の作業で読み終えた画像をGPUへ渡し、頼んだDLLを起こす（この周回の更新で受け取れる）。
		// 決まった時間で区切り、残りは印を立て直して次の周回へ回す
		{
			std::vector<int> finished;
			const long long until = NowMs() + kAssetPumpBudgetMs;
			while (g_assets.PumpAsync(finished, 1) > 0 && NowMs() < until) {}
			if (!finished.empty()) g_pluginManager.OnImagesFinished(finished);
			if (g_assets.HasAsyncResults() && g_assetEvent) SetEvent(g_assetEvent);
		}

		// プラグインの更新。誰を回し、描き直しが要るかは段階と状態で決まる
		const PluginManager::FrameResult fr =
			g_pluginManager.UpdateAll(g_nowMs, paused, forceContinuous);
		if (fr.updated > 0) ++statUpdates;
		if (fr.redraw) g_needsRedraw = true;
		if (fr.redrawFull) g_fullNeedsRedraw = true;
		if (fr.redrawDesktop) {   // そのDLLがデスクトップ層にいる時だけ
			g_desktopNeedsRedraw = true;
			if (OverlayNeedsDesktopRedraw()) g_needsRedraw = true;
		}

		// フックが積んだホットキーをここで実行する（入力経路に重い処理を置かない）
		for (const HotkeyFired& f : g_hotkeys.TakeFired()) {
			// ホットキーが来たら文字入力は終える（DLLの外で起きたこと）
			if (g_textInput.IsAnyActive()) g_textInput.Cancel();
			if (f.owner == MEMESTICKER_HOST_PLUGINID) RunHotkey(f.id);
			else g_pluginManager.DispatchHotkey(f.owner, f.id.c_str(), f.deliverOnStart);
		}
		
		// 自分から停止を申し出たプラグインをここで片付ける
		g_pluginManager.ProcessPendingStops();
		// 起動演出が終わったら、元に戻す（待っていたランチャーを出し、キー入力を前の物へ返す）。
		// 先にホットキー・トレイでランチャーが出されていたら、もう待たない（使う人の操作が優先）
		if (g_introHoldId) {
			if (g_introHoldLauncher && g_launcher.IsVisible()) g_introHoldLauncher = false;
			if (!g_pluginManager.IsRunning(g_introHoldId) || g_nowMs >= g_introHoldUntilMs) {
				if (g_introHoldLauncher) g_launcher.SetVisible(true);
				// 演出の間に別の物を触っていたら、その物のままにする
				const int f = g_surfaces.FocusedPluginId();
				if ((f == g_introHoldId || f == MEMESTICKER_NO_FOCUS) &&
					g_introPrevFocus >= MEMESTICKER_FIRST_DLL_ID && g_pluginManager.IsRunning(g_introPrevFocus))
					g_surfaces.SetFocus(g_introPrevFocus);
				g_needsRedraw = true;
				g_introHoldId = 0;
				g_introHoldLauncher = false;
			}
		}
		ValidateTextInput();

		// 基盤の画面は、変わった時だけ描き直しを頼む
		if (g_launcher.Update()) g_needsRedraw = true;
		if (g_hotkeyPanel.Update()) g_needsRedraw = true;
		if (g_settingsPanel.Update()) g_needsRedraw = true;
		if (g_updatePanel.Update()) g_needsRedraw = true;
		// 状態表示に、フォーカス中のプラグインを渡す（状態表示は台帳を知らない）
		{
			const int fid = g_surfaces.FocusedPluginId();
			g_statusPanel.SetFocus(fid, fid >= MEMESTICKER_FIRST_DLL_ID ? g_pluginManager.DisplayNameOf(fid) : std::string());
		}
		if (g_statusPanel.Update()) g_needsRedraw = true;
		if (g_notify.Update(g_nowMs)) g_needsRedraw = true;
		g_wheelNotches = 0;   // このフレームで使い切る
		g_hostInput.Update(deltaMs);

		if (animating || forceContinuous) g_needsRedraw = true;
		if (forceContinuous) g_desktopNeedsRedraw = true;
		// 台帳の中身が変わっていれば、その層を描き直す
		if (LedgerChanged(g_surfaces, g_seenRevSurfaces)) g_needsRedraw = true;
		if (LedgerChanged(g_systemSurfaces, g_seenRevSystem)) g_needsRedraw = true;
		if (LedgerChanged(g_desktopSurfaces, g_seenRevDesktop)) {
			g_desktopNeedsRedraw = true;
			if (OverlayNeedsDesktopRedraw()) g_needsRedraw = true;
		}
		if (LedgerChanged(g_fullSurfaces, g_seenRevFull)) g_fullNeedsRedraw = true;
		if (forceContinuous) g_fullNeedsRedraw = true;

		// 疑似フルスクリーンのウィンドウは、見せる物がある間だけ出す（Alt+Tab に載るのもその間だけ）
		{
			bool anyFull = false;
			for (const Surface& s : g_fullSurfaces.Surfaces()) if (s.visible) { anyFull = true; break; }
			ShowFullWindow(anyFull && g_overlayVisible && g_fullOut != nullptr);
		}

		// 眠っている間は描かない（描き直しは起きた時にまとめて1回）。
		// ただし眠る直前に1回だけ描き、状態表示に「スリープ中」を出す。
		// 描画の上限で、次に描いてよい時刻より前なら描かずに溜めておく（枠が来たら1回描く）
		const bool gateOpen = (gateAt == WakeTimer::kNone || g_nowMs >= gateAt);
		const bool wantDraw = (g_needsRedraw && !g_sleeping && gateOpen) || g_drawSleepFrame;
		// 次の絵を渡す権利が無ければ、描かずに溜めておく（次の待ちで権利を待つ）
		if (wantDraw && !g_frameSlot) g_frameSlot = g_overlayOut->TryAcquireFrame();
		g_wantFrameSlot = wantDraw && !g_frameSlot;
		if (wantDraw && g_frameSlot) {
			g_frameSlot = false;
			g_needsRedraw = false;
			g_drawSleepFrame = false;
			g_renderer.BeginFrame(*g_overlayOut);
			// デスクトップ層の物を、代わりに描く範囲だけここで描く（一番奥）。
			//   Win+D の間 … デスクトップより手前のウィンドウ（後から開いたアプリ）の範囲を避けた全体
			//   ふだん     … タスクバーの上（下のウィンドウはタスクバーの裏で、Win キー等で負ける）
			g_overlayDrewDesktop = OverlayDrawsDesktop();
			if (g_overlayDrewDesktop) {
				for (const RECT& piece : DesktopWatch::Pieces()) {
					g_renderer.SetClip(&piece);
					g_renderManager.Draw(g_desktopSurfaces, g_renderer, &g_font, &g_fonts);
				}
				g_renderer.SetClip(nullptr);
			}
			g_renderManager.Draw(g_surfaces, g_renderer, &g_font, &g_fonts);   // 台帳の状態を読み取り描画（画像・文字含む）
			g_renderManager.Draw(g_systemSurfaces, g_renderer, &g_font, &g_fonts);   // 層4は後から描く（いちばん手前）
			g_renderer.EndFrame();         // Present（同期の間隔は描画の上限で決まる）
			g_lastPresentMs = NowMs();     // 書き換えの直後。次に描いてよい時刻の基準
			++statDraws;
		}

		// デスクトップ層。描き直しの印と次の絵を渡す権利は、オーバーレイとは別に持つ
		//（オーバーレイだけが変わったフレームでは、デスクトップ層は描かない）
		const bool wantDesktop = g_desktopNeedsRedraw && !g_sleeping && gateOpen && !DesktopWatch::Covered();
		if (wantDesktop && !g_desktopFrameSlot) g_desktopFrameSlot = g_desktopOut->TryAcquireFrame();
		g_desktopWantSlot = wantDesktop && !g_desktopFrameSlot;
		if (wantDesktop && g_desktopFrameSlot) {
			g_desktopFrameSlot = false;
			g_desktopNeedsRedraw = false;
			g_renderer.BeginFrame(*g_desktopOut);
			g_renderManager.Draw(g_desktopSurfaces, g_renderer, &g_font, &g_fonts);
			g_renderer.EndFrame();
			g_lastPresentMs = NowMs();
			++statDraws;
		}

		// 疑似フルスクリーン層。不透明な黒でクリアしてから描く（透明な所が残ると、奥のアプリが透けて見える）
		const bool wantFull = g_fullShown && g_fullNeedsRedraw && !g_sleeping && gateOpen;
		if (wantFull && !g_fullFrameSlot) g_fullFrameSlot = g_fullOut->TryAcquireFrame();
		g_fullWantSlot = wantFull && !g_fullFrameSlot;
		if (wantFull && g_fullFrameSlot) {
			g_fullFrameSlot = false;
			g_fullNeedsRedraw = false;
			static const float kOpaqueBlack[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
			g_renderer.BeginFrame(*g_fullOut, kOpaqueBlack);
			g_renderManager.Draw(g_fullSurfaces, g_renderer, &g_font, &g_fonts);
			g_renderer.EndFrame();
			g_lastPresentMs = NowMs();
			++statDraws;
		}

		// 状態表示の数値。1秒ごとに毎秒の回数へ直して渡す（眠っていた分も割る）
		if (g_statWindowReset) {
			g_statWindowReset = false;
			statStart = g_nowMs;
			statLoops = statUpdates = statDraws = 0;
			g_inputEvents = 0;
			statFocusId = g_surfaces.FocusedPluginId();
			statFocusUpd = g_pluginManager.UpdateCountOf(statFocusId);
			statFocusDraw = g_pluginManager.RedrawCountOf(statFocusId);
		}
		if (!g_sleeping && g_nowMs - statStart >= 1000) {
			const long long span = g_nowMs - statStart;
			StatusStats st;
			st.inputEvents = (int)((long long)g_inputEvents * 1000 / span);
			st.loops   = (int)(statLoops * 1000 / span);
			st.updates = (int)(statUpdates * 1000 / span);
			st.draws   = (int)(statDraws * 1000 / span);
			// フォーカス中のプラグインの回数。集計の途中でフォーカスが変わったら、
			// その回は出さずに次の1秒から数える（別のプラグインの回数が混ざらないように）
			const int focusId = g_surfaces.FocusedPluginId();
			const long long focusUpd = g_pluginManager.UpdateCountOf(focusId);
			const long long focusDraw = g_pluginManager.RedrawCountOf(focusId);
			if (focusId == statFocusId && focusUpd >= 0 && statFocusUpd >= 0) {
				st.focusUpdates = (int)((focusUpd - statFocusUpd) * 1000 / span);
				st.focusDraws = (int)((focusDraw - statFocusDraw) * 1000 / span);
			}
			for (const PluginManager::AwakeEntry& a : g_pluginManager.AwakeList(paused, forceContinuous))
				st.awake.push_back({ a.name, a.why });
			st.continuousMode = forceContinuous;
			st.sleep = HostSettings::SleepLabel(g_hostSettings.sleepSeconds);
			g_statusPanel.SetStats(st);
			// 描画の上限（実際の描画FPSと、設定した上限）
			char limitBuf[96];
			const double fps = RenderFps(g_refreshHz, g_hostSettings.renderLimit);
			if (g_hostSettings.renderLimit > 0)
				sprintf_s(limitBuf, "描画 %.4gfps（上限%d・モニター%dHz）", fps, g_hostSettings.renderLimit, g_refreshHz);
			else
				sprintf_s(limitBuf, "描画 %.4gfps（モニターに合わせる）", fps);
			g_statusPanel.SetLimit(limitBuf);
			statStart = g_nowMs;
			statLoops = statUpdates = statDraws = 0;
			g_inputEvents = 0;
			statFocusId = g_surfaces.FocusedPluginId();
			statFocusUpd = g_pluginManager.UpdateCountOf(statFocusId);
			statFocusDraw = g_pluginManager.RedrawCountOf(statFocusId);
		}
	}


	//終了処理として分ける。
	// 監視を止めてから片付ける
	g_tray.Destroy();
	StopWatchdog();
	if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);   // フックを確実に解除
	if (g_keyHook)   UnhookWindowsHookEx(g_keyHook);
	DesktopWatch::Stop();
	UnregisterSleepNotify(g_hWnd);
	if (g_waitTimer) CloseHandle(g_waitTimer);
	g_pads.Stop();
	g_assets.StopAsync();   // 作業スレッドを止めてから、起こす印を閉じる
	if (g_assetEvent) CloseHandle(g_assetEvent);
	g_assetEvent = nullptr;
	g_pluginManager.UnloadAll();
	g_fonts.Uninit();
	g_font.Uninit();
	g_audio.Uninit();
	g_renderer.Uninit();
	if (g_hDesktopWnd) DestroyWindow(g_hDesktopWnd);
	if (g_hFullWnd) DestroyWindow(g_hFullWnd);
	if (g_fullIcon) DestroyIcon(g_fullIcon);
	UnregisterClassW(kClassName, hInstance);
	UnregisterClassW(kDesktopClassName, hInstance);
	UnregisterClassW(kFullClassName, hInstance);
	return 0;
}
