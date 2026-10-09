#include "DesktopWatch.h"
#include "DesktopZ.h"
#include "RectMath.h"

namespace
{
	HWND           g_desktopWnd = nullptr;
	HWND           g_overlay = nullptr;
	UINT_PTR       g_recheckTimer = 0;
	bool           g_inRecheck = false;     // 見直しの中（もう一度は頼まない。見張り続けないため）
	ULONGLONG      g_raisedAt[8] = {};      // オーバーレイを戻した時刻（取り合いの見張り）
	int            g_raisedNext = 0;
	ULONGLONG      g_raisePausedUntil = 0;
	RECT           g_screen = {};
	HWINEVENTHOOK  g_reorderHook = nullptr;
	HWINEVENTHOOK  g_foregroundHook = nullptr;
	HWINEVENTHOOK  g_hideHook = nullptr;
	HWINEVENTHOOK  g_moveHook = nullptr;
	HWINEVENTHOOK  g_taskbarMoveHook = nullptr;   // タスクバーのスレッドの分だけ
	DWORD          g_taskbarThread = 0;

	bool              g_raised = false;
	bool              g_shellFront = false;   // タスクバー・スタート等が前面
	bool              g_covered = false;
	std::vector<RECT> g_pieces;
	bool              g_changed = false;
	bool              g_hidden = false;

	bool SameRects(const std::vector<RECT>& a, const std::vector<RECT>& b)
	{
		if (a.size() != b.size()) return false;
		for (size_t i = 0; i < a.size(); ++i) if (!EqualRect(&a[i], &b[i])) return false;
		return true;
	}

	void CALLBACK OnMove(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
	void CALLBACK OnTaskbarMove(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);

	// タスクバーの位置の変化を受ける（自動で隠す設定で出入りする）。
	// エクスプローラーが再起動するとスレッドが変わるので、変わったら付け直す
	void WatchTaskbar()
	{
		const HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
		DWORD pid = 0;
		const DWORD tid = tray ? GetWindowThreadProcessId(tray, &pid) : 0;
		if (tid == g_taskbarThread) return;
		if (g_taskbarMoveHook) { UnhookWinEvent(g_taskbarMoveHook); g_taskbarMoveHook = nullptr; }
		g_taskbarThread = tid;
		if (tid) g_taskbarMoveHook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE,
			nullptr, OnTaskbarMove, pid, tid, WINEVENT_OUTOFCONTEXT);
	}

	// 位置の変化を受けるのは、必要な間だけ（ウィンドウを動かすたびに大量に届くため）。
	//   ・持ち上がっていて、手前にウィンドウがある … 避ける範囲を追う
	//   ・全体が隠れている                         … 隠していたウィンドウが縮んだ・動いたのに気づく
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

	void Check();

	void CALLBACK OnRecheck(HWND, UINT, UINT_PTR, DWORD)
	{
		KillTimer(nullptr, g_recheckTimer);
		g_recheckTimer = 0;
		g_inRecheck = true;
		Check();
		g_inRecheck = false;
	}

