// ============================================================
//  SniperPlugin（スナイパー）— ホットキーで呼び出す単発の遊び
//
//  ・既定では停止したまま置いておき、Ctrl+Alt+K で起動する（停止中でも
//    ホットキーを受けるので、常駐しているのはホストだけで済む）。
//    もう一度押すと自分から停止を申し出て、常駐から降りる。
//  ・右クリック押しっぱなしで覗く。覗いている間だけ画面を暗くし、
//    カーソルの周りを抜いて自前の照準を描く（システムのカーソルは消す）。
//    右・中クリックは基盤に専有を頼み、どこで押しても下のアプリへは渡さない。
//  ・覗いていない間はクリックを素通しにする（いつも通り左クリックでアプリを触れる）。
//  ・起動したらリロード音を鳴らして、構えたことを音でも知らせる。
//  ・覗いている時の左クリックで発砲。リロードは中クリック（撃ち切った時は自動）。
//  ・撃った跡を眺められるよう、覗きを解くと暗幕も照準も消える。残弾の表示は覗いている間も出す。
//
//  OSのAPIは一切呼ばない。使うのは Plugin.h の窓口と sdk の共有ヘッダだけ。
// ============================================================
#include "Plugin.h"
#include "InputState.h"
#include <vector>
#include <cstdlib>
#include <cstdio>

namespace {
	const int kSurface = 0;        // このDLLの中でのサーフェス番号

	// --- 覗き ---
	const int   kHole = 125;       // 覗き穴の一辺。暗幕をここだけ抜く
	const float kDim = 0.72f;      // 暗幕の濃さ

	// --- 弾薬 ---
	const int kMagSize = 10;
	const double kReloadMs = 900.0;   // リロードにかかる時間（この間は撃てない）

	// --- 弾痕 ---
	const int kHoleSize = 96;
	const int kSpriteCols = 4;     // スプライトシートの列
	const int kSpriteRows = 2;     // 行（4x2＝8コマ。回転8方向を焼き込んだ8コマから）
	const int kFrames = kSpriteCols * kSpriteRows;

	// 寿命の三段構え。撃ち続けても画面が穴だらけのまま残らないようにする。
	const int    kMaxHoles = 40;       // これを超えたら古いものから即消す
	const int    kSoftHoles = 20;      // ここまでは長生き
	const double kLongLifeMs = 10000.0;
	const double kShortLifeMs = 2000.0;

	// --- 反動 ---
	// 実カーソルは動かさない。描画上の照準だけを蹴り上げて、時間で戻す。
	// カーソルを動かす窓口を持つと、ユーザーの操作をDLLが奪えてしまうため。
	const float kKickUp = 65.0f;       // 縦の蹴り上げ量
	const float kKickSide = 25.0f;      // 横の振れ幅（縦より小さく、左右ランダム）
	const double kRecoilTau = 140.0;   // 戻りの速さ（ミリ秒）

	// --- 音 ---
	const double kShellDelayMs = 300.0;   // 発砲から薬莢が落ちるまで

	// -1.0〜1.0 の乱数
	float Rand11() { return (float)rand() / (float)RAND_MAX * 2.0f - 1.0f; }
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

	int  holeSprite = 0;    // 弾痕のスプライトシート
	int  seShot = 0, seReload = 0, seShell = 0;

	bool aiming = false;        // 右クリックで覗いているか
	int  ammo = kMagSize;
	double reloadMs = 0.0;      // リロードの残り時間（0=していない）

	int   cursorX = 0, cursorY = 0;
	float recoilX = 0.0f, recoilY = 0.0f;   // 照準のずれ（描画のみ）

	std::vector<double> pendingShells;      // 薬莢音までの残り時間
	std::vector<BulletHole> holes;

	// 照準の位置＝カーソル＋反動
	int AimX() const { return cursorX + (int)recoilX; }
	int AimY() const { return cursorY + (int)recoilY; }
};

// --- 動作 -------------------------------------------------------------

static void Sniper_SetAim(SniperState* st, bool on) {
	if (st->aiming == on) return;
	st->aiming = on;

	// 覗いている間はシステムのカーソルを消す（自前の照準と二重に出さない）。
	// 消したまま止まっても基盤が戻してくれる。
	if (st->host->input->SetCursorVisible)
		st->host->input->SetCursorVisible(st->host->host, on ? 0 : 1);

	if (!on) { st->recoilX = st->recoilY = 0.0f; }
}

