//============================================================
// DDState — DataDiver のDLL全体の状態（各部が共有する）
//
//   フォルダの分け方（設計メモ_ゲーム.md 2章）：
//     DataDiver.cpp … 入口。IPlugin とホットキー、各部の呼び出し順だけを持つ
//     DDState.h     … 共有する状態と、各部が使う小さな道具（セーブ・ログ）
//     DeviceLook.h  … 端末とウィジェットで共通の見た目（回収屋の機械の色・本体・ボタン）
//     platform\     … Windows に触る物（時刻・ファイル）
//     logic\        … Windows にも基盤にも触らないロジック（テストから使う）
//       common\       セーブする状態とその変換
//       desktop\      亀裂のルール・出現場所
//     desktop\      … デスクトップ層の表示と操作（窓・亀裂）
//     overlay\      … オーバーレイ層の端末UI・ストレージの窓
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
#include "logic/dive/Transition.h"
#include "logic/dive/BonusRoom.h"
#include "logic/common/Items.h"
#include "logic/desktop/StallSim.h"
#include "logic/common/StashGrid.h"
#include "platform/GameClock.h"
#include "InputState.h"
#include <string>
#include <vector>

// このDLLの中で決めるサーフェスの番号（OnDraw / OnHitTest に返ってくる）
enum : int {
	kSurfDesktopPanel = 0,      // デスクトップ層のウィジェット（desktop\DesktopPanel）
	kSurfTerminal     = 1,      // オーバーレイ層の端末（overlay\Terminal）
	kSurfDive         = 2,      // オーバーレイ層の全画面：入る・戻る演出（dive\DiveView）
	kSurfDiveFull     = 3,      // 疑似フルスクリーン層の全画面：潜行の画面（dive\DiveView）
	kSurfCrackCard    = 4,      // オーバーレイ層：選んだ亀裂の小窓（desktop\CrackCard）
	kSurfStall        = 5,      // デスクトップ層：露店（desktop\StallView）
	kSurfStorage      = 6,      // オーバーレイ層：ストレージの窓（overlay\StorageView）
	kSurfCrackBase    = 1000,   // 亀裂：1000 + 亀裂の id（desktop\CrackView）
	kSurfCrackFadeBase = 0x40000000,   // 消えていく亀裂の演出：これ + 通し番号（desktop\CrackView）
};

// 亀裂1つ分の表示
struct CrackSurface {
	uint32_t crackId = 0;
	int      hostId = -1;
	Crack    crack;              // 最後に見た中身（消えた後の演出に使う）
	int64_t  shownMs = -1;       // 出した時の起動時間（開く演出。-1 = 演出なしで出した）
};

// 消えていく亀裂（演出が終わるまでサーフェスを残す）
struct CrackFade {
	enum class Kind { Close, Store };   // 閉じて消える（削除・時間で入れ替わり）／取り置きへしまわれる
	Kind     kind = Kind::Close;
	Crack    crack;
	int      hostId = -1;
	int      localId = 0;
	int64_t  startMs = 0;        // 始めた時の起動時間
	RECT     from{};             // 亀裂がいた所（画面の座標）
	RECT     area{};             // 演出のサーフェスの範囲（画面の座標）
	POINT    target{};           // しまわれる先（Store の時）
};

struct DDState {
	const HostApi*  host = nullptr;
	GameState       game;
	DisplaySettings settings;
	GameClock       clock;
	CrackRules      crackRules;              // 数値（data\crack.json から読む）
	ItemCatalog     items;                   // 素材の種類（data\items.json から読む）
	int storageW = 10, storageH = 6;         // ストレージの大きさ（data\stash.json から読む）
	std::vector<SpawnPoint> spawnPoints;     // 出現場所（おまかせで作る）

	std::wstring dir;                        // このプラグインのフォルダ（空ならセーブしない）
	// 文字のフォント（data\fonts.json から読む。HostApi.LoadFont の番号。0 = 基盤の文字）
	int fontBody = 0;                        // 本文（端末・ウィジェットの細かい文字）
	int fontHead = 0;                        // 見出し
	std::string  notice;                     // 端末に出す知らせ（セーブが読めなかった等）
	int64_t      lastSaveMs = 0;             // 最後にセーブした時の起動時間（自動セーブの間隔に使う）

	// desktop\DesktopPanel
	int  panelId = -1;                       // ホストのサーフェスID（-1 = 出していない）
	bool checkPanelPos = false;              // 動かし終えた。次の OnUpdate で位置を確かめて記録する
	bool panelDragging = false;              // ボタン以外を掴んで動かしている
	int  panelGrabX = 0, panelGrabY = 0;     // 掴んだ所（ウィジェットの中の座標）

	// desktop\CrackView
	std::vector<CrackSurface> crackSurfs;
	std::vector<CrackFade>    crackFades;
	int      nextFadeLocal = 0;
	uint32_t storeFadeId = 0;                // 次の Sync で消える亀裂のうち、取り置きへしまわれる物
	bool     quietSync = false;              // 起動直後の Sync では開く演出をしない
	uint32_t flickerTick = 0;                // 見た目のコマ番号（起動時間 ÷ 1コマの長さ。時間で進む）
	int      glowTex = 0;                    // モヤに使う白い光の玉（data\assets\glow.png）
	bool     hideCrack = false;              // 入っている亀裂はデスクトップに出さない（演出の側で描く）
	uint32_t hiddenCrackId = 0;
	bool     hasSelected = false;            // 選んでいる亀裂（1回目のダブルクリック。もう一度で入る）
	uint32_t selectedCrackId = 0;
	int64_t  selectStartMs = 0;              // 選んだ時の起動時間
	bool     hasLastClick = false;           // ダブルクリックの判定：1回目のクリック
	uint32_t lastClickCrack = 0;
	unsigned long long lastClickTick = 0;

