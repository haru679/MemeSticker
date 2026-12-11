//============================================================
// App：基盤の中身の入口
//   mainから呼ぶ物だけを並べる。中身はApp.cpp
//============================================================
#pragma once
#include <windows.h>

// ウィンドウクラスの名前。mainが登録し、Appが多重起動の確認で探す
constexpr wchar_t kClassName[] = L"MemeStickerHost";
constexpr wchar_t kDesktopClassName[] = L"MemeStickerDesktop";
constexpr wchar_t kFullClassName[] = L"MemeStickerFullscreen";

/// <summary>
/// 最初の起動かを調べる。
/// 最初なら起動中を示すMutexを持ち続け、既に起動中なら起動中の方へ合図を送る。
/// 再起動(起動時の引数で判断)では、前の基盤が終わるのを待つ
/// </summary>
/// <returns>true：最初の起動　false：既に起動中</returns>
bool IsFirstInstance();

// <summary>
/// 基盤を動かす準備をする。
/// mainで作った3つのウィンドウを受け取り、描画・音・プラグイン・基盤の画面・フック・監視スレッドを始める
/// </summary>
/// <returns>true：準備できた　false：描画の準備に失敗して続けられない</returns>
bool AppInit(HINSTANCE hInstance, HWND hWnd, HWND hDesktop, HWND hFull, int screenW, int screenH);

/// <summary>
/// 基盤のメインループ。
/// 終了の知らせが来るまで、入力・更新・描画を回す。何も起きていない間は眠る
/// </summary>
void AppRun();

/// <summary>
/// AppInitで始めた物を片付ける。
/// ウィンドウは作ったmainが片付ける
/// </summary>
void AppShutdown();

/// <summary>
/// オーバーレイのウィンドウに届く知らせを受け取る
/// </summary>
LRESULT CALLBACK WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

/// <summary>
/// デスクトップ層のウィンドウに届く知らせを受け取る
/// </summary>
LRESULT CALLBACK DesktopWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

/// <summary>
/// 疑似フルスクリーン層のウィンドウに届く知らせを受け取る
/// </summary>
LRESULT CALLBACK FullWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);