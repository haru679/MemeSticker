// ============================================================
//  DataDiver（DD）— 入口
//  デスクトップに開く亀裂から、PCの奥に捨てられたデータを回収するゲーム。
//  設計：制作時のメモや資料\設計メモ_ゲーム.md
//
//  ここに置くのは「つなぎ」だけ：IPlugin の入口、ホットキーの振り分け、
//  セーブと設定の読み書き、OnUpdate で各部を呼ぶ順番、次に起きる時刻。
//  表示と操作は各部（desktop\・overlay\・dive\）に、ルールは logic\ にある。
//  フォルダの分け方は DDState.h の冒頭を参照。
//
//  セーブ：saves\slot1.json（読めない物は saves\broken\ に日時付きで残す）
//  表示の設定：settings.json（セーブを消しても残る）
//  更新：updatePolicy "onEvent"。毎フレームは回さず、次に何かが変わる時刻だけ起きる。
//  自動セーブ：30秒ごと（デバッガで止めた・PCを落とした等、終了の処理が走らない時に備える）。
// ============================================================
#include "DDState.h"
#include "logic/common/SaveCodec.h"
#include "logic/desktop/CrackConfig.h"
#include "platform/SaveFile.h"
#include "platform/WorkArea.h"
#include "desktop/DesktopPanel.h"
#include "desktop/CrackView.h"
#include "desktop/CrackCard.h"
#include "desktop/StallView.h"
#include "overlay/Terminal.h"
#include "overlay/StorageView.h"
#include "dive/DiveView.h"
#include <string>
#include <climits>

//------------------------------------------------------------
// 共有の道具（DDState.h で宣言）
//------------------------------------------------------------

void DDLog(const wchar_t* part, const wchar_t* text) {
	std::wstring s = L"[DataDiver/";
	s += part;
	s += L"] ";
	s += text;
	s += L"\n";
	OutputDebugStringW(s.c_str());
}

void DDAdvanceTime(DDState* st) {
	st->game.playMs += st->clock.TakeElapsedMs();
}

std::string DDKeyText(const DDState* st, const char* id) {
	char buf[64] = {};
	if (!st->host->GetHotkeyText) return std::string();
	if (!st->host->GetHotkeyText(st->host->host, kOwnerName, id, buf, (int)sizeof(buf))) return std::string();
	return buf;
}

//------------------------------------------------------------
// セーブと設定
//------------------------------------------------------------
namespace {
	std::wstring SavesDir(const DDState* st)       { return st->dir + L"\\saves"; }
	std::wstring SavePath(const DDState* st)       { return SavesDir(st) + L"\\slot1.json"; }
	std::wstring BrokenDir(const DDState* st)      { return SavesDir(st) + L"\\broken"; }
	std::wstring LegacySavePath(const DDState* st) { return st->dir + L"\\save.json"; }   // 古い置き場所（フォルダ直下）
	std::wstring SettingsPath(const DDState* st)   { return st->dir + L"\\settings.json"; }
	std::wstring CrackConfigPath(const DDState* st) { return st->dir + L"\\crack.json"; }
	std::wstring ItemsPath(const DDState* st)       { return st->dir + L"\\items.json"; }
	std::wstring StallConfigPath(const DDState* st) { return st->dir + L"\\stall.json"; }
	std::wstring FontsPath(const DDState* st)       { return st->dir + L"\\fonts.json"; }
	std::wstring StashConfigPath(const DDState* st) { return st->dir + L"\\stash.json"; }

	constexpr int64_t kAutoSaveMs = 30 * 1000;   // 自動セーブの間隔

	// 亀裂の数値を data\crack.json から読む（無い・壊れている所は既定）
	void LoadCrackRules(DDState* st) {
		st->crackRules = CrackRules{};
		std::string text;
		if (!st->dir.empty() && SaveFile::ReadAll(CrackConfigPath(st), text))
			st->crackRules = CrackConfig::Decode(text);
	}

	// 素材の種類を data\items.json から読む（無い・壊れている時は既定）
	void LoadItems(DDState* st) {
		st->items = ItemConfig::Default();
		std::string text;
		if (!st->dir.empty() && SaveFile::ReadAll(ItemsPath(st), text))
			st->items = ItemConfig::Decode(text);
	}

