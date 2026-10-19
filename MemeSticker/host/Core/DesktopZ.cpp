#include "DesktopZ.h"
#include "RectMath.h"
#include <dwmapi.h>
#include <cstdio>
#pragma comment(lib, "dwmapi.lib")

namespace
{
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

	// 重なっていても、クリックが素通りしうるウィンドウか（隠しているとは数えない）。
	//   ・素通しの指定（WS_EX_TRANSPARENT）がある
	//   ・レイヤードウィンドウで、全体が一様に半透明（LWA_ALPHA）でないもの
	//     ＝画素ごとの透明（UpdateLayeredWindow）・色抜き（LWA_COLORKEY）。透明な所は素通りし、
	//       どこが透明かは外から分からない。常駐の透明な窓（フライアウト・ウィジェット等）が多い
	//   ・全体が透明（LWA_ALPHA で 0）
	bool MayPassClicks(HWND h, LONG_PTR ex)
	{
		if (ex & WS_EX_TRANSPARENT) return true;
		if (!(ex & WS_EX_LAYERED)) return false;
		COLORREF key = 0;
		BYTE alpha = 0;
		DWORD flags = 0;
		if (!GetLayeredWindowAttributes(h, &key, &alpha, &flags)) return true;   // 画素ごとの透明
		if (flags & LWA_COLORKEY) return true;
		if ((flags & LWA_ALPHA) && alpha == 0) return true;
		return false;
	}

	// ウィンドウの exe の名前（パスを除く）
	bool ExeNameOf(HWND h, wchar_t* out, DWORD outLen)
	{
		out[0] = L'\0';
		DWORD pid = 0;
		GetWindowThreadProcessId(h, &pid);
		const HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
		if (!proc) return false;
		wchar_t path[MAX_PATH] = {};
		DWORD len = MAX_PATH;
		const bool ok = QueryFullProcessImageNameW(proc, 0, path, &len) != FALSE;
		CloseHandle(proc);
		if (!ok) return false;
		const wchar_t* name = wcsrchr(path, L'\\');
		wcsncpy_s(out, outLen, name ? name + 1 : path, _TRUNCATE);
		return true;
	}

	// ウィンドウの形（SetWindowRgn）が点を含むか。形が無ければ矩形どおり
	bool RegionContains(HWND h, const RECT& windowRect, POINT pt)
	{
		HRGN rgn = CreateRectRgn(0, 0, 0, 0);
		if (!rgn) return true;
		bool inside = true;
		if (GetWindowRgn(h, rgn) != ERROR)   // 形の座標はウィンドウの左上が原点
			inside = PtInRegion(rgn, pt.x - windowRect.left, pt.y - windowRect.top) != FALSE;
		DeleteObject(rgn);
		return inside;
	}
}

HWND DesktopZ::CoverAt(POINT pt, HWND alsoCount)
{
	const DWORD shellTid = GetWindowThreadProcessId(GetShellWindow(), nullptr);
	const DWORD selfPid = GetCurrentProcessId();

	// 決め手になる1枚だけを並びに入れる（点を含むウィンドウか、デスクトップに着いた所で終わり）
	std::vector<Entry> zOrder;
	HWND cover = nullptr;
	for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
		if (!IsWindowVisible(h) || IsIconic(h)) continue;
		if (IsShellDesktop(h, shellTid)) {
			zOrder.push_back(Entry{ Kind::Desktop, RECT{} });
			break;
		}
		DWORD pid = 0;
		GetWindowThreadProcessId(h, &pid);
		if (pid == selfPid && h != alsoCount) continue;   // オーバーレイ・デスクトップ層のウィンドウ自身

		// 以下、点を含みそうなウィンドウにだけ細かく確かめる（重い問い合わせを減らす）
		RECT wr;
		if (!GetWindowRect(h, &wr) || !PtInRect(&wr, pt)) continue;
		if (MayPassClicks(h, GetWindowLongPtrW(h, GWL_EXSTYLE))) continue;
		if (!RegionContains(h, wr, pt)) continue;
		// GetWindowRect は見えない縁（リサイズ用の数px）を含むので、見た目の枠で確かめ直す
		RECT r = wr;
		RECT frame;
		if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))))
			r = frame;
		if (!PtInRect(&r, pt) || IsCloaked(h)) continue;
		zOrder.push_back(Entry{ Kind::Window, r });
		cover = h;
		break;
	}
	return VisibleAt(zOrder, pt) ? nullptr : cover;
}

