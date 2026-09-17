// ============================================================
//  SniperPlugin（スナイパー）— ホットキーで一瞬だけ出す遊び
//
//  ・既定では停止したまま置いておき、Ctrl+Alt+K で起動する（停止中でも
//    ホットキーを受けるので、常駐しているのはホストだけで済む）。
//    もう一度押すと自分から停止を申し出て、常駐から降りる。
//  ・出ている間は画面全体を暗くし、カーソルの周りだけスコープで抜く。
//  ・左クリックで弾痕を撃ち込む。終了はホットキーをもう一度押す。
//  ・停止すればサーフェスもろとも片付く（無駄なヒットテストを残さない）。
//
//  OSのAPIは一切呼ばない。使うのは Plugin.h の窓口と sdk の共有ヘッダだけ。
// ============================================================
#include "Plugin.h"
#include "InputState.h"
#include <vector>
#include <cstdlib>

namespace {
	const int kSurface = 0;        // このDLLの中でのサーフェス番号

	// --- スコープ ---
	const int kScopeSize = 260;    // スコープ画像の一辺（正方形）
	const int kHole = 150;         // 覗き穴の一辺。暗幕をここだけ抜く

	// --- 弾痕 ---
	const int kHoleSize = 64;      // 弾痕1個の大きさ
	const int kSpriteCols = 4;     // スプライトシートの列
	const int kSpriteRows = 2;     // 同じく行（4x2＝8コマ。形2種×90度回転4方向）
	const int kFrames = kSpriteCols * kSpriteRows;

	// 寿命の三段構え。撃ち続けても画面が穴だらけのまま残らないようにする。
	const int    kMaxHoles = 24;       // これを超えたら古いものから即消す
	const int    kSoftHoles = 12;      // ここまでは長生き
	const double kLongLifeMs = 6000.0;
	const double kShortLifeMs = 1500.0;

	// 暗幕の濃さ
	const float kDim = 0.72f;
}

struct BulletHole {
	int    x = 0, y = 0;    // 中心のスクリーン座標
	int    frame = 0;       // どのコマか
	double lifeMs = 0.0;    // 残り
};

struct SniperState {
	const HostApi* host = nullptr;
	InputState input;

	int  hostSurfaceId = 0;
	int  screenW = 0, screenH = 0;

	int  scopeTex = 0;          // スコープ画像（無ければ図形で代替）
	int  holeSprite = 0;        // 弾痕のスプライトシート
	int  seShot = 0;            // 発砲音（任意）

	int  cursorX = 0, cursorY = 0;
	std::vector<BulletHole> holes;
};

// --- 撃つ -------------------------------------------------------------

static void Sniper_Shoot(SniperState* st) {
	BulletHole h;
	h.x = st->cursorX;
	h.y = st->cursorY;
	h.frame = rand() % kFrames;          // 形2種×回転4方向を焼き込んだ8コマから

	// 枚数が増えるほど短命にする。撃ちまくった時に古い跡が流れていく。
	h.lifeMs = ((int)st->holes.size() < kSoftHoles) ? kLongLifeMs : kShortLifeMs;
	st->holes.push_back(h);

	// 上限を超えたぶんは寿命を待たずに消す（際限なく増やさない）
	while ((int)st->holes.size() > kMaxHoles)
		st->holes.erase(st->holes.begin());

	if (st->seShot > 0 && st->host->PlaySE)
		st->host->PlaySE(st->host->host, st->seShot);
}

// --- コールバック -----------------------------------------------------

// 起動＝スコープを出す。停止＝片付ける。表示の有無をDLL側で二重に持たない
// （「動いているが見えない」を作らず、基盤の起動／停止の軸にそのまま乗せる）。
static void Sniper_OnInit(void* self, const HostApi* host) {
	SniperState* st = (SniperState*)self;
	st->host = host;
	st->holes.clear();

	// 画面サイズは基盤に聞く（ベタ書きすると覆えない帯が出る）
	if (host->GetScreenSize)
		host->GetScreenSize(host->host, &st->screenW, &st->screenH);
	if (st->screenW <= 0) st->screenW = 1920;
	if (st->screenH <= 0) st->screenH = 1080;

	st->hostSurfaceId = host->CreateSurface(host->host, kSurface,
		Placement{ Anchor::TopLeft, 0, 0, st->screenW, st->screenH });

	// 基盤のドラッグで動かされると画面とずれる。位置は固定。
	if (host->SetDraggable)
		host->SetDraggable(host->host, st->hostSurfaceId, 0);

	// 素材はこのDLLのフォルダ基準。無ければ 0 のままで、描く側が図形で代替する。
	if (host->LoadImage)
		st->scopeTex = host->LoadImage(host->host, "assets\\scope.png");
	if (host->LoadSprite)
		st->holeSprite = host->LoadSprite(host->host, "assets\\bullet_holes.png",
			kSpriteCols, kSpriteRows);
	if (host->LoadSound)
		st->seShot = host->LoadSound(host->host, "assets\\shot.wav");
}

// 停止された。サーフェスは基盤が片付けるので、持っている物を捨てるだけ。
static void Sniper_OnShutdown(void* self) {
	SniperState* st = (SniperState*)self;
	st->holes.clear();
	st->hostSurfaceId = 0;
}