	// 文字のフォントを data\fonts.json から読む。
	//   { "body": { "file": "assets\\fonts\\xxx.ttf", "px": 16 }, "head": { ... } }
	//   file が空・無い・読めない時は基盤の文字（その大きさ）。基盤が古ければ 0（基盤の文字 18px）
	void LoadFonts(DDState* st) {
		const HostApi* h = st->host;
		st->fontBody = st->fontHead = 0;
		if (!h->LoadFont) return;
		Json j;
		std::string text;
		if (!st->dir.empty() && SaveFile::ReadAll(FontsPath(st), text)) j.Parse(text);
		auto load = [&](const char* key, int defPx) {
			const std::string file = j.GetString(std::string(key) + ".file", "");
			const int px = j.GetInt(std::string(key) + ".px", defPx);
			int id = file.empty() ? 0 : h->LoadFont(h->host, file.c_str(), px);
			if (!file.empty() && id == 0) {
				// 置き場所の間違いに気付けるように出しておく（パスは DLL のフォルダ基準）
				DDLog(L"font", (L"フォントが読めない。基盤の文字で代わりに描く: " + SaveFile::Widen(file)).c_str());
			}
			if (id == 0) id = h->LoadFont(h->host, "", px);   // 読めなければ基盤の文字をその大きさで
			if (id == 0) id = h->LoadFont(h->host, "", defPx);
			return id;
		};
		st->fontBody = load("body", 14);
		st->fontHead = load("head", 18);
	}

	// 露店の数値を data\stall.json から読む（無い・壊れている所は既定）
	void LoadStallRules(DDState* st) {
		st->stallRules = StallRules{};
		std::string text;
		if (!st->dir.empty() && SaveFile::ReadAll(StallConfigPath(st), text))
			st->stallRules = StallConfig::Decode(text);
	}

	// ストレージの大きさを data\stash.json から読む（無い・壊れている時は既定）
	void LoadStashSize(DDState* st) {
		StashGrid g;
		std::string text;
		if (!st->dir.empty() && SaveFile::ReadAll(StashConfigPath(st), text)) g = StashConfig::DecodeSize(text);
		st->storageW = g.w;
		st->storageH = g.h;
	}

	// セーブを読んだ後：ストレージを今の大きさに合わせ、置き方を確かめる。
	// 版3以前の倉庫はストレージへ左上から詰め、入らない分と、はみ出した物は回収物へ回す（捨てない）
	void FixStorage(DDState* st) {
		GameState& g = st->game;
		std::vector<ItemStack> spill = Grid::Normalize(g.storage, st->items, st->storageW, st->storageH);
		if (!g.legacyStash.empty()) {
			const std::vector<ItemStack> left = Grid::AddAll(g.storage, st->items, g.legacyStash);
			for (const ItemStack& s : left) Inventory::Add(spill, s.id, s.rarity, s.count);
			g.legacyStash.clear();
			DDLog(L"save", L"前の版の倉庫を、ストレージへ詰め直した");
		}
		if (!g.haul.items.empty()) {
			const std::vector<ItemStack> bad = Grid::Normalize(g.haul, st->items, g.haul.w, g.haul.h);
			for (const ItemStack& s : bad) Inventory::Add(spill, s.id, s.rarity, s.count);
		}
		if (!spill.empty()) Grid::AddGrowing(g.haul, st->items, spill, 6, 16);
	}

	// 新しいゲームの乱数の種（起動するたびに違う。0 は使わない）
	uint32_t NewSeed() {
		LARGE_INTEGER t{};
		QueryPerformanceCounter(&t);
		const uint32_t s = CrackSystem::Mix((uint32_t)t.QuadPart ^ (uint32_t)(t.QuadPart >> 32) ^ GetCurrentProcessId());
		return s ? s : 1;
	}

	void NewGame(DDState* st) {
		st->game = GameState{};
		st->game.cracks.seed = NewSeed();
		st->game.storage.w = st->storageW;
		st->game.storage.h = st->storageH;
		st->clock.Start();
	}

	// 出現場所を作り直す（おまかせ。種と枠の数で決まる）。作業領域の外（タスクバー）は避ける
	void RebuildSpawnPoints(DDState* st) {
		int sw = 1920, sh = 1080;
		if (st->host->GetScreenSize) st->host->GetScreenSize(st->host->host, &sw, &sh);
		const RECT wa = WorkArea::Get(sw, sh);
		auto nx = [&](LONG x) { return (int)((long long)x * SpawnLayout::kScale / (sw > 0 ? sw : 1)); };
		auto ny = [&](LONG y) { return (int)((long long)y * SpawnLayout::kScale / (sh > 0 ? sh : 1)); };
		std::vector<NormRect> avoid;
		const int S = SpawnLayout::kScale;
		if (wa.top > 0)     avoid.push_back(NormRect{ 0, 0, S, ny(wa.top) });
		if (wa.bottom < sh) avoid.push_back(NormRect{ 0, ny(wa.bottom), S, S });
		if (wa.left > 0)    avoid.push_back(NormRect{ 0, 0, nx(wa.left), S });
		if (wa.right < sw)  avoid.push_back(NormRect{ nx(wa.right), 0, S, S });
		st->spawnPoints = SpawnLayout::Scattered(
			SpawnLayout::PointCountFor(st->crackRules.slotCount), st->game.cracks.seed, avoid, 700, 900);
	}
}

