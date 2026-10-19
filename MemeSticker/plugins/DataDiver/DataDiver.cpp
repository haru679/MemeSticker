// ============================================================
//  DataDiver（DD）
//  デスクトップに開く亀裂から、PCの奥に捨てられたデータを回収するゲーム。
//  設計：制作時のメモや資料\設計メモ_ゲーム.md
//
//  段1：骨組み・セーブとロード・表示の設定・開発用のホットキー
//    ・デスクトップ層に小さな窓（仮。のちの露店の場所）、
//      オーバーレイ層に端末（仮。のちの鞄・倉庫・強化などのUI）を出す。
//      どちらも同じ状態（GameState）を見せる。どの層から操作しても中身は1つ。
//    ・状態は saves\slot1.json、表示の設定は settings.json（セーブを消しても設定は残る）。
//      読めないセーブは saves\broken\ に日時付きの名前で残す（何回壊れても別々に残る）。
//    ・デスクトップ層の窓は、基盤の状態表示・通知と同じく「9方向の基準＋ずらし量」で置く。
//      既定の位置はこのDLLが決め、ドラッグして離した時に近い基準へ付け替えて記録する。
//
//  更新：updatePolicy "onEvent"。毎フレームは回さず、表示中の稼働時間が
//  秒の切れ目で変わる時だけ RequestUpdateAfter で起きる（刻みの確認用。本番は分でもよい）。
//  時間は GameClock で数えるので、起こされる間隔に左右されない。
// ============================================================
#include "Plugin.h"
#include "GameState.h"
#include "SaveCodec.h"
#include "SaveFile.h"
#include "GameClock.h"
#include <string>
#include <cstdio>
#include <climits>

// 窓の既定の置き場所（右下、タスクバーの少し上）。ドラッグで動かすまではこれを使う
static const Placement kDesktopPanelDefault = { Anchor::BottomRight, 24, 64, 260, 64 };

// このDLLの中で決めるサーフェスの番号（OnDraw / OnHitTest に返ってくる）
enum : int {
	kSurfDesktop  = 0,   // デスクトップ層の窓
	kSurfTerminal = 1,   // オーバーレイ層の端末
};

static const char* kOwnerName = "DataDiver";   // plugin.json の name（ホットキーの問い合わせに使う）

struct DDState {
	const HostApi*  host = nullptr;
	GameState       game;
	DisplaySettings settings;
	GameClock       clock;

	std::wstring dir;            // このプラグインのフォルダ（空ならセーブしない）
	int  desktopId  = -1;        // ホストのサーフェスID（-1 = 出していない）
	int  terminalId = -1;
	std::string notice;          // 端末に出す知らせ（セーブが読めなかった等）
	bool checkPanelPos = false;  // 左ボタンが離された。次の OnUpdate で窓の位置を確かめる
};

// セーブは saves\ にまとめる。今はスロット1つだけ（複数のセーブは、名前を変えれば増やせる）
static std::wstring SavesDir(const DDState* st)     { return st->dir + L"\\saves"; }
static std::wstring SavePath(const DDState* st)     { return SavesDir(st) + L"\\slot1.json"; }
static std::wstring BrokenDir(const DDState* st)    { return SavesDir(st) + L"\\broken"; }
static std::wstring LegacySavePath(const DDState* st) { return st->dir + L"\\save.json"; }   // 10/19 以前の置き場所
static std::wstring SettingsPath(const DDState* st) { return st->dir + L"\\settings.json"; }

//------------------------------------------------------------
// 時間・セーブ
//------------------------------------------------------------

// 前回からの経過を稼働時間に足す。状態を読む・書く前に必ず呼ぶ。
static void AdvanceTime(DDState* st) {
	st->game.playMs += st->clock.TakeElapsedMs();
}

static void SaveGame(DDState* st) {
	AdvanceTime(st);
	if (st->dir.empty()) return;
	SaveFile::EnsureDir(SavesDir(st));
	if (!SaveFile::WriteAtomic(SavePath(st), SaveCodec::EncodeSave(st->game)))
		OutputDebugStringW(L"[DataDiver] セーブに失敗しました\n");
}