static void Sniper_Shoot(SniperState* st) {
	if (st->ammo <= 0) return;
	st->ammo--;

	BulletHole h;
	h.x = st->AimX();
	h.y = st->AimY();
	h.frame = rand() % kFrames;          // 回転8方向を焼き込んだ8コマから

	// 枚数が増えるほど短命にする。撃ちまくった時に古い跡が流れていく。
	h.lifeMs = ((int)st->holes.size() < kSoftHoles) ? kLongLifeMs : kShortLifeMs;
	st->holes.push_back(h);

	while ((int)st->holes.size() > kMaxHoles)
		st->holes.erase(st->holes.begin());

	// 反動。縦に蹴り上げ、横は小さめに左右どちらかへ振れる。
	st->recoilY -= kKickUp;
	st->recoilX += kKickSide * Rand11();

	if (st->seShot > 0 && st->host->audio->PlaySE)
		st->host->audio->PlaySE(st->host->host, st->seShot);
	st->pendingShells.push_back(kShellDelayMs);   // 薬莢は少し遅れて落ちる
}

// リロードを始める（満タン・リロード中なら何もしない）。弾は時間が経ってから戻る
static void Sniper_BeginReload(SniperState* st) {
	if (st->ammo >= kMagSize || st->reloadMs > 0.0) return;
	st->reloadMs = kReloadMs;
	if (st->seReload > 0 && st->host->audio->PlaySE)
		st->host->audio->PlaySE(st->host->host, st->seReload);
}

static void Sniper_UpdateReload(SniperState* st, double deltaMs) {
	if (st->reloadMs <= 0.0) return;
	st->reloadMs -= deltaMs;
	if (st->reloadMs <= 0.0) { st->reloadMs = 0.0; st->ammo = kMagSize; }
}

// --- コールバック -----------------------------------------------------

// 起動＝道具を構えた状態。停止＝片付ける。表示の有無をDLL側で二重に持たない
// （「動いているが見えない」を作らず、基盤の起動／停止の軸にそのまま乗せる）。
static void Sniper_OnInit(void* self, const HostApi* host) {
	SniperState* st = (SniperState*)self;
	st->host = host;
	st->holes.clear();
	st->pendingShells.clear();
	st->aiming = false;
	st->ammo = kMagSize;
	st->reloadMs = 0.0;
	st->recoilX = st->recoilY = 0.0f;

	// 画面サイズは基盤に聞く（ベタ書きすると覆えない帯が出る）
	if (host->surface->GetScreenSize)
		host->surface->GetScreenSize(host->host, &st->screenW, &st->screenH);
	if (st->screenW <= 0) st->screenW = 1920;
	if (st->screenH <= 0) st->screenH = 1080;

	st->hostSurfaceId = host->surface->CreateSurface(host->host, kSurface,
		Placement{ Anchor::TopLeft, 0, 0, st->screenW, st->screenH });

	// 基盤のドラッグで動かされると画面とずれる。位置は固定。
	if (host->surface->SetDraggable)
		host->surface->SetDraggable(host->host, st->hostSurfaceId, 0);

	// 素材はこのDLLのフォルダ基準。無ければ 0 のままで、描く側が図形で代替する。
	if (host->asset->LoadSprite)
		st->holeSprite = host->asset->LoadSprite(host->host, "assets\\bullet_holes.png",
			kSpriteCols, kSpriteRows);
	if (host->audio->LoadSound) {
		st->seShot = host->audio->LoadSound(host->host, "assets\\shot.wav");
		st->seReload = host->audio->LoadSound(host->host, "assets\\reload.wav");
		st->seShell = host->audio->LoadSound(host->host, "assets\\shell.wav");
	}

	// 右クリックは覗き、中クリックはリロード専用にする（覗いていない間もクリックを素通しにできるように）
	if (host->input->ClaimMouseButton) {
		host->input->ClaimMouseButton(host->host, VK_RBUTTON, 1);
		host->input->ClaimMouseButton(host->host, VK_MBUTTON, 1);
	}

	// 構えた合図
	if (st->seReload > 0 && host->audio->PlaySE) host->audio->PlaySE(host->host, st->seReload);
}

// 停止された。サーフェスは基盤が片付けるので、持っている物を捨てるだけ。
// カーソルも戻す（基盤側にも保険はあるが、消した本人が戻すのが筋）。
static void Sniper_OnShutdown(void* self) {
	SniperState* st = (SniperState*)self;
	if (st->aiming && st->host->input->SetCursorVisible)
		st->host->input->SetCursorVisible(st->host->host, 1);
	if (st->host->input->ClaimMouseButton) {
		st->host->input->ClaimMouseButton(st->host->host, VK_RBUTTON, 0);
		st->host->input->ClaimMouseButton(st->host->host, VK_MBUTTON, 0);
	}
	st->aiming = false;
	st->holes.clear();
	st->pendingShells.clear();
	st->hostSurfaceId = 0;
}