void DDSaveGame(DDState* st) {
	DDAdvanceTime(st);
	if (st->dir.empty()) return;
	SaveFile::EnsureDir(SavesDir(st));
	if (!SaveFile::WriteAtomic(SavePath(st), SaveCodec::EncodeSave(st->game)))
		DDLog(L"save", L"セーブに失敗しました");
	st->lastSaveMs = st->game.playMs;
}

void DDSaveSettings(DDState* st) {
	if (st->dir.empty()) return;
	if (!SaveFile::WriteAtomic(SettingsPath(st), SaveCodec::EncodeSettings(st->settings)))
		DDLog(L"save", L"設定の保存に失敗しました");
}

namespace {
	void LoadAll(DDState* st) {
		st->settings = DisplaySettings{};
		NewGame(st);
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
				if (st->game.cracks.nextSpawnMs < 0) st->game.cracks.seed = NewSeed();   // 亀裂を持たない古いセーブ
			}
			else {
				// 読めないセーブは消さずに別の所へ残し、新しく始める
				SaveFile::KeepBroken(SavePath(st), BrokenDir(st));
				st->notice = "セーブが読めないため saves\\broken に残し、新しく始めました";
				DDLog(L"save", L"読めないセーブを saves\\broken に移した");
				DDSaveGame(st);
			}
		}
	}

	// 次に起きる時刻（ms）。何も無ければ -1
	int NextWakeMs(const DDState* st) {
		long long best = -1;
		auto take = [&](long long ms) { if (ms >= 0 && (best < 0 || ms < best)) best = ms; };

		// 稼働時間の表示が変わる（秒の切れ目）
		if (st->panelId >= 0 || Terminal::IsOpen(st)) take(1000 - (st->game.playMs % 1000));
		take(Terminal::NextWakeMs(st));   // 端末（動かしている間・ランプ・削除の確認）
		if (st->panelDragging) take(16);   // ウィジェットを動かしている間
		// 亀裂が生まれる
		if (st->game.cracks.nextSpawnMs >= 0) {
			const long long rest = st->game.cracks.nextSpawnMs - st->game.playMs;
			take(rest > 0 ? rest : 0);
		}
		// 亀裂のちらつき・選んだ亀裂の広がりと時間切れ
		take(CrackView::FlickerIntervalMs(st));
		take(CrackCard::NextWakeMs(st));
		take(StallView::NextWakeMs(st));   // 露店（次の客・来店の見せ方・動かしている間）
		take(StorageView::NextWakeMs(st)); // ストレージの窓（掴んでいる間・知らせ・確定の確認）
		if (st->hasSelected) {
			const TransitionTimings& m = st->dive.timings;
			const long long since = st->game.playMs - st->selectStartMs;
			take(since < m.selectMs ? 16 : (long long)m.selectMs + m.selectHoldMs - since);
		}
		// 自動セーブ
		const long long sinceSave = st->game.playMs - st->lastSaveMs;
		take(sinceSave >= kAutoSaveMs ? 0 : kAutoSaveMs - sinceSave);

		if (best > INT_MAX) best = INT_MAX;
		return (int)best;
	}
}

//------------------------------------------------------------
// IPlugin
//------------------------------------------------------------

static void DD_OnInit(void* self, const HostApi* host) {
	DDState* st = (DDState*)self;
	// 停止→起動では DLL が解放されず static の状態が残るので、表示まわりは全部初期化する
	st->host = host;
	st->panelId = -1;
	st->terminalId = -1;
	st->stallId = -1;
	st->storageId = -1;
	st->storDragging = false;
	st->held.active = false;
	st->stallDragging = false;
	st->checkStallPos = false;
	st->stallAnim.active = false;
	st->stallRt.nextCustomerMs = -1;
	st->crackSurfs.clear();
	st->crackFades.clear();
	st->checkPanelPos = false;
	st->hasLastClick = false;
	st->hasSelected = false;
	st->cardId = -1;
	DiveView::Forget(st);
	st->notice.clear();
	st->dir.clear();

	char dir[1024] = {};
	if (host->GetPluginDir && host->GetPluginDir(host->host, dir, (int)sizeof(dir)))
		st->dir = SaveFile::Widen(dir);

	// モヤに使う白い光の玉（色は描く時に掛ける）
	st->glowTex = host->LoadImage ? host->LoadImage(host->host, "assets\\glow.png") : 0;

	LoadCrackRules(st);
	LoadItems(st);
	LoadStallRules(st);
	LoadFonts(st);
	LoadStashSize(st);
	DiveView::LoadTimings(st);
	LoadAll(st);   // ここで時計も数え始める
	FixStorage(st);
	st->lastSaveMs = st->game.playMs;
	CrackSystem::EnsureSlots(st->game.cracks, st->crackRules);
	CrackSystem::ClampSchedule(st->game.cracks, st->crackRules, st->game.playMs);   // crack.json で間隔を縮めた時
	RebuildSpawnPoints(st);

	DesktopPanel::Show(st, st->settings.desktopVisible);
	st->quietSync = true;    // 起動した時に出す亀裂は、開く演出をしない
	CrackView::Sync(st);
	st->quietSync = false;
	host->RequestUpdateAfter(host->host, 0);
	DDLog(L"main", L"起動した");
}