	// タスクバーがオーバーレイより上に出ていたら、オーバーレイを最前面の先頭へ戻す。
	// 他のアプリと取り合いになったら（2秒に8回）、10秒やめる
	void KeepOverlayAboveTaskbar()
	{
		if (!g_overlay || !IsWindowVisible(g_overlay) || !DesktopZ::TaskbarAbove(g_overlay)) return;
		const ULONGLONG now = GetTickCount64();
		if (now < g_raisePausedUntil) return;
		const ULONGLONG oldest = g_raisedAt[g_raisedNext];
		if (oldest != 0 && now - oldest < 2000) {
			g_raisePausedUntil = now + 10000;
			OutputDebugStringW(L"[DesktopWatch] タスクバーとの取り合いになったので、しばらく戻さない\n");
			return;
		}
		g_raisedAt[g_raisedNext] = now;
		g_raisedNext = (g_raisedNext + 1) % 8;
		SetWindowPos(g_overlay, HWND_TOPMOST, 0, 0, 0, 0,
			SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
		OutputDebugStringW(L"[DesktopWatch] タスクバーがオーバーレイより上に来たので、オーバーレイを戻した\n");
	}

	void Check()
	{
		if (!g_desktopWnd) return;
		WatchTaskbar();
		const DesktopZ::Scan sc = DesktopZ::ScanAbove(g_desktopWnd);
		const bool shellFront = DesktopZ::IsShellForeground();
		if (shellFront != g_shellFront) {
			OutputDebugStringW(shellFront ? L"[DesktopWatch] タスクバーが前面（タスクバーの上を代わりに描く）\n"
			                              : L"[DesktopWatch] タスクバーが前面でなくなった\n");
			if (shellFront) {
				DesktopZ::LogScan(sc, L"タスクバーが前面");
				wchar_t line[128];
				swprintf_s(line, L"[DesktopWatch]   タスクバー %zu 本・オーバーレイより上=%d\n",
					DesktopZ::TaskbarRects().size(), (g_overlay && DesktopZ::TaskbarAbove(g_overlay)) ? 1 : 0);
				OutputDebugStringW(line);
			}
			g_shellFront = shellFront;
		}

		bool covered = false;
		std::vector<RECT> pieces;
		if (sc.raised) {
			// 持ち上がっている：画面から、デスクトップより手前のウィンドウを引いた残りに描く。
			// タスクバーは引かない（タスクバーの上もオーバーレイが描く）
			pieces = RectMath::Subtract(g_screen, sc.above);
		}
		else {
			// タスクバーが前に出ている間だけ、タスクバーの上をオーバーレイが描く。
			// タスクバーの重なり順はこの間に入れ替わるので、矩形は直接引く。
			// 手前の普通のウィンドウ（全画面のアプリ）には負ける。シェルの画面（スタート等）は引かない
			if (shellFront) {
				std::vector<RECT> holes;
				for (size_t i = 0; i < sc.above.size(); ++i) if (!sc.aboveShell[i]) holes.push_back(sc.above[i]);
				for (const RECT& t : DesktopZ::TaskbarRects()) {
					RECT r;
					if (!IntersectRect(&r, &t, &g_screen)) continue;
					for (const RECT& p : RectMath::Subtract(r, holes)) pieces.push_back(p);
				}
			}
			// 手前のウィンドウとタスクバーで画面が埋まっていれば、下のウィンドウは描いても見えない。
			// 画面のほとんどを覆うウィンドウがある時だけ引き算する（普段は計算しない）
			const long long half = RectMath::Area(g_screen) / 2;
			bool big = false;
			for (const RECT& r : sc.above) if (RectMath::Area(r) >= half) { big = true; break; }
			if (big) {
				std::vector<RECT> holes = sc.above;
				holes.insert(holes.end(), sc.taskbars.begin(), sc.taskbars.end());
				covered = RectMath::Subtract(g_screen, holes).empty();
			}
		}

		if (sc.raised != g_raised || covered != g_covered || !SameRects(pieces, g_pieces)) {
			if (sc.raised != g_raised || covered != g_covered) {
				wchar_t line[128];
				swprintf_s(line, L"[DesktopWatch] %s（手前のウィンドウ %zu 個）\n",
					sc.raised ? L"持ち上がっている" : (covered ? L"全体が隠れている" : L"通常"), sc.above.size());
				OutputDebugStringW(line);
				if (sc.raised) {
					DesktopZ::LogScan(sc, L"持ち上がった");
					swprintf_s(line, L"[DesktopWatch]   タスクバーがオーバーレイより上=%d\n",
						(g_overlay && DesktopZ::TaskbarAbove(g_overlay)) ? 1 : 0);
					OutputDebugStringW(line);
				}
			}
			g_raised = sc.raised;
			g_covered = covered;
			g_pieces.swap(pieces);
			g_changed = true;
		}
		WatchMoves((g_raised && !sc.above.empty()) || g_covered);

		// 代わりに描いている間は、オーバーレイがタスクバーに負けないようにする。
		// 通知のたびに、シェルが並べ替えを終えた後でもう一度だけ見る
		if (!g_pieces.empty()) {
			KeepOverlayAboveTaskbar();
			if (!g_inRecheck && !g_recheckTimer) g_recheckTimer = SetTimer(nullptr, 0, 150, OnRecheck);
		}
	}

	void CALLBACK OnReorder(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) { Check(); }

	void CALLBACK OnTaskbarMove(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG, DWORD, DWORD)
	{
		if (idObject != OBJID_WINDOW || !hwnd || !DesktopZ::IsTaskbar(hwnd)) return;
		Check();
	}
	void CALLBACK OnForeground(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) { Check(); }

	void CALLBACK OnMove(HWINEVENTHOOK, DWORD, HWND, LONG idObject, LONG idChild, DWORD, DWORD)
	{
		if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;   // カーソルの移動などは無視
		Check();
	}

	// 自分のプロセスのウィンドウが隠された。デスクトップ層のウィンドウなら控える
	//（他にウィンドウが無い時の Win+D。出し直すかは呼ぶ側が決める）
	void CALLBACK OnHide(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG, DWORD, DWORD)
	{
		if (idObject != OBJID_WINDOW || hwnd != g_desktopWnd) return;
		g_hidden = true;
	}
}

void DesktopWatch::Start(HWND desktopWnd, HWND overlay, const RECT& screen)
{
	g_desktopWnd = desktopWnd;
	g_overlay = overlay;
	g_screen = screen;
	// Z順の変化（自分のプロセスの分も受ける。Win+D の直後は前面が自分になることがあるため）
	g_reorderHook = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, nullptr,
		OnReorder, 0, 0, WINEVENT_OUTOFCONTEXT);
	g_foregroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
		OnForeground, 0, 0, WINEVENT_OUTOFCONTEXT);
	g_hideHook = SetWinEventHook(EVENT_OBJECT_HIDE, EVENT_OBJECT_HIDE, nullptr,
		OnHide, GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
	Check();
}

void DesktopWatch::Stop()
{
	WatchMoves(false);
	if (g_recheckTimer) { KillTimer(nullptr, g_recheckTimer); g_recheckTimer = 0; }
	if (g_taskbarMoveHook) { UnhookWinEvent(g_taskbarMoveHook); g_taskbarMoveHook = nullptr; }
	g_taskbarThread = 0;
	if (g_hideHook) { UnhookWinEvent(g_hideHook); g_hideHook = nullptr; }
	if (g_foregroundHook) { UnhookWinEvent(g_foregroundHook); g_foregroundHook = nullptr; }
	if (g_reorderHook) { UnhookWinEvent(g_reorderHook); g_reorderHook = nullptr; }
	g_desktopWnd = nullptr;
}

void DesktopWatch::SetScreen(const RECT& screen)
{
	g_screen = screen;
	Check();
}

void DesktopWatch::Recheck() { Check(); }

bool DesktopWatch::TakeChanged() { const bool c = g_changed; g_changed = false; return c; }
bool DesktopWatch::TakeHidden()  { const bool h = g_hidden;  g_hidden = false;  return h; }
bool DesktopWatch::Raised()  { return g_raised; }
bool DesktopWatch::Covered() { return g_covered; }
const std::vector<RECT>& DesktopWatch::Pieces() { return g_pieces; }
