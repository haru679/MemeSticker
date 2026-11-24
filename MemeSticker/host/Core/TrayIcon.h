//============================================================
// TrayIcon — 通知領域のアイコン（ツールチップと右クリックのメニュー）
//
//   アイコン専用の見えないウィンドウを持つ。右クリックのメニューは、出すウィンドウを
//   一度前面にしないと外を押しても閉じないため。オーバーレイ（素通し・アクティブに
//   ならない作り）とは切り離しておく。
//   エクスプローラーが再起動すると通知領域のアイコンは消えるので、出し直す。
//
//   選ばれた項目は Create で渡した関数に Command で知らせる（メインスレッドで呼ばれる）。
//============================================================
#pragma once
#include <windows.h>
#include <functional>
#include <string>

class TrayIcon
{
public:
	enum Command { kLauncher = 1, kSettings, kHotkeys, kRestart, kQuit };
	using CommandFn = std::function<void(Command)>;

	// iconName … リソースのアイコンの名前。左クリックは kLauncher
	bool Create(HINSTANCE instance, const wchar_t* iconName, const wchar_t* tip, CommandFn onCommand);
	void Destroy();

	// メニューを開く前と、閉じた後に呼ぶ関数を渡す（メニューを開いている間は、メインスレッドが止まるため）
	void SetOnMenuOpen(std::function<void()> fn) { m_onMenuOpen = std::move(fn); }
	void SetOnMenuClose(std::function<void()> fn) { m_onMenuClose = std::move(fn); }

private:
	static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
	LRESULT Handle(UINT msg, WPARAM wParam, LPARAM lParam);
	bool Add();
	void ShowMenu(int x, int y);

	HINSTANCE    m_instance = nullptr;
	HWND         m_hwnd = nullptr;
	HICON        m_icon = nullptr;
	std::wstring m_iconName;
	std::wstring m_tip;
	CommandFn    m_onCommand;
	std::function<void()> m_onMenuOpen;
	std::function<void()> m_onMenuClose;
	UINT         m_taskbarCreated = 0;   // エクスプローラーが再起動した時に届く
	bool         m_added = false;
};