static void DD_OnShutdown(void* self) {
	DDState* st = (DDState*)self;
	if (st->held.active) StorageView::Close(st);   // 掴んだまま終わる時は、元の場所へ戻してからセーブする
	DDSaveGame(st);
	// サーフェスは基盤が片付ける。IDだけ忘れる
	st->panelId = -1;
	st->stallId = -1;
	st->storageId = -1;
	st->terminalId = -1;
	st->crackSurfs.clear();
	st->crackFades.clear();
	st->cardId = -1;
	st->hasSelected = false;
	DiveView::Forget(st);   // 潜っている途中なら、次はその亀裂の前から（亀裂はまだ塞がっていない）
}

static void DD_OnUpdate(void* self, double deltaMs) {
	DDState* st = (DDState*)self;
	DDAdvanceTime(st);
	DiveView::Update(st, deltaMs);   // 全画面の間だけ毎フレーム（SetContinuous）。それ以外は何もしない

	// 亀裂：時間で生まれる（溢れたら一番古い物を上書き）
	const int born = CrackSystem::Advance(st->game.cracks, st->crackRules, st->game.playMs,
		(int)st->spawnPoints.size());
	if (born > 0) {
		CrackView::Sync(st);
		DDSaveGame(st);
		DDLog(L"desktop", L"亀裂が生まれた");
	}

	CrackView::UpdateSelection(st);
	CrackView::UpdateFades(st);
	Terminal::Update(st);
	DesktopPanel::Update(st);
	StallView::Update(st);
	StorageView::Update(st);
	st->flickerTick = (uint32_t)(st->game.playMs / 125);   // 見た目のコマは時間で進める（起こされ方に左右されない）

	// 自動セーブ（終了の処理が走らずに落ちた時も、失うのは最大30秒分）
	if (st->game.playMs - st->lastSaveMs >= kAutoSaveMs) DDSaveGame(st);

	const int ms = NextWakeMs(st);
	if (ms >= 0) st->host->RequestUpdateAfter(st->host->host, ms);
}

static void DD_OnDraw(void* self, int surfaceId, const DrawContext* dc) {
	DDState* st = (DDState*)self;
	if (surfaceId == kSurfDesktopPanel)   DesktopPanel::Draw(st, dc);
	else if (surfaceId == kSurfStall)     StallView::Draw(st, dc);
	else if (surfaceId == kSurfTerminal)  Terminal::Draw(st, dc);
	else if (surfaceId == kSurfStorage)   StorageView::Draw(st, dc);
	else if (surfaceId == kSurfDive || surfaceId == kSurfDiveFull) DiveView::Draw(st, dc);
	else if (surfaceId == kSurfCrackCard) CrackCard::Draw(st, dc);   // 2枚とも同じ絵（切り替えの継ぎ目を見せない）
	else if (CrackView::Owns(surfaceId))  CrackView::Draw(st, surfaceId, dc);
}

static int DD_OnHitTest(void* self, int surfaceId, const HitTestContext* hc) {
	DDState* st = (DDState*)self;
	if (CrackView::Owns(surfaceId)) return CrackView::HitTest(st, surfaceId, hc);
	if (surfaceId == kSurfStall) return StallView::HitTest(hc);
	return 1;   // 窓・端末・全画面・小窓は全体が不透明
}