DesktopZ::Scan DesktopZ::ScanAbove(HWND self)
{
	Scan sc;
	const DWORD shellTid = GetWindowThreadProcessId(GetShellWindow(), nullptr);
	const DWORD selfPid = GetCurrentProcessId();
	for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
		if (h == self) break;                       // 自分より奥は関係ない
		if (!IsWindowVisible(h) || IsIconic(h)) continue;
		if (IsShellDesktop(h, shellTid)) { sc.raised = true; break; }   // 持ち上がっている
		DWORD pid = 0;
		GetWindowThreadProcessId(h, &pid);
		if (pid == selfPid) continue;
		if (IsTaskbar(h)) {
			// タスクバーは、手前のウィンドウに隠れていない所だけ（全画面のアプリが手前なら何も残らない）。
			// シェルの画面（スタート等）は引かない
			RECT r{};
			GetWindowRect(h, &r);
			std::vector<RECT> holes;
			for (size_t i = 0; i < sc.above.size(); ++i) if (!sc.aboveShell[i]) holes.push_back(sc.above[i]);
			for (const RECT& p : RectMath::Subtract(r, holes)) sc.taskbars.push_back(p);
			continue;
		}
		if (MayPassClicks(h, GetWindowLongPtrW(h, GWL_EXSTYLE))) continue;   // 透明な所は隠さない
		if (IsCloaked(h)) continue;
		RECT r{};
		if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(h, &r);
		if (r.right <= r.left || r.bottom <= r.top) continue;
		sc.above.push_back(r);
		sc.aboveWnds.push_back(h);
		sc.aboveShell.push_back(IsShellUiWindow(h));
	}
	return sc;
}

std::vector<RECT> DesktopZ::TaskbarRects()
{
	std::vector<RECT> out;
	for (const wchar_t* cls : { L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd" }) {
		for (HWND h = FindWindowExW(nullptr, nullptr, cls, nullptr); h; h = FindWindowExW(nullptr, h, cls, nullptr)) {
			if (!IsWindowVisible(h)) continue;
			RECT r{};
			if (GetWindowRect(h, &r) && r.right > r.left && r.bottom > r.top) out.push_back(r);
		}
	}
	return out;
}

bool DesktopZ::TaskbarAbove(HWND window)
{
	for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
		if (h == window) return false;
		if (IsTaskbar(h) && IsWindowVisible(h)) return true;
	}
	return false;
}

bool DesktopZ::IsTaskbar(HWND h)
{
	wchar_t cls[32] = {};
	GetClassNameW(h, cls, 32);
	return wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0;
}

bool DesktopZ::IsShellForeground()
{
	const HWND fg = GetForegroundWindow();
	if (!fg) return false;
	return IsTaskbar(fg) || IsShellUiWindow(fg);
}

bool DesktopZ::IsShellUiWindow(HWND h)
{
	wchar_t exe[MAX_PATH] = {};
	return ExeNameOf(h, exe, MAX_PATH) && IsShellUiExe(exe);
}

void DesktopZ::LogScan(const Scan& sc, const wchar_t* why)
{
	wchar_t line[512];
	swprintf_s(line, L"[DesktopZ] %s：持ち上がり=%d 手前=%zu タスクバーの見えている所=%zu\n",
		why, sc.raised ? 1 : 0, sc.above.size(), sc.taskbars.size());
	OutputDebugStringW(line);
	for (size_t i = 0; i < sc.aboveWnds.size(); ++i) {
		wchar_t who[320], exe[MAX_PATH];
		Describe(sc.aboveWnds[i], who, 320);
		if (!ExeNameOf(sc.aboveWnds[i], exe, MAX_PATH)) wcscpy_s(exe, L"?");
		swprintf_s(line, L"[DesktopZ]   手前%s %s exe=%s\n", sc.aboveShell[i] ? L"（シェル・引かない）" : L"", who, exe);
		OutputDebugStringW(line);
	}
	for (const RECT& r : sc.taskbars) {
		swprintf_s(line, L"[DesktopZ]   タスクバー (%ld,%ld)-(%ld,%ld)\n", r.left, r.top, r.right, r.bottom);
		OutputDebugStringW(line);
	}
}

void DesktopZ::Describe(HWND h, wchar_t* out, int outLen)
{
	if (!out || outLen <= 0) return;
	out[0] = L'\0';
	if (!h) return;
	wchar_t cls[64] = {}, title[64] = {};
	GetClassNameW(h, cls, 64);
	GetWindowTextW(h, title, 64);
	RECT r = {};
	GetWindowRect(h, &r);
	DWORD pid = 0;
	GetWindowThreadProcessId(h, &pid);
	swprintf_s(out, outLen, L"class=%s title=\"%s\" pid=%lu ex=0x%08llx rect=(%ld,%ld)-(%ld,%ld)",
		cls, title, pid, (unsigned long long)GetWindowLongPtrW(h, GWL_EXSTYLE),
		r.left, r.top, r.right, r.bottom);
}