// 動いている間に同じキーが来た＝終わりたい、ということ。
// 停止中に押された時は基盤が起動するだけで、ここへは来ない。
static void Sniper_OnHotkey(void* self, const char* id) {
	SniperState* st = (SniperState*)self;
	if (!id) return;
	if (st->host->system->RequestStop) st->host->system->RequestStop(st->host->host);
}

static void Sniper_OnKey(void* self, int vk, int down) {
	SniperState* st = (SniperState*)self;
	st->input.OnKey(vk, down != 0);
}

static void Sniper_OnUpdate(void* self, double deltaMs) {
	SniperState* st = (SniperState*)self;

	// カーソル位置は基盤に聞く。全画面サーフェスなのでローカル座標＝画面座標。
	if (st->host->input->GetCursorLocal)
		st->host->input->GetCursorLocal(st->host->host, st->hostSurfaceId,
			&st->cursorX, &st->cursorY);

	// 覗き（右クリック押しっぱなし）
	Sniper_SetAim(st, st->input.IsDown(VK_RBUTTON));

	// 中クリックでリロード（覗いていてもいなくても。弾が減っている時だけ）
	if (st->input.IsPressed(VK_MBUTTON)) Sniper_BeginReload(st);

	// 発砲は覗いている時だけ。撃ち切ったら自動でリロード（その間は撃てない）
	if (st->input.IsPressed(VK_LBUTTON) && st->aiming && st->ammo > 0 && st->reloadMs <= 0.0) {
		Sniper_Shoot(st);
		if (st->ammo == 0) Sniper_BeginReload(st);
	}
	Sniper_UpdateReload(st, deltaMs);
	// リロードの進み具合を描くため、終わるまで起こしてもらう
	if (st->reloadMs > 0.0 && st->host->time->RequestUpdateAfter) st->host->time->RequestUpdateAfter(st->host->host, 16);

	// 反動の戻り。1フレームぶんの割合で0へ寄せる（フレーム落ちしても破綻しない）。
	{
		float k = (float)(deltaMs / kRecoilTau);
		if (k > 1.0f) k = 1.0f;
		st->recoilX -= st->recoilX * k;
		st->recoilY -= st->recoilY * k;
	}

	// 薬莢音。発砲から少し遅れて鳴らす（同時に重なっても切れない）。
	for (size_t i = 0; i < st->pendingShells.size(); ) {
		st->pendingShells[i] -= deltaMs;
		if (st->pendingShells[i] <= 0.0) {
			if (st->seShell > 0 && st->host->audio->PlaySE)
				st->host->audio->PlaySE(st->host->host, st->seShell);
			st->pendingShells.erase(st->pendingShells.begin() + i);
		}
		else ++i;
	}

	// 弾痕の寿命
	for (size_t i = 0; i < st->holes.size(); ) {
		st->holes[i].lifeMs -= deltaMs;
		if (st->holes[i].lifeMs <= 0.0) st->holes.erase(st->holes.begin() + i);
		else ++i;
	}

	// 瞬間フラグはフレーム末で落とす（判定を読んだ後に呼ぶ）
	st->input.Update(deltaMs);
}

// --- 描画 -------------------------------------------------------------

namespace {
	void Bar(const DrawContext* dc, int x, int y, int w, int h,
		float r, float g, float b, float a) {
		dc->FillRect(dc->impl, RECT{ x, y, x + w, y + h }, r, g, b, a);
	}