static void DD_OnKey(void* self, int vk, int down) {
	DDState* st = (DDState*)self;
	if (vk == VK_LBUTTON && !down) {
		DesktopPanel::OnMouseUp(st);
		StallView::OnMouseUp(st);
		Terminal::OnMouseUp(st);
		StorageView::OnMouseUp(st);
	}
	// 端末とストレージの窓は一番手前なので先に見る（潜っている間にキーで開いた時も触れるように）。
	// どちらもカーソルの下で一番手前の時だけ受けるので、重なっていても片方だけが処理する
	if (vk == VK_LBUTTON && down && StorageView::OnMouseDown(st)) return;
	if (vk == VK_RBUTTON && down && StorageView::OnRightDown(st)) return;
	if (vk == VK_LBUTTON && down && Terminal::OnMouseDown(st)) return;
	if (DiveView::IsActive(st)) {
		DiveView::OnKey(st, vk, down != 0);
		return;
	}
	if (vk == VK_LBUTTON && down) {
		if (CrackCard::OnMouseDown(st)) return;      // 亀裂の小窓
		if (StallView::OnMouseDown(st)) return;      // 露店
		if (DesktopPanel::OnMouseDown(st)) return;   // ウィジェット（「端末」・掴んで動かす）
	}
	// 亀裂をダブルクリック → 選ぶ（広がって小窓が出る）→ もう一度ダブルクリックで、準備を飛ばして入る（慣れた人向けの近道）
	uint32_t id = 0;
	if (vk == VK_LBUTTON && down && CrackView::OnMouseDown(st, id)) {
		if (const Crack* c = CrackSystem::Find(st->game.cracks, id)) {
			if (CrackView::IsSelected(st, id)) DiveView::Begin(st, c, false);
			else CrackView::Select(st, id);
		}
	}
}

static void DD_OnHotkey(void* self, const char* id) {
	DDState* st = (DDState*)self;
	const std::string s = id ? id : "";

	if (s == "terminal") {
		Terminal::Toggle(st);
	}
	else if (s == "desktop") {
		st->settings.desktopVisible = !st->settings.desktopVisible;
		DesktopPanel::Show(st, st->settings.desktopVisible);
		DDSaveSettings(st);
	}
	else if (s == "cracks") {
		st->settings.cracksVisible = !st->settings.cracksVisible;
		CrackView::Sync(st);
		DDSaveSettings(st);
	}
	else if (s == "dive_front") {
		DiveView::BringBack(st);
	}
	else if (s == "debug_reset") {
		// セーブを消して最初から。表示の設定と、壊れたセーブの記録は残す
		if (!st->dir.empty()) SaveFile::Remove(SavePath(st));
		CrackView::Deselect(st);
		StorageView::Close(st);
		NewGame(st);
		st->lastSaveMs = 0;
		CrackSystem::EnsureSlots(st->game.cracks, st->crackRules);
		RebuildSpawnPoints(st);
		CrackView::Sync(st);
		st->notice = "セーブを消しました";
		DDLog(L"debug", L"セーブを消した");
	}
	else if (s == "debug_money") {
		DDAdvanceTime(st);
		st->game.money = (st->game.money > INT_MAX - 100) ? INT_MAX : st->game.money + 100;
		DDSaveGame(st);
	}
	else if (s == "debug_crack") {
		// 今すぐ1つ生やす（時間で生まれる予定は変えない）
		DDAdvanceTime(st);
		CrackSystem::SpawnAt(st->game.cracks, st->crackRules, st->game.playMs, (int)st->spawnPoints.size());
		CrackView::Sync(st);
		DDSaveGame(st);
		DDLog(L"debug", L"亀裂を出した");
	}
	else if (s == "debug_soon") {
		// 次の亀裂を3秒後にする。時間で生まれる流れ（Advance）そのものを確かめるため
		DDAdvanceTime(st);
		st->game.cracks.nextSpawnMs = st->game.playMs + 3000;
		DDSaveGame(st);
		DDLog(L"debug", L"次の亀裂を3秒後にした");
	}
	else if (s == "debug_haul") {
		StorageView::DebugHaul(st);   // 回収物を少し入れて、ストレージの窓を開く（潜らずに詰める確認）
	}
	else if (s == "debug_customer") {
		StallView::CustomerNow(st);   // 露店を出している時、次の客をすぐ来させる
	}
	else if (s == "debug_dive") {
		// 入る演出を確認する。出ている亀裂があればその場所から、無ければ画面の真ん中の仮の亀裂で。
		// 亀裂は消さず、部屋を少し見せて自動で戻る
		const Crack* c = nullptr;
		for (const CrackSurface& cs : st->crackSurfs)
			if ((c = CrackSystem::Find(st->game.cracks, cs.crackId)) != nullptr) break;
		DiveView::Begin(st, c, true);
	}
	// ホットキーで起こされた後に描き直される（onEvent）。次に起きる時刻は OnUpdate で決め直す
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