static void SaveSettings(DDState* st) {
	if (st->dir.empty()) return;
	if (!SaveFile::WriteAtomic(SettingsPath(st), SaveCodec::EncodeSettings(st->settings)))
		OutputDebugStringW(L"[DataDiver] 設定の保存に失敗しました\n");
}

static void LoadAll(DDState* st) {
	st->settings = DisplaySettings{};
	st->game = GameState{};
	if (st->dir.empty()) {
		st->notice = "フォルダが取れないため、セーブしません";
		return;
	}

	std::string text;
	if (SaveFile::ReadAll(SettingsPath(st), text))
		st->settings = SaveCodec::DecodeSettings(text);

	// 以前の置き場所（プラグインのフォルダ直下の save.json）にあれば、saves\ へ移す
	SaveFile::EnsureDir(SavesDir(st));
	if (GetFileAttributesW(SavePath(st).c_str()) == INVALID_FILE_ATTRIBUTES)
		MoveFileExW(LegacySavePath(st).c_str(), SavePath(st).c_str(), 0);

	if (SaveFile::ReadAll(SavePath(st), text)) {
		GameState loaded;
		if (SaveCodec::DecodeSave(text, loaded)) {
			st->game = loaded;
		}
		else {
			// 読めないセーブは消さずに別名で残し、新しく始める
			SaveFile::KeepBroken(SavePath(st), BrokenDir(st));
			st->notice = "セーブが読めないため saves\\broken に残し、新しく始めました";
			SaveGame(st);
		}
	}
}

//------------------------------------------------------------
// 表示
//------------------------------------------------------------

static void ShowDesktop(DDState* st, bool show) {
	const HostApi* h = st->host;
	if (show && st->desktopId < 0) {
		Placement p = kDesktopPanelDefault;
		const PanelPosition& pos = st->settings.desktopPanel;
		if (pos.custom) { p.anchor = (Anchor)pos.anchor; p.offX = pos.offX; p.offY = pos.offY; }
		st->desktopId = h->CreateSurface(h->host, kSurfDesktop, p);
		h->SetSurfaceLayer(h->host, st->desktopId, MS_LAYER_DESKTOP);
	}
	else if (!show && st->desktopId >= 0) {
		h->DestroySurface(h->host, st->desktopId);
		st->desktopId = -1;
	}
}

static void ToggleTerminal(DDState* st) {
	const HostApi* h = st->host;
	if (st->terminalId >= 0) {
		h->DestroySurface(h->host, st->terminalId);
		st->terminalId = -1;
		return;
	}
	st->terminalId = h->CreateSurface(h->host, kSurfTerminal,
		Placement{ Anchor::Center, 0, 0, 440, 230 });
	h->BringToFront(h->host, st->terminalId);   // 既にある物の奥に隠れないように
}

// "1:05:09" の形（時:分:秒）
static std::string FormatPlayTime(int64_t ms) {
	const long long sec = ms / 1000;
	char buf[48];
	snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld", sec / 3600, (sec / 60) % 60, sec % 60);
	return buf;
}

// 窓がドラッグで動いていたら、近い基準に付け替えて記録する（基盤の状態表示と同じ扱い）。
// 見た目の位置は変えずに基準だけ選び直すので、解像度が変わっても同じ隅に残る。
static void RecordPanelPosition(DDState* st) {
	const HostApi* h = st->host;
	if (st->desktopId < 0 || !h->GetSurfaceRect || !h->SnapPlacement) return;
	Placement now{}, snapped{};
	if (!h->GetSurfaceRect(h->host, st->desktopId, &now)) return;
	if (!h->SnapPlacement(h->host, now, &snapped)) return;

	PanelPosition& pos = st->settings.desktopPanel;
	const Placement cur = pos.custom
		? Placement{ (Anchor)pos.anchor, pos.offX, pos.offY, now.w, now.h }
		: kDesktopPanelDefault;
	if (snapped.anchor == cur.anchor && snapped.offX == cur.offX && snapped.offY == cur.offY) return;   // 動いていない

	pos.custom = true;
	pos.anchor = (int)snapped.anchor;
	pos.offX = snapped.offX;
	pos.offY = snapped.offY;
	h->MoveSurface(h->host, st->desktopId, snapped);   // 付け替えた基準で持ち直す（見た目は同じ）
	SaveSettings(st);
}