	// スコープのレティクル。実物はガラスに刻まれた固定の像なので、反動で
	// 形は変えない（照準そのものが銃ごと動く）。中心から伸びる十字と、
	// ミルドット風の目盛を左右・上下に刻む。
	void DrawReticle(const DrawContext* dc, int cx, int cy) {
		const float r = 0.92f, g = 0.96f, b = 0.88f, a = 0.9f;
		const int h = kHole / 2;

		// 太い十字。中心付近は目盛に譲るため、外側だけ太くする。
		// 寸法は覗き穴から割り出す。穴の大きさを変えても形が崩れないように。
		const int inner = h * 2 / 3;          // 目盛を刻む範囲
		Bar(dc, cx - h, cy - 1, h - inner, 2, r, g, b, a);      // 左
		Bar(dc, cx + inner, cy - 1, h - inner, 2, r, g, b, a);  // 右
		Bar(dc, cx - 1, cy - h, 2, h - inner, r, g, b, a);      // 上
		Bar(dc, cx - 1, cy + inner, 2, h - inner, r, g, b, a);  // 下

		// 中心を貫く細い線（目盛の基準線）
		Bar(dc, cx - inner, cy, inner * 2, 1, r, g, b, a * 0.9f);
		Bar(dc, cx, cy - inner, 1, inner * 2, r, g, b, a * 0.9f);

		// 目盛。中心から等間隔に刻み、5本ごとに長くする。
		const int step = (inner / 7 > 4) ? inner / 7 : 4;
		for (int i = 1; i * step <= inner - step / 2; ++i) {
			const int d = i * step;
			const int len = (i % 5 == 0) ? 11 : 6;
			Bar(dc, cx - d, cy - len / 2, 1, len, r, g, b, a);   // 横線上の目盛
			Bar(dc, cx + d, cy - len / 2, 1, len, r, g, b, a);
			Bar(dc, cx - len / 2, cy - d, len, 1, r, g, b, a);   // 縦線上の目盛
			Bar(dc, cx - len / 2, cy + d, len, 1, r, g, b, a);
		}

		// 覗き穴の四隅。枠を全部描かず角だけにして、視界を塞がない。
		const int c = h / 3, th = 2;
		const int l = cx - h, rr = cx + h, t = cy - h, bm = cy + h;
		const float ca = 0.7f;
		Bar(dc, l, t, c, th, r, g, b, ca);        Bar(dc, l, t, th, c, r, g, b, ca);
		Bar(dc, rr - c, t, c, th, r, g, b, ca);   Bar(dc, rr - th, t, th, c, r, g, b, ca);
		Bar(dc, l, bm - th, c, th, r, g, b, ca);  Bar(dc, l, bm - c, th, c, r, g, b, ca);
		Bar(dc, rr - c, bm - th, c, th, r, g, b, ca);
		Bar(dc, rr - th, bm - c, th, c, r, g, b, ca);
	}

	// 四隅の角枠と、画面下中央の残弾。覗いている間も出す（残弾を見ながら撃てるように）。
	// 完全に透明だと起動しているか分からないので、枠だけ置いておく。
	//   reload  … リロードの進み具合（0〜1。リロードしていなければ負）
	//   keyText … しまうキーの表示（空なら出さない）
	void DrawHud(const DrawContext* dc, int ammo, float reload, const char* keyText) {
		const int W = dc->width, H = dc->height;
		const float r = 0.95f, g = 0.98f, b = 0.90f;

		// 四隅の角
		{
			const int mx = 20;    // 左右の余白（小さいほど端へ寄る）
			const int my = 20;    // 上下の余白
			const int c =  75;    // 角の腕の長さ
			const int th = 3;
			const float a = 0.55f;
			Bar(dc, mx, my, c, th, r, g, b, a);
			Bar(dc, mx, my, th, c, r, g, b, a);
			Bar(dc, W - mx - c, my, c, th, r, g, b, a);
			Bar(dc, W - mx - th, my, th, c, r, g, b, a);
			Bar(dc, mx, H - my - th, c, th, r, g, b, a);
			Bar(dc, mx, H - my - c, th, c, r, g, b, a);
			Bar(dc, W - mx - c, H - my - th, c, th, r, g, b, a);
			Bar(dc, W - mx - th, H - my - c, th, c, r, g, b, a);
		}

		// 残弾は下中央。タスクバーに被らないよう十分に上げる。
		const int baseY = H - 100;
		const int cx = W / 2;

		// 下地の横線。中央を空けて左右に伸ばし、両端を少し立ち上げる
		// （囲まずに「ここが情報の場所」とだけ示す）。
		{
			const int halfGap = 130, len = 240, th = 2, cap = 10;
			const float a = 0.45f;
			Bar(dc, cx - halfGap - len, baseY, len, th, r, g, b, a);
			Bar(dc, cx + halfGap, baseY, len, th, r, g, b, a);
			Bar(dc, cx - halfGap - len, baseY - cap, th, cap, r, g, b, a);
			Bar(dc, cx + halfGap + len - th, baseY - cap, th, cap, r, g, b, a);
		}

		// 残弾を縦棒で並べる。撃つと右から減る。
		{
			const int bw = 6, bh = 22, sp = 5;
			const int total = kMagSize * (bw + sp) - sp;
			const int x0 = cx - total / 2, y0 = baseY - 12 - bh;
			for (int i = 0; i < kMagSize; ++i) {
				const bool live = (i < ammo);
				Bar(dc, x0 + i * (bw + sp), y0, bw, bh, r, g, b, live ? 0.8f : 0.15f);
			}
			// リロード中は、弾の下に進み具合の線を伸ばす
			if (reload >= 0.0f)
				Bar(dc, x0, y0 + bh + 4, (int)(total * reload), 2, r, g, b, 0.8f);
			if (dc->DrawText) {
				char buf[32];
				if (reload >= 0.0f) sprintf_s(buf, "RELOAD");
				else                sprintf_s(buf, "%d / %d", ammo, kMagSize);
				const int tw = dc->TextWidth ? dc->TextWidth(dc->impl, buf) : 40;
				dc->DrawText(dc->impl, buf, cx - tw / 2, y0 - 26);
			}
		}

		// 下地の線のすぐ下に、しまうキーを薄く出す（出しっぱなしでも、やめ方がすぐ分かるように）
		if (keyText && keyText[0] && dc->DrawText) {
			char buf[96];
			sprintf_s(buf, "%s  Close", keyText);
			const int tw = dc->TextWidth ? dc->TextWidth(dc->impl, buf) : 80;
			if (dc->DrawTextColor) dc->DrawTextColor(dc->impl, buf, cx - tw / 2, baseY + 8, r, g, b, 0.5f);
			else                   dc->DrawText(dc->impl, buf, cx - tw / 2, baseY + 8);
		}
	}
}

