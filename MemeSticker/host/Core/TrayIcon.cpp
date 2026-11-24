#include "TrayIcon.h"
#include <windowsx.h>
#include <shellapi.h>

#pragma comment(lib, "shell32.lib")

namespace
{
	const wchar_t* kClassName = L"MemeStickerTray";
	const UINT     kCallback  = WM_APP + 1;
	const UINT     kIconId    = 1;
}

bool TrayIcon::Create(HINSTANCE instance, const wchar_t* iconName, const wchar_t* tip, CommandFn onCommand)
{
	m_instance = instance;
	m_iconName = iconName;
	m_tip = tip;
	m_onCommand = std::move(onCommand);

	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = WndProc;
	wc.hInstance = instance;
	wc.lpszClassName = kClassName;
	RegisterClassExW(&wc);

	// 見せないウィンドウ（メニューの持ち主になるだけ）
	m_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, kClassName, L"", WS_POPUP, 0, 0, 0, 0,
		nullptr, nullptr, instance, this);
	if (!m_hwnd) return false;

	m_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
	return Add();
}

void TrayIcon::Destroy()
{
	if (m_added) {
		NOTIFYICONDATAW nid = {};
		nid.cbSize = sizeof(nid);
		nid.hWnd = m_hwnd;
		nid.uID = kIconId;
		Shell_NotifyIconW(NIM_DELETE, &nid);
		m_added = false;
	}
	if (m_hwnd) { DestroyWindow(m_hwnd); m_hwnd = nullptr; }
	if (m_icon) { DestroyIcon(m_icon); m_icon = nullptr; }
	UnregisterClassW(kClassName, m_instance);
}

bool TrayIcon::Add()
{
	// 通知領域の大きさ（DPIに合わせた小さいアイコン）で読む
	if (m_icon) DestroyIcon(m_icon);
	const UINT dpi = GetDpiForSystem();
	const int size = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
	m_icon = (HICON)LoadImageW(m_instance, m_iconName.c_str(), IMAGE_ICON, size, size, 0);

	NOTIFYICONDATAW nid = {};
	nid.cbSize = sizeof(nid);
	nid.hWnd = m_hwnd;
	nid.uID = kIconId;
	nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
	nid.uCallbackMessage = kCallback;
	nid.hIcon = m_icon ? m_icon : LoadIconW(nullptr, IDI_APPLICATION);
	wcsncpy_s(nid.szTip, m_tip.c_str(), _TRUNCATE);
	if (!Shell_NotifyIconW(NIM_ADD, &nid)) return false;

	nid.uVersion = NOTIFYICON_VERSION_4;   // クリックの位置と種類を新しい形で受け取る
	Shell_NotifyIconW(NIM_SETVERSION, &nid);
	m_added = true;
	return true;
}

void TrayIcon::ShowMenu(int x, int y)
{
	HMENU menu = CreatePopupMenu();
	if (!menu) return;
	AppendMenuW(menu, MF_STRING, kLauncher, L"ランチャー");
	AppendMenuW(menu, MF_STRING, kSettings, L"設定");
	AppendMenuW(menu, MF_STRING, kHotkeys, L"キー設定");
	AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	AppendMenuW(menu, MF_STRING, kRestart, L"再起動");
	AppendMenuW(menu, MF_STRING, kQuit, L"終了");
	SetMenuDefaultItem(menu, kLauncher, FALSE);   // 左クリックと同じ項目を太字に

	// メニューは閉じるまで戻ってこないので、その前後を知らせる
	if (m_onMenuOpen) m_onMenuOpen();

	// 前面にしないと、メニューの外を押しても閉じない（通知領域のメニューの決まり）
	SetForegroundWindow(m_hwnd);
	const UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
	const int cmd = (int)TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | align,
		x, y, m_hwnd, nullptr);
	PostMessageW(m_hwnd, WM_NULL, 0, 0);
	DestroyMenu(menu);

	if (m_onMenuClose) m_onMenuClose();

	if (cmd > 0 && m_onCommand) m_onCommand((Command)cmd);
}

LRESULT TrayIcon::Handle(UINT msg, WPARAM wParam, LPARAM lParam)
{
	if (msg == kCallback) {
		// NOTIFYICON_VERSION_4：lParam の下位に出来事、wParam にカーソルの位置
		switch (LOWORD(lParam)) {
		case WM_CONTEXTMENU:
			ShowMenu(GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam));
			break;
		case NIN_SELECT:
		case NIN_KEYSELECT:
			if (m_onCommand) m_onCommand(kLauncher);
			break;
		}
		return 0;
	}
	if (msg == m_taskbarCreated && m_taskbarCreated != 0) {
		m_added = false;
		Add();
		return 0;
	}
	return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK TrayIcon::WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	if (msg == WM_NCCREATE) {
		const CREATESTRUCTW* cs = (const CREATESTRUCTW*)lParam;
		SetWindowLongPtrW(hWnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
		((TrayIcon*)cs->lpCreateParams)->m_hwnd = hWnd;
	}
	TrayIcon* self = (TrayIcon*)GetWindowLongPtrW(hWnd, GWLP_USERDATA);
	if (self && self->m_hwnd == hWnd) return self->Handle(msg, wParam, lParam);
	return DefWindowProcW(hWnd, msg, wParam, lParam);
}