// ホットキーの今の割り当て（ユーザーが変えていても正しく出す）。無ければ空
static std::string KeyText(const DDState* st, const char* id) {
	char buf[64] = {};
	if (!st->host->GetHotkeyText) return std::string();
	if (!st->host->GetHotkeyText(st->host->host, kOwnerName, id, buf, (int)sizeof(buf))) return std::string();
	return buf;
}

static void DrawDesktop(DDState* st, const DrawContext* dc) {
	RECT full = { 0, 0, dc->width, dc->height };
	dc->FillRect(dc->impl, full, 0.06f, 0.09f, 0.12f, 0.85f);
	const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;

	dc->DrawText(dc->impl, "DataDiver", 10, 6);
	char line[96];
	snprintf(line, sizeof(line), "所持金 %d　稼働 %s", st->game.money, FormatPlayTime(st->game.playMs).c_str());
	dc->DrawText(dc->impl, line, 10, 6 + lh + 4);
}

static void DrawTerminal(DDState* st, const DrawContext* dc) {
	RECT full = { 0, 0, dc->width, dc->height };
	dc->FillRect(dc->impl, full, 0.03f, 0.05f, 0.07f, 0.95f);
	RECT bar = { 0, 0, dc->width, 30 };
	dc->FillRect(dc->impl, bar, 0.10f, 0.25f, 0.30f, 1.0f);

	const int lh = (dc->TextHeight ? dc->TextHeight(dc->impl) : 20) + 6;
	int y = 6;
	dc->DrawText(dc->impl, "DataDiver 端末（仮）", 12, y);
	y = 40;

	char line[160];
	snprintf(line, sizeof(line), "所持金：%d", st->game.money);
	dc->DrawText(dc->impl, line, 16, y); y += lh;

	snprintf(line, sizeof(line), "稼働時間：%s", FormatPlayTime(st->game.playMs).c_str());
	dc->DrawText(dc->impl, line, 16, y); y += lh;

	const std::string kDesk = KeyText(st, "desktop");
	snprintf(line, sizeof(line), "デスクトップ表示：%s%s%s%s",
		st->settings.desktopVisible ? "オン" : "オフ",
		kDesk.empty() ? "" : "（", kDesk.c_str(), kDesk.empty() ? "" : "）");
	dc->DrawText(dc->impl, line, 16, y); y += lh;

	if (!st->notice.empty()) { dc->DrawText(dc->impl, st->notice.c_str(), 16, y); y += lh; }

	// 開発用のキー（開発者モードの時だけ割り当てが返る）
	const std::string kReset = KeyText(st, "debug_reset");
	const std::string kMoney = KeyText(st, "debug_money");
	if (!kReset.empty() || !kMoney.empty()) {
		snprintf(line, sizeof(line), "開発：セーブを消す %s ／ お金+100 %s", kReset.c_str(), kMoney.c_str());
		dc->DrawText(dc->impl, line, 16, dc->height - 2 * lh);
	}

	const std::string kTerm = KeyText(st, "terminal");
	snprintf(line, sizeof(line), "閉じる：%s", kTerm.empty() ? "（キー未設定）" : kTerm.c_str());
	dc->DrawText(dc->impl, line, 16, dc->height - lh);
}

//------------------------------------------------------------
// IPlugin
//------------------------------------------------------------

