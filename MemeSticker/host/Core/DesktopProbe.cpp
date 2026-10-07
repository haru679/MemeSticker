#include "DesktopProbe.h"
#include <cstdio>
#include <cstdarg>
#include <vector>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

// ============================================================
//  Win+D 対策の検証（保管用）。本番のビルドからは外し、検証の証拠として残す。
//  結果と方式は「設計メモ_デスクトップ層.md」。
//  kFollow = false で 6回目の方式（採用した方式：持ち上がっている間は代役が描く）、
//  true で 7回目（戻しに行くと見えなくなる＝採らなかった方式）を再現できる。
//
//  （以下、7回目を作った時の説明）
//
//  分かったこと（6回目まで）：
//    ・Win+D はデスクトップ（WorkerW）を普通のウィンドウの一番上へ持ち上げて全部を覆う。
//      一番下の検証ウィンドウはその裏になる。
//    ・押された時に常に手前だったウィンドウは残る → 常に手前の「代役」が描けば守れる。
//    ・きっかけは OS の通知（並び替え／前面変化）で足りる。取りこぼしは無かった。
//
//  7回目：代役は「つなぎ」だけにして、検証ウィンドウ自身を戻す
//    ・持ち上がったのを見つけたら、まず代役が描く（Win+D の瞬間を守る）。
//    ・少し待ってから、検証ウィンドウを「デスクトップのすぐ上」へ動かし、代役は描くのをやめる。
//      ここで四角（白縁なし）が見え続ければ成功。消えたら、その状態では戻せない。
//    ・デスクトップが一番下に戻ったら、検証ウィンドウも一番下へ戻す。
//
//  見つけ方を変えた：
//    検証ウィンドウを動かすので、それを目印にできない。代わりに
//    「デスクトップより奥に、普通のアプリのウィンドウがあるか」で持ち上がりを判断する。
// ============================================================

namespace
{
	const bool kFollow = false;         // true にすると 7回目（検証ウィンドウを戻しに行く → 見えなくなる）
	const UINT kFollowDelayMs = 300;    // 持ち上がってから、戻しに行くまでの待ち
	const UINT kPollMs = 1000;          // 保険の定期確認（6回目で取りこぼしが無かったので緩めた）

	const wchar_t* kClassName = L"MemeStickerDesktopProbe";
	const wchar_t* kStandInClass = L"MemeStickerDesktopProbeStandIn";
	const COLORREF kKeyColor = RGB(255, 0, 255);   // この色の所は透明（クリックも下へ抜ける）
	const UINT_PTR kTimerPoll = 1, kTimerRestore = 2, kTimerStats = 3, kTimerFollow = 4;

	enum class DeskState { Normal, Raised, Partial };   // 通常／全面を覆っている／一部のアプリが上にある

	struct Scan
	{
		DeskState         state = DeskState::Normal;
		HWND              desktop = nullptr;   // 一番手前にあるデスクトップのウィンドウ
		std::vector<RECT> above;               // デスクトップより手前にあるアプリの範囲
	};

	HWND           g_wnd = nullptr;        // 検証ウィンドウ（本番のデスクトップ層）
	HWND           g_standIn = nullptr;    // 常に手前の代役（本番ではオーバーレイが代わりに描く）
	HWINEVENTHOOK  g_fgHook = nullptr;
	HWINEVENTHOOK  g_selfHook = nullptr;
	HWINEVENTHOOK  g_reorderHook = nullptr;
	HWINEVENTHOOK  g_moveHook = nullptr;
	ULONGLONG      g_t0 = 0;
	ULONGLONG      g_lastFg = 0;
	int            g_checks = 0;           // 調べた回数（負荷の目安）
	DeskState      g_state = DeskState::Normal;
	bool           g_followed = false;     // 検証ウィンドウをデスクトップのすぐ上へ動かしている
	bool           g_placing = false;      // 自分で並びを動かしている最中
	bool           g_standInOn = false;    // 代役が描いている
	std::vector<RECT> g_cut;              // 代役から切り抜いている範囲
	int            g_clicks[3] = {};

