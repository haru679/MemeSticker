#pragma once
#include <windows.h>

// ウィンドウクラスの名前（mainが登録し、Appが多重起動の確認で探す）
constexpr wchar_t kClassName[] = L"MemeStickerHost";
constexpr wchar_t kDesktopClassName[] = L"MemeStickerDesktop";
constexpr wchar_t kFullClassName[] = L"MemeStickerFullscreen";

bool IsFirstInstance();
bool AppInit(HINSTANCE hInstance, HWND hWnd, HWND hDesktop, HWND hFull, int screenW, int screenH);
void AppRun();
void AppShutdown();

LRESULT CALLBACK WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK DesktopWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK FullWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);