static void Sniper_OnDraw(void* self, int surfaceId, const DrawContext* dc) {
	SniperState* st = (SniperState*)self;
	if (surfaceId != kSurface) return;

	if (st->aiming) {
		const int cx = st->AimX(), cy = st->AimY();
		const int half = kHole / 2;
		const int l = cx - half, r = cx + half, t = cy - half, b = cy + half;

		// 暗幕。覗き穴のぶんだけ4枚に分けて塗り、真ん中は塗らない。
		// 「穴の空いた1枚」を作るより、塗らない場所を残すほうが安い。
		dc->FillRect(dc->impl, RECT{ 0, 0, dc->width, t }, 0, 0, 0, kDim);
		dc->FillRect(dc->impl, RECT{ 0, b, dc->width, dc->height }, 0, 0, 0, kDim);
		dc->FillRect(dc->impl, RECT{ 0, t, l, b }, 0, 0, 0, kDim);
		dc->FillRect(dc->impl, RECT{ r, t, dc->width, b }, 0, 0, 0, kDim);
	}

	// 弾痕。覗いていてもいなくても見える（撃った跡を眺めるのが目的なので）。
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
		for (const BulletHole& h : st->holes)
			dc->FillRect(dc->impl, RECT{ h.x - 8, h.y - 8, h.x + 8, h.y + 8 },
				0.1f, 0.1f, 0.1f, 0.9f);
	}

	if (st->aiming) DrawReticle(dc, st->AimX(), st->AimY());
	const float reload = (st->reloadMs > 0.0) ? (float)(1.0 - st->reloadMs / kReloadMs) : -1.0f;
	// キーは設定で変えられるので、描くたびに今の割り当てを聞く（割り当てが無ければ出さない）
	char keyText[64] = {};
	if (st->host->system->GetHotkeyText)
		st->host->system->GetHotkeyText(st->host->host, "SniperPlugin", "toggle", keyText, (int)sizeof(keyText));
	DrawHud(dc, st->ammo, reload, keyText);
}

// 覗いている間だけ画面全体のクリックを拾う（撃っている最中に下のアプリが反応しないように）。
// 覗いていない間は素通し。右クリックは専有しているので、素通しでも覗ける
static int Sniper_OnHitTest(void* self, int surfaceId, const HitTestContext* hc) {
	const SniperState* st = (const SniperState*)self;
	return (surfaceId == kSurface && st->aiming) ? 1 : 0;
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

// sdkのverを答える。ホストはこれを見て、合わないDLLは読み込まない。
extern "C" __declspec(dllexport)
unsigned int MemeStickerSdkVersion() { return MEMESTICKER_SDK_VERSION; }

// 開発版でビルドした時だけ、開発版の印を付ける（Plugin.h の MEMESTICKER_DEV_MARK）
MEMESTICKER_DEV_MARK
