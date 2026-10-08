#include "DesktopWatch.h"
#include "DesktopZ.h"
#include "RectMath.h"

namespace
{
	HWND           g_desktopWnd = nullptr;
	RECT           g_screen = {};
	HWINEVENTHOOK  g_reorderHook = nullptr;
	HWINEVENTHOOK  g_foregroundHook = nullptr;
	HWINEVENTHOOK  g_hideHook = nullptr;
	HWINEVENTHOOK  g_moveHook = nullptr;

	bool              g_raised = false;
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

	void Check()
	{
		if (!g_desktopWnd) return;
		const DesktopZ::Scan sc = DesktopZ::ScanAbove(g_desktopWnd);

		bool covered = false;
		std::vector<RECT> pieces;
		if (sc.raised) {
			// 持ち上がっている：画面から、デスクトップより手前のウィンドウを引いた残りに描く
			pieces = RectMath::Subtract(g_screen, sc.above);
		}
		else {
			// 持ち上がっていない：手前のウィンドウで画面が埋まっていれば、描いても見えない。
			// 画面のほとんどを覆うウィンドウがある時だけ引き算する（普段は計算しない）
			const long long half = RectMath::Area(g_screen) / 2;
			bool big = false;
			for (const RECT& r : sc.above) if (RectMath::Area(r) >= half) { big = true; break; }
			covered = big && RectMath::Subtract(g_screen, sc.above).empty();
		}

		if (sc.raised != g_raised || covered != g_covered || !SameRects(pieces, g_pieces)) {
			if (sc.raised != g_raised || covered != g_covered) {
				wchar_t line[128];
				swprintf_s(line, L"[DesktopWatch] %s（手前のウィンドウ %zu 個）\n",
					sc.raised ? L"持ち上がっている" : (covered ? L"全体が隠れている" : L"通常"), sc.above.size());
				OutputDebugStringW(line);
			}
			g_raised = sc.raised;
			g_covered = covered;
			g_pieces.swap(pieces);
			g_changed = true;
		}
		WatchMoves((g_raised && !sc.above.empty()) || g_covered);
	}

	void CALLBACK OnReorder(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) { Check(); }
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

void DesktopWatch::Start(HWND desktopWnd, const RECT& screen)
{
	g_desktopWnd = desktopWnd;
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