	// desktop\StallView（露店）
	StallRules   stallRules;                 // 数値（data\stall.json から読む）
	StallRuntime stallRt;                    // 次の客の時刻（セーブしない。出すたびに数え直す）
	int      stallId = -1;                   // ホストのサーフェスID（-1 = 出していない）
	bool     stallDragging = false;          // 日よけを掴んで動かしている
	int      stallGrabX = 0, stallGrabY = 0;
	bool     checkStallPos = false;          // 動かし終えた。次の OnUpdate で位置を記録する
	struct StallAnim {                       // 客の来店の見せ方（歩いて来る → 手に取って反応 → 帰る）
		bool    active = false;
		int64_t startMs = 0;                 // 来た時の起動時間
		StallSim::Visit visit;
		uint32_t look = 0;                   // 客の見た目（色）を決める数
	} stallAnim;

	// desktop\CrackCard（選んだ亀裂の小窓）
	int      cardId = -1;                    // ホストのサーフェスID（-1 = 出していない）
	uint32_t cardCrackId = 0;
	int64_t  deleteArmedUntilMs = -1;        // 「削除」を1回押した。この起動時間までにもう一度押すと消す

	// overlay\Terminal
	int  terminalId = -1;
	enum class TermTab { Prep, Cracks, Stash, Settings };
	TermTab  termTab = TermTab::Cracks;
	uint32_t prepCrackId = 0;                // 準備の画面で見ている亀裂（0 = 無し）
	int      termX = -1, termY = -1;         // 端末の左上（画面の座標。-1 = 真ん中に出す）
	bool     termDragging = false;           // 上の縁を掴んで動かしている
	int      termGrabX = 0, termGrabY = 0;   // 掴んだ所（端末の中の座標）
	int      termScroll[4] = {};             // タブごとのスクロールの量（px）
	int      termContentH = 0;               // 今のタブの中身の高さ（最後に描いた時）
	bool     termThumbDragging = false;      // スクロールのつまみを掴んでいる
	int      termThumbGrabY = 0, termThumbGrabScroll = 0;
	uint32_t termDeleteArmId = 0;            // 端末で「削除」を1回押した亀裂
	int64_t  termDeleteArmUntilMs = -1;

	// overlay\StorageView（ストレージの窓。回収物があれば左に回収物のマス目も出す）
	int  storageId = -1;                     // ホストのサーフェスID（-1 = 出していない）
	int  storX = -1, storY = -1;             // 窓の左上（画面の座標。-1 = 既定の場所）
	int  storW = 0, storH = 0;               // 今の窓の大きさ（回収物の有無で変わる）
	int  storGridL = 0;                      // ストレージのマス目の左（窓の中）。回収物が出入りしても、ストレージが画面の同じ所に残るように窓をずらす
	bool storDragging = false;               // 題名の帯を掴んで動かしている
	int  storGrabX = 0, storGrabY = 0;
	struct Held {                            // 掴んでいる素材（離すまで、どのマス目からも抜いておく）
		bool     active = false;
		GridItem item;                       // 今の向きを含む
		GridItem from;                       // 元の場所（置けなかった時に戻す）
		bool     fromHaul = false;           // 元が回収物のマス目か
		int      grabX = 0, grabY = 0;       // 素材の左上から見た、掴んだ所（px）
	} held;
	int64_t storDiscardArmUntilMs = -1;      // 「確定」を1回押した。この起動時間までにもう一度押すと、回収物の残りを捨てる
	std::string storMessage;                 // 窓の下に少しの間だけ出す知らせ（整えられなかった等）
	int64_t storMessageUntilMs = -1;

	// dive\DiveView（全画面）
	struct Dive {
		enum class Mode { None, Entering, Room, Exiting };
		Mode   mode = Mode::None;
		int    surfId = -1;            // オーバーレイの面（演出）。ホストのサーフェスID（-1 = 出していない）
		int    fullId = -1;            // 疑似フルスクリーンの面（遊ぶ画面）
		bool   useFull = true;         // 疑似フルスクリーンの層を使うか（基盤に無ければ false にしてオーバーレイで通す）
		double elapsedMs = 0;          // 今の段（入る・部屋・戻る）に入ってからの時間
		bool   preview = false;        // 開発用：演出の確認（亀裂を消さず、少し見せて自動で戻る）
		bool   paused = false;         // ポーズ中（Esc。オーバーレイ1枚の時は前面から外れた時も）
		bool   focused = true;         // 前面か（前面でない間はキーを受けない）
		bool   hasCrack = false;       // 実際の亀裂から入ったか（確認用の仮の亀裂なら false）
		Crack  crack;                  // 入った亀裂（入る演出に使う。確認用なら仮の亀裂）
		RECT   crackRect{};            // その亀裂が画面のどこにあったか
		float  colA[3]{}, colB[3]{};   // その亀裂の縁の色（演出と部屋の色に使う）
		float  startWiden = 1.0f, startTall = 1.0f, startGlow = 1.0f;   // 入る演出の始まりの大きさ（選んで広がっていればそこから）
		bool   cursorHidden = false;   // 部屋の中でカーソルを消しているか
		bool   behind = false;         // オーバーレイ1枚の時：前面から外れて、デスクトップ層へ下がっているか
		BonusRoom room;
		double stepAccMs = 0;          // 固定の刻みに足りない端数
		InputState input;
		TransitionTimings timings;     // data\transition.json
	} dive;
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
