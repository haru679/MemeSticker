//============================================================
// DDState — DataDiver のDLL全体の状態（各部が共有する）
//
//   フォルダの分け方（設計メモ_ゲーム.md 2章）：
//     DataDiver.cpp … 入口。IPlugin とホットキー、各部の呼び出し順だけを持つ
//     DDState.h     … 共有する状態と、各部が使う小さな道具（セーブ・ログ）
//     platform\     … Windows に触る物（時刻・ファイル）
//     logic\        … Windows にも基盤にも触らないロジック（テストから使う）
//       common\       セーブする状態とその変換
//       desktop\      亀裂のルール・出現場所
//     desktop\      … デスクトップ層の表示と操作（窓・亀裂）
//     overlay\      … オーバーレイ層の端末UI
//     dive\         … 疑似フルスクリーンの潜行
//
//   各部は「自分の表示と操作」だけを持ち、状態はここ（DDState）を読み書きする。
//   ログは部ごとに見出しを付けて出す（出力ウィンドウで絞り込めるように）。
//============================================================
#pragma once
#include "Plugin.h"
#include "logic/common/GameState.h"
#include "logic/desktop/CrackSystem.h"
#include "logic/desktop/SpawnLayout.h"
#include "platform/GameClock.h"
#include <string>
#include <vector>

// このDLLの中で決めるサーフェスの番号（OnDraw / OnHitTest に返ってくる）
enum : int {
	kSurfDesktopPanel = 0,      // デスクトップ層の窓（desktop\DesktopPanel）
	kSurfTerminal     = 1,      // オーバーレイ層の端末（overlay\Terminal）
	kSurfCrackBase    = 1000,   // 亀裂：1000 + 亀裂の id（desktop\CrackView）
};

// 亀裂1つ分の表示
struct CrackSurface {
	uint32_t crackId = 0;
	int      hostId = -1;
};

struct DDState {
	const HostApi*  host = nullptr;
	GameState       game;
	DisplaySettings settings;
	GameClock       clock;
	CrackRules      crackRules;              // 数値（data\crack.json から読む）
	std::vector<SpawnPoint> spawnPoints;     // 出現場所（おまかせで作る）

	std::wstring dir;                        // このプラグインのフォルダ（空ならセーブしない）
	std::string  notice;                     // 端末に出す知らせ（セーブが読めなかった等）
	int64_t      lastSaveMs = 0;             // 最後にセーブした時の起動時間（自動セーブの間隔に使う）

	// desktop\DesktopPanel
	int  panelId = -1;                       // ホストのサーフェスID（-1 = 出していない）
	bool checkPanelPos = false;              // 左ボタンが離された。次の OnUpdate で位置を確かめる

	// desktop\CrackView
	std::vector<CrackSurface> crackSurfs;
	uint32_t flickerTick = 0;                // 見た目のコマ番号（起動時間 ÷ 1コマの長さ。時間で進む）
	int      glowTex = 0;                    // モヤに使う白い光の玉（data\assets\glow.png）

	// overlay\Terminal
	int  terminalId = -1;
};

static const char* kOwnerName = "DataDiver";   // plugin.json の name（ホットキーの問い合わせに使う）

// 部ごとの見出しを付けて出力ウィンドウへ出す。例：DDLog(L"desktop", L"亀裂を作った")
void DDLog(const wchar_t* part, const wchar_t* text);

// 稼働時間を進める（状態を読む・書く前に呼ぶ）
void DDAdvanceTime(DDState* st);
// セーブ・設定の保存（DataDiver.cpp）
void DDSaveGame(DDState* st);
void DDSaveSettings(DDState* st);
// ホットキーの今の割り当て（"Ctrl+Alt+T" など）。無ければ空
std::string DDKeyText(const DDState* st, const char* id);