static void DD_OnInit(void* self, const HostApi* host) {
	DDState* st = (DDState*)self;
	// 停止→起動では DLL が解放されず static の状態が残るので、ここで全部初期化する
	st->host = host;
	st->desktopId = -1;
	st->terminalId = -1;
	st->notice.clear();
	st->dir.clear();
	st->checkPanelPos = false;

	char dir[1024] = {};
	if (host->GetPluginDir && host->GetPluginDir(host->host, dir, (int)sizeof(dir)))
		st->dir = SaveFile::Widen(dir);

	st->clock.Start();
	LoadAll(st);
	ShowDesktop(st, st->settings.desktopVisible);
	host->RequestUpdateAfter(host->host, 0);
}

static void DD_OnShutdown(void* self) {
	DDState* st = (DDState*)self;
	SaveGame(st);
	// サーフェスは基盤が片付ける。IDだけ忘れる
	st->desktopId = -1;
	st->terminalId = -1;
}

static void DD_OnUpdate(void* self, double /*deltaMs*/) {
	DDState* st = (DDState*)self;
	AdvanceTime(st);
	if (st->checkPanelPos) {
		st->checkPanelPos = false;
		RecordPanelPosition(st);
	}
	// 表示している稼働時間が次に変わる（秒の切れ目）時刻に起きる
	if (st->desktopId >= 0 || st->terminalId >= 0) {
		const int64_t rest = 1000 - (st->game.playMs % 1000);
		st->host->RequestUpdateAfter(st->host->host, (int)rest);
	}
}

// 左ボタンを離した＝ドラッグが終わったかもしれない。位置を読むのは次の OnUpdate
//（基盤がドラッグを終えて位置を確定させた後に読むため）
static void DD_OnKey(void* self, int vk, int down) {
	DDState* st = (DDState*)self;
	if (vk == VK_LBUTTON && !down && st->desktopId >= 0) {
		st->checkPanelPos = true;
		st->host->RequestUpdateAfter(st->host->host, 0);
	}
}

static void DD_OnDraw(void* self, int surfaceId, const DrawContext* dc) {
	DDState* st = (DDState*)self;
	if (surfaceId == kSurfDesktop)       DrawDesktop(st, dc);
	else if (surfaceId == kSurfTerminal) DrawTerminal(st, dc);
}

static int DD_OnHitTest(void*, int, const HitTestContext*) {
	return 1;   // どちらの窓も全体が不透明（掴んで動かせる）
}

static void DD_OnHotkey(void* self, const char* id) {
	DDState* st = (DDState*)self;
	const std::string s = id ? id : "";

	if (s == "terminal") {
		ToggleTerminal(st);
	}
	else if (s == "desktop") {
		st->settings.desktopVisible = !st->settings.desktopVisible;
		ShowDesktop(st, st->settings.desktopVisible);
		SaveSettings(st);
	}
	else if (s == "debug_reset") {
		// セーブを消して最初から。表示の設定は残す
		if (!st->dir.empty()) SaveFile::Remove(SavePath(st));   // 表示の設定と、壊れたセーブの記録は残す
		st->game = GameState{};
		st->clock.Start();
		st->notice = "セーブを消しました";
	}
	else if (s == "debug_money") {
		AdvanceTime(st);
		st->game.money = (st->game.money > INT_MAX - 100) ? INT_MAX : st->game.money + 100;
		SaveGame(st);
	}
	// ホットキーで起こされた後に描き直されるので、ここで描画の申請は要らない（onEvent）
	st->host->RequestUpdateAfter(st->host->host, 0);
}

extern "C" __declspec(dllexport)
int MemeStickerCreatePlugin(IPlugin* out) {
	static DDState state;
	out->self = &state;
	out->OnInit = DD_OnInit;
	out->OnShutdown = DD_OnShutdown;
	out->OnUpdate = DD_OnUpdate;
	out->OnDraw = DD_OnDraw;
	out->OnHitTest = DD_OnHitTest;
	out->OnKey = DD_OnKey;
	out->OnHotkey = DD_OnHotkey;
	out->QueryInterface = nullptr;
	return 0;
}

// sdkのverを答える。ホストはこれを見て、合わないDLLは読み込まない。
extern "C" __declspec(dllexport)
const char* MemeStickerAbiVersion() { return MEMESTICKER_ABI_VERSION; }