// 動いている間に同じキーが来た＝終わりたい、ということ。
// 停止中に押された時は基盤が起動するだけで、ここへは来ない。
static void Sniper_OnHotkey(void* self, const char* id) {
	SniperState* st = (SniperState*)self;
	if (!id) return;
	if (st->host->RequestStop) st->host->RequestStop(st->host->host);
}

static void Sniper_OnKey(void* self, int vk, int down) {
	SniperState* st = (SniperState*)self;
	st->input.OnKey(vk, down != 0);
}

static void Sniper_OnUpdate(void* self, double deltaMs) {
	SniperState* st = (SniperState*)self;

	// カーソル位置は基盤に聞く。全画面サーフェスなのでローカル座標＝画面座標。
	if (st->host->GetCursorLocal)
		st->host->GetCursorLocal(st->host->host, st->hostSurfaceId,
			&st->cursorX, &st->cursorY);

	if (st->input.IsPressed(VK_LBUTTON)) Sniper_Shoot(st);

	// 寿命を減らして、尽きたものを消す
	for (size_t i = 0; i < st->holes.size(); ) {
		st->holes[i].lifeMs -= deltaMs;
		if (st->holes[i].lifeMs <= 0.0) st->holes.erase(st->holes.begin() + i);
		else ++i;
	}

	// 瞬間フラグはフレーム末で落とす（判定を読んだ後に呼ぶ）
	st->input.Update(deltaMs);
}

static void Sniper_OnDraw(void* self, int surfaceId, const DrawContext* dc) {
	SniperState* st = (SniperState*)self;
	if (surfaceId != kSurface) return;

	const int cx = st->cursorX;
	const int cy = st->cursorY;
	const int half = kHole / 2;

	// 暗幕。覗き穴のぶんだけ4枚に分けて塗り、真ん中は塗らない。
	// 「穴の空いた1枚」を作るより、塗らない場所を残すほうが安い。
	const int l = cx - half, r = cx + half;
	const int t = cy - half, b = cy + half;
	dc->FillRect(dc->impl, RECT{ 0, 0, dc->width, t }, 0, 0, 0, kDim);                 // 上
	dc->FillRect(dc->impl, RECT{ 0, b, dc->width, dc->height }, 0, 0, 0, kDim);        // 下
	dc->FillRect(dc->impl, RECT{ 0, t, l, b }, 0, 0, 0, kDim);                         // 左
	dc->FillRect(dc->impl, RECT{ r, t, dc->width, b }, 0, 0, 0, kDim);                 // 右

	// 弾痕は暗幕より手前。穴の中でも外でも見える。
	if (st->holeSprite > 0 && dc->DrawImage) {
		for (const BulletHole& h : st->holes) {
			dc->DrawImage(dc->impl,
				Placement{ Anchor::TopLeft, h.x - kHoleSize / 2, h.y - kHoleSize / 2,
						   kHoleSize, kHoleSize },
				st->holeSprite, h.frame);
		}
	}
	else {
		// 素材が無い時の代替。動作確認はこれでできる。
		for (const BulletHole& h : st->holes) {
			dc->FillRect(dc->impl,
				RECT{ h.x - 8, h.y - 8, h.x + 8, h.y + 8 }, 0.1f, 0.1f, 0.1f, 0.9f);
		}
	}

	// スコープ。画像が無ければ覗き穴のふちを線で示す。
	if (st->scopeTex > 0 && dc->DrawImage) {
		dc->DrawImage(dc->impl,
			Placement{ Anchor::TopLeft, cx - kScopeSize / 2, cy - kScopeSize / 2,
					   kScopeSize, kScopeSize },
			st->scopeTex, 0);
	}
	else {
		const float g = 0.9f;
		dc->FillRect(dc->impl, RECT{ l, t, r, t + 2 }, g, g, g, 0.8f);
		dc->FillRect(dc->impl, RECT{ l, b - 2, r, b }, g, g, g, 0.8f);
		dc->FillRect(dc->impl, RECT{ l, t, l + 2, b }, g, g, g, 0.8f);
		dc->FillRect(dc->impl, RECT{ r - 2, t, r, b }, g, g, g, 0.8f);
		dc->FillRect(dc->impl, RECT{ cx - 10, cy, cx + 10, cy + 1 }, g, g, g, 0.8f);
		dc->FillRect(dc->impl, RECT{ cx, cy - 10, cx + 1, cy + 10 }, g, g, g, 0.8f);
	}
}

// 動いている間は画面全体のクリックを奪う（狙いを定めている最中に
// 下のアプリが反応しないように）。停止していればそもそも面が無い。
static int Sniper_OnHitTest(void* self, int surfaceId, const HitTestContext* hc) {
	return (surfaceId == kSurface) ? 1 : 0;
}

extern "C" __declspec(dllexport)
int MemeStickerCreatePlugin(IPlugin* out) {
	static SniperState state;
	out->self = &state;
	out->OnInit = Sniper_OnInit;
	out->OnShutdown = Sniper_OnShutdown;
	out->OnUpdate = Sniper_OnUpdate;
	out->OnDraw = Sniper_OnDraw;
	out->OnHitTest = Sniper_OnHitTest;
	out->OnKey = Sniper_OnKey;
	out->OnHotkey = Sniper_OnHotkey;
	out->QueryInterface = nullptr;
	return 0;
}