	RECT BoxRect(int i)
	{
		const int x = 80, y = 200 + i * 190;
		return RECT{ x, y, x + 260, y + 160 };
	}

	void Logf(const wchar_t* fmt, ...)
	{
		wchar_t body[480];
		va_list ap;
		va_start(ap, fmt);
		vswprintf_s(body, fmt, ap);
		va_end(ap);
		wchar_t buf[512];
		swprintf_s(buf, L"[DesktopProbe %6llu] %s\n", GetTickCount64() - g_t0, body);
		OutputDebugStringW(buf);
	}

	const wchar_t* StateName(DeskState s)
	{
		switch (s) {
		case DeskState::Raised:  return L"全面";
		case DeskState::Partial: return L"一部";
		default:                 return L"通常";
		}
	}

	// エクスプローラーのデスクトップ（壁紙・アイコンの WorkerW／Progman）か
	bool IsShellDesktop(HWND h, DWORD shellTid)
	{
		if (GetWindowThreadProcessId(h, nullptr) != shellTid) return false;
		wchar_t cls[16] = {};
		GetClassNameW(h, cls, 16);
		return wcscmp(cls, L"WorkerW") == 0 || wcscmp(cls, L"Progman") == 0;
	}

	bool IsCloaked(HWND h)
	{
		DWORD c = 0;
		return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &c, sizeof(c))) && c != 0;
	}

	RECT VisibleRect(HWND h)
	{
		RECT r{};
		if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(h, &r);
		return r;
	}

	// Z順を上からたどる。デスクトップより奥に普通のアプリがあれば「持ち上がっている」
	Scan Inspect()
	{
		Scan sc;
		const DWORD shellTid = GetWindowThreadProcessId(GetShellWindow(), nullptr);
		const DWORD selfPid = GetCurrentProcessId();
		bool appBelow = false;

		for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
			if (!IsWindowVisible(h) || IsIconic(h)) continue;
			if (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) continue;
			if (IsShellDesktop(h, shellTid)) { if (!sc.desktop) sc.desktop = h; continue; }
			DWORD pid = 0;
			GetWindowThreadProcessId(h, &pid);
			if (pid == selfPid || IsCloaked(h)) continue;
			const RECT r = VisibleRect(h);
			if (r.right <= r.left || r.bottom <= r.top) continue;
			if (!sc.desktop) sc.above.push_back(r);
			else { appBelow = true; break; }
		}
		if (sc.desktop && appBelow) sc.state = sc.above.empty() ? DeskState::Raised : DeskState::Partial;
		return sc;
	}

	bool SameRects(const std::vector<RECT>& a, const std::vector<RECT>& b)
	{
		if (a.size() != b.size()) return false;
		for (size_t i = 0; i < a.size(); ++i) if (!EqualRect(&a[i], &b[i])) return false;
		return true;
	}

	// 代役から、上にあるアプリの範囲を切り抜く（無ければ切り抜きを外す）
	void ApplyCut(const std::vector<RECT>& cut)
	{
		if (cut.empty()) { SetWindowRgn(g_standIn, nullptr, TRUE); return; }
		RECT all;
		GetClientRect(g_standIn, &all);
		HRGN rgn = CreateRectRgnIndirect(&all);
		for (const RECT& r : cut) {
			HRGN hole = CreateRectRgnIndirect(&r);
			CombineRgn(rgn, rgn, hole, RGN_DIFF);
			DeleteObject(hole);
		}
		SetWindowRgn(g_standIn, rgn, TRUE);   // rgn はウィンドウが持つので消さない
	}

	void SetStandIn(bool on)
	{
		if (on == g_standInOn) return;
		g_standInOn = on;
		InvalidateRect(g_standIn, nullptr, TRUE);
		UpdateWindow(g_standIn);
	}

	void PlaceWnd(HWND insertAfter)
	{
		g_placing = true;
		SetWindowPos(g_wnd, insertAfter, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
		g_placing = false;
	}

	// 検証ウィンドウを、デスクトップのすぐ上へ（常に手前にはしない）
	void FollowDesktop(HWND desktop)
	{
		HWND prev = GetWindow(desktop, GW_HWNDPREV);
		while (prev && prev != g_wnd && !IsWindowVisible(prev)) prev = GetWindow(prev, GW_HWNDPREV);
		if (prev == g_wnd) return;   // もう、すぐ上にいる
		const bool top = !prev || (GetWindowLongPtrW(prev, GWL_EXSTYLE) & WS_EX_TOPMOST);
		PlaceWnd(top ? HWND_TOP : prev);   // prev の奥＝デスクトップの手前
	}

	void CALLBACK OnMove(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);

	// 代役が「一部」を描いている間だけ、ウィンドウの移動を見張る（切り抜きを追従）
	void WatchMoves(bool on)
	{
		if (on && !g_moveHook) {
			g_moveHook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
				OnMove, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
		}
		else if (!on && g_moveHook) {
			UnhookWinEvent(g_moveHook);
			g_moveHook = nullptr;
		}
	}

	void Check(const wchar_t* why)
	{
		if (!g_wnd || !g_standIn || g_placing) return;
		++g_checks;
		const Scan sc = Inspect();
		const DeskState s = sc.state;

		if (s != g_state) {
			Logf(L"状態 %s → %s（%s・前面が変わってから %llums・上のアプリ %zu 個）",
				StateName(g_state), StateName(s), why, GetTickCount64() - g_lastFg,
				s == DeskState::Partial ? sc.above.size() : (size_t)0);
			const bool wasUp = g_state != DeskState::Normal;
			g_state = s;
			if (s == DeskState::Normal) {
				// デスクトップが一番下に戻った → 検証ウィンドウも一番下へ。代役はおしまい
				KillTimer(g_wnd, kTimerFollow);
				if (g_followed) { g_followed = false; PlaceWnd(HWND_BOTTOM); Logf(L"  → 検証 を一番下へ戻した"); }
				SetStandIn(false);
			}
			else if (!wasUp) {
				// 持ち上がった瞬間：まず代役で守り、少し待ってから検証ウィンドウを戻しに行く
				SetStandIn(true);
				if (kFollow) SetTimer(g_wnd, kTimerFollow, kFollowDelayMs, nullptr);
			}
		}

		// 戻した後も、デスクトップの位置が変わったら付いていく
		if (g_followed && s != DeskState::Normal && sc.desktop) FollowDesktop(sc.desktop);

		const bool cutting = g_standInOn && s == DeskState::Partial;
		const std::vector<RECT> cut = cutting ? sc.above : std::vector<RECT>{};
		WatchMoves(cutting);
		if (!SameRects(cut, g_cut)) {
			g_cut = cut;
			ApplyCut(g_cut);
		}
	}

	void DoFollow()
	{
		const Scan sc = Inspect();
		if (sc.state == DeskState::Normal || !sc.desktop) return;
		g_followed = true;
		FollowDesktop(sc.desktop);
		SetStandIn(false);
		Logf(L"  → 検証 をデスクトップのすぐ上へ動かし、代役をやめた（%s）", StateName(sc.state));
		Check(L"戻した直後");
	}

	void CALLBACK OnReorder(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
	{
		Check(L"並び替え通知");
	}

	void CALLBACK OnMove(HWINEVENTHOOK, DWORD, HWND, LONG idObject, LONG idChild, DWORD, DWORD)
	{
		if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;   // カーソルの移動などは無視
		Check(L"位置変化");
	}

	void CALLBACK OnForeground(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG, DWORD, DWORD)
	{
		if (idObject != OBJID_WINDOW) return;
		g_lastFg = GetTickCount64();
		wchar_t cls[64] = {};
		GetClassNameW(hwnd, cls, 64);
		Logf(L"--- 前面が変わった（%s）", cls);
		Check(L"前面変化");
	}

	// 検証ウィンドウが隠された時（他にウィンドウが無い時の Win+D）は、少し後に出し直す
	void CALLBACK OnSelf(HWINEVENTHOOK, DWORD ev, HWND hwnd, LONG idObject, LONG, DWORD, DWORD)
	{
		if (idObject != OBJID_WINDOW || hwnd != g_wnd) return;
		if (ev == EVENT_OBJECT_HIDE) {
			Logf(L"  ★ 検証 が隠された → 150ms 後に出し直す");
			SetTimer(g_wnd, kTimerRestore, 150, nullptr);
		}
	}

	void PaintBoxes(HDC dc, HWND h, bool on, bool standIn)
	{
		RECT all;
		GetClientRect(h, &all);
		HBRUSH key = CreateSolidBrush(kKeyColor);
		FillRect(dc, &all, key);
		DeleteObject(key);
		if (!on) return;

		static const COLORREF base[3] = { RGB(60, 160, 90), RGB(60, 110, 200), RGB(220, 140, 50) };
		HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
		for (int i = 0; i < 3; ++i) {
			const int k = (g_clicks[i] % 2) ? 60 : 0;
			auto up = [k](int v) { return (BYTE)(v + k > 255 ? 255 : v + k); };   // min マクロに頼らない
			const COLORREF c = RGB(up(GetRValue(base[i])), up(GetGValue(base[i])), up(GetBValue(base[i])));
			RECT r = BoxRect(i);
			if (standIn) { FillRect(dc, &r, white); InflateRect(&r, -6, -6); }   // 代役は白い縁で見分ける
			HBRUSH b = CreateSolidBrush(c);
			FillRect(dc, &r, b);
			DeleteObject(b);
			SetBkMode(dc, TRANSPARENT);
			SetTextColor(dc, RGB(255, 255, 255));
			wchar_t label[32];
			swprintf_s(label, standIn ? L"代役 %d" : L"検証 %d", i + 1);
			DrawTextW(dc, label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
		}
		DeleteObject(white);
	}

	LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
	{
		switch (msg) {
		case WM_MOUSEACTIVATE:
			return MA_NOACTIVATE;

		case WM_WINDOWPOSCHANGING: {
			// ふだんは一番下に固定。自分で動かす時と、デスクトップに付いている間は任せる
			WINDOWPOS* wp2 = (WINDOWPOS*)lp;
			if (!g_placing && !g_followed && !(wp2->flags & SWP_NOZORDER)) wp2->hwndInsertAfter = HWND_BOTTOM;
			return 0;
		}

		case WM_TIMER:
			if (wp == kTimerPoll) { Check(L"定期（保険）"); return 0; }
			if (wp == kTimerFollow) { KillTimer(h, wp); DoFollow(); return 0; }
			if (wp == kTimerStats) {
				Logf(L"  [10秒集計] 調べた %d 回", g_checks);
				g_checks = 0;
				return 0;
			}
			if (wp == kTimerRestore) {
				KillTimer(h, wp);
				if (!IsWindowVisible(h)) { ShowWindow(h, SW_SHOWNOACTIVATE); Logf(L"  → 検証 を出し直した"); }
				return 0;
			}
			break;

		case WM_LBUTTONDOWN: {
			const POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
			for (int i = 0; i < 3; ++i) {
				const RECT r = BoxRect(i);
				if (PtInRect(&r, pt)) { ++g_clicks[i]; InvalidateRect(h, &r, TRUE); }
			}
			return 0;
		}

		case WM_PAINT: {
			PAINTSTRUCT ps;
			HDC dc = BeginPaint(h, &ps);
			PaintBoxes(dc, h, true, false);
			EndPaint(h, &ps);
			return 0;
		}
		}
		return DefWindowProcW(h, msg, wp, lp);
	}

	// 代役：常に手前・クリックは素通り。描くのは g_standInOn の間だけ
	LRESULT CALLBACK StandInProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
	{
		switch (msg) {
		case WM_MOUSEACTIVATE:
			return MA_NOACTIVATE;
		case WM_PAINT: {
			PAINTSTRUCT ps;
			HDC dc = BeginPaint(h, &ps);
			PaintBoxes(dc, h, g_standInOn, true);
			EndPaint(h, &ps);
			return 0;
		}
		}
		return DefWindowProcW(h, msg, wp, lp);
	}

	BOOL CALLBACK FindOverlayProc(HWND h, LPARAM lp)
	{
		HWND* found = (HWND*)lp;
		if (h != g_wnd && h != g_standIn && (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST)) { *found = h; return FALSE; }
		return TRUE;
	}
	HWND FindOverlay()
	{
		HWND found = nullptr;
		EnumThreadWindows(GetCurrentThreadId(), FindOverlayProc, (LPARAM)&found);
		return found;
	}
}

void DesktopProbe::Create(HINSTANCE hInst, int width, int height)
{
	g_t0 = GetTickCount64();   // 記録の時刻はここからの経過ms（差分だけに使う）
	g_lastFg = g_t0;

	WNDCLASSEXW wc = { sizeof(wc) };
	wc.hInstance = hInst;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.lpfnWndProc = WndProc;
	wc.lpszClassName = kClassName;
	RegisterClassExW(&wc);
	wc.lpfnWndProc = StandInProc;
	wc.lpszClassName = kStandInClass;
	RegisterClassExW(&wc);

	// 検証ウィンドウ（一番下）
	g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED, kClassName,
		L"MemeSticker Desktop Probe", WS_POPUP, 0, 0, width, height, nullptr, nullptr, hInst, nullptr);
	// 常に手前の代役（クリックは素通り）
	g_standIn = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST,
		kStandInClass, L"MemeSticker Desktop Probe StandIn", WS_POPUP, 0, 0, width, height, nullptr, nullptr, hInst, nullptr);
	if (!g_wnd || !g_standIn) { OutputDebugStringW(L"[DesktopProbe] ウィンドウを作れなかった\n"); return; }

	SetLayeredWindowAttributes(g_wnd, kKeyColor, 0, LWA_COLORKEY);
	SetLayeredWindowAttributes(g_standIn, kKeyColor, 0, LWA_COLORKEY);

	ShowWindow(g_wnd, SW_SHOWNOACTIVATE);
	SetWindowPos(g_wnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

	ShowWindow(g_standIn, SW_SHOWNOACTIVATE);
	if (HWND ov = FindOverlay())   // オーバーレイのすぐ下（ステッカーより奥）
		SetWindowPos(g_standIn, ov, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

	g_fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
		OnForeground, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
	g_selfHook = SetWinEventHook(EVENT_OBJECT_HIDE, EVENT_OBJECT_HIDE, nullptr,
		OnSelf, GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
	g_reorderHook = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, nullptr,
		OnReorder, 0, 0, WINEVENT_OUTOFCONTEXT);

	SetTimer(g_wnd, kTimerPoll, kPollMs, nullptr);
	SetTimer(g_wnd, kTimerStats, 10000, nullptr);
	Logf(L"作成した（代役はつなぎ・戻す=%d）", kFollow ? 1 : 0);
	Check(L"作成直後");
}

void DesktopProbe::Destroy()
{
	WatchMoves(false);
	if (g_reorderHook) { UnhookWinEvent(g_reorderHook); g_reorderHook = nullptr; }
	if (g_selfHook) { UnhookWinEvent(g_selfHook); g_selfHook = nullptr; }
	if (g_fgHook) { UnhookWinEvent(g_fgHook); g_fgHook = nullptr; }
	if (g_wnd) {
		KillTimer(g_wnd, kTimerPoll);
		KillTimer(g_wnd, kTimerStats);
		KillTimer(g_wnd, kTimerFollow);
		DestroyWindow(g_wnd);
		g_wnd = nullptr;
	}
	if (g_standIn) { DestroyWindow(g_standIn); g_standIn = nullptr; }
	UnregisterClassW(kClassName, GetModuleHandleW(nullptr));
	UnregisterClassW(kStandInClass, GetModuleHandleW(nullptr));
}
