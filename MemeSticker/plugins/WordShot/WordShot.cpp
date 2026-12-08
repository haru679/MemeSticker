// ============================================================
//  WordShot（移植ゲームDLL）— タイピング×ボスラッシュ
//  1年次作品を MemeSticker 基盤に移植・リファクタしたもの。
//
//  ・全面透過サーフェス1枚。ステージ・プレイヤー・ボス・文字を全部この中で
//    DLLが描画＆判定する（サーフェス同士の当たり判定を避ける）。
//  ・基盤に動かされないよう SetDraggable(false)。位置はDLL内で完結。
//  ・入力は InputState（基盤の生キーから構築）。
//  ・タイピングは文字列比較（旧作の画像切替はやめ、DrawTextで表示）。
//  ・ボスは棒立ち（AIは後）。タイピングで単語を打ち切るとボスHPが減る。
//
// ============================================================
#include "Plugin.h"
#include "InputState.h"
#include <vector>
#include <string>

namespace {
	const int kStage = 0;   // 全面ステージのサーフェス番号

	// ステージの世界座標の広さ（旧作の 1280x720 をそのまま使う）。
	const int kWorldW = 1280;
	const int kWorldH = 720;

	// ステージ全体を画面上のどこに置くか（左上に他サーフェスが密集するため右下寄せ）。
	// 世界座標（物理・当たり判定）はそのままで、表示とヒットテストだけこの分ずらす。
	// 画面から はみ出さないよう、実際の画面サイズから決める（後で Init が入れる）。
	int gOriginX = 0;
	int gOriginY = 0;

	// 右下寄せの理想値。画面が狭ければ収まる位置まで戻す。
	const int kOriginWantX = 600;
	const int kOriginWantY = 350;

	// --- プレイエリア（旧作の座標を踏襲。1280x720想定の中の矩形）---
	const int kLeftWall  = 160;
	const int kRightWall = 1120;
	const int kCeiling   = 90;
	const int kFloor     = 630;

	// --- プレイヤー ---
	const int kPPixel = 32;              // プレイヤーの当たり判定の大きさ
	const int kPDrawW = 48;              // 見た目の大きさ（判定より少し大きく見せる）
	const int kPDrawH = 48;
	const float kGravity = 0.5f;
	const float kMinJump = -3.0f;        // 最小ジャンプ初速
	const float kMaxJump = -3.5f;        // 最大ジャンプ初速
	const int   kMaxJumpTime = 15;       // 長押しでジャンプが伸びる最大フレーム
	const int   kMoveSpeed = 5;

	// --- ボス ---
	const int kBossW = 150, kBossH = 240;
	const int kBossInitHP = 10;

	// --- 足場（旧作の配置）---
	struct Platform { int x, y; };
	const Platform kPlatforms[] = {
		{240,540},{240,450},{240,360},{840,540},{840,450},{840,360},
	};
	const int kPlatformCount = 6;
	const int kPlatformW = 192;   // 足場の横幅（旧作の判定幅）

	// --- 単語（ローマ字＝打つ文字 / 日本語＝表示）---
	struct Word { const char* romaji; const char* jp; };
	const Word kWords[] = {
		{ "syamojineko", "しゃもじねこ" },	// しゃもじねこ
		{ "nekojarashi", "ねこじゃらし" },	// ねこじゃらし
		{ "matatabi",    "またたび" },		// またたび
		{ "meshi",       "めし" },			// めし
		{ "osakana",     "おさかな" },		// おさかな
		{ "negitoro",    "ねぎとろ" },		// ねぎとろ
		{ "nekomanma",   "ねこまんま" },	// ねこまんま
	};
	const int kWordCount = 7;
}

// プレイヤーの状態（旧作の物理変数を集約）
struct Player {
	int   x = 400 - kPPixel;
	int   y = 575 - kPPixel;
	float vy = 0.0f;
	bool  grounded = false;
	bool  jumping = false;
	bool  canJump = true;
	bool  canDouble = true;
	int   jumpTime = 0;
	bool  onPlatform = false;
	bool  facingRight = true;
};

struct BossRushState {
	const HostApi* host = nullptr;
	int hostSurfaceId = 0;
	int screenW = 1280, screenH = 720;

	InputState input;

	Player player;
	int bossX = 0, bossY = 300;
	int bossHP = kBossInitHP;
	int bossTex = 0;     // ボスの画像テクスチャ
	int playerTex = 0;   // プレイヤーの画像テクスチャ

	int HP = 3;
	int spellmiss = 3;

	std::string targetRomaji;   // 打つべきローマ字
	std::string targetJp;       // 表示する日本語
	std::string typed;          // 打った部分
	int prevWordIndex = -1;

	bool cleared = false;
	bool dead = false;
};

// 次の単語をランダムに選ぶ（直前と違うもの）
static void pickWord(BossRushState* st) {
	int idx = st->prevWordIndex;
	if (kWordCount > 1) {
		while (idx == st->prevWordIndex) idx = rand() % kWordCount;
	} else idx = 0;
	st->prevWordIndex = idx;
	st->targetRomaji = kWords[idx].romaji;
	st->targetJp = kWords[idx].jp;
	st->typed.clear();
}

static void Boss_OnInit(void* self, const HostApi* host) {
	BossRushState* st = (BossRushState*)self;
	st->host = host;

	// 画面サイズは基盤に聞く。ベタ書きすると、ずらした分がサーフェスの外へ出てしまう
	//（描画は切れるのに判定だけ残る、というズレの原因になっていた）。
	if (st->host->surface->GetScreenSize)
		st->host->surface->GetScreenSize(st->host->host, &st->screenW, &st->screenH);
	if (st->screenW <= 0) st->screenW = 1920;
	if (st->screenH <= 0) st->screenH = 1080;

	// 右下寄せにしたいが、画面からはみ出さない範囲に収める。
	gOriginX = st->screenW - kWorldW;
	if (gOriginX > kOriginWantX) gOriginX = kOriginWantX;
	if (gOriginX < 0) gOriginX = 0;
	gOriginY = st->screenH - kWorldH;
	if (gOriginY > kOriginWantY) gOriginY = kOriginWantY;
	if (gOriginY < 0) gOriginY = 0;

	// 全面透過サーフェス1枚。ずらした分まで含めて画面全体を覆う。
	st->hostSurfaceId = st->host->surface->CreateSurface(st->host->host, kStage,
		Placement{ Anchor::TopLeft, 0, 0, st->screenW, st->screenH });
	// 基盤のマウスで動かされないようにする（ゲーム座標はDLL内で完結）
	if (st->host->surface->SetDraggable) st->host->surface->SetDraggable(st->host->host, st->hostSurfaceId, 0);

	// ボスはプレイエリア中央上部に棒立ち
	st->bossX = ((kRightWall - kLeftWall) / 2 + kLeftWall) - kBossW / 2;
	st->bossY = 300;

	// 画像（assets はこのDLLのフォルダ基準）。読めなければ矩形で代替する。
	if (st->host->asset->LoadImage) {
		st->bossTex = st->host->asset->LoadImage(st->host->host, "assets\\syamojineko.png");
		st->playerTex = st->host->asset->LoadImage(st->host->host, "assets\\魔法使い32ドット.png");
	}

	pickWord(st);
}

static void Boss_OnShutdown(void* self) {}

// プレイヤー物理の更新（旧作のロジックを読み解いて移植）
static void updatePlayer(BossRushState* st) {
	Player& p = st->player;
	InputState& in = st->input;

	// 足場との当たり判定（乗る）
	p.onPlatform = false;
	for (int i = 0; i < kPlatformCount; ++i) {
		const Platform& pf = kPlatforms[i];
		if (p.x + kPPixel > pf.x && p.x < pf.x + kPlatformW &&
			p.y + kPPixel > pf.y - 10 && p.y + kPPixel < pf.y + 10) {
			if (p.vy >= 0) {
				p.grounded = true; p.onPlatform = true;
				p.y = pf.y - kPPixel; p.vy = 0;
				p.canJump = true; p.canDouble = true;
			}
		}
	}

	// 地面と重力
	if (p.y >= kFloor - kPPixel && !p.onPlatform) {
		p.grounded = true;
		p.y = kFloor - kPPixel; p.vy = 0;
		p.canJump = true; p.canDouble = true;
	}
	else if (!p.onPlatform) {
		p.grounded = false;
		p.vy += kGravity;
		p.y += (int)p.vy;
	}

	// ジャンプ（押した瞬間）：接地なら1段、空中なら2段
	bool jumpPressed = in.IsPressed(VK_UP) || in.IsPressed(VK_SPACE);
	bool jumpHeld    = in.IsDown(VK_UP)    || in.IsDown(VK_SPACE);
	if (jumpPressed) {
		if (p.grounded && p.canJump) {
			p.grounded = false; p.jumping = true;
			p.vy = kMinJump; p.canJump = false; p.jumpTime = 0;
		}
		else if (p.canDouble) {
			p.canDouble = false; p.jumping = true;
			p.vy = kMinJump; p.jumpTime = 0;
		}
	}
	// 長押しでジャンプが伸びる
	if (jumpHeld && p.jumping) {
		if (p.jumpTime < kMaxJumpTime) {
			p.vy = kMinJump + (kMaxJump - kMinJump) * ((float)p.jumpTime / kMaxJumpTime);
			p.y += (int)p.vy;
			p.jumpTime++;
		}
	} else {
		if (p.jumpTime > 0) { p.jumping = false; p.canJump = false; p.jumpTime = 0; }
	}

	// 左右移動
	if (in.IsDown(VK_LEFT) && p.x > kLeftWall) { p.x -= kMoveSpeed; p.facingRight = false; }
	if (in.IsDown(VK_RIGHT) && p.x < kRightWall - kPPixel) { p.x += kMoveSpeed; p.facingRight = true; }

	// 足場すり抜け（下キー）
	if (in.IsPressed(VK_DOWN) && p.onPlatform) { p.onPlatform = false; p.y += 10; }
}

// タイピングの処理（旧作の文字列比較を移植。A-Zと伸ばし棒'-'）
static void updateTyping(BossRushState* st) {
	InputState& in = st->input;
	if (st->bossHP <= 0) return;

	// A-Z を走査。押した瞬間だけ拾う（トリガー＝旧作のkey_T）
	for (int i = 0; i < 26; ++i) {
		if (in.IsPressed('A' + i)) {
			char c = (char)('a' + i);
			// 目標の次の1文字と一致するか
			if (st->targetRomaji.substr(0, st->typed.size() + 1) == st->typed + c) {
				st->typed += c;
				if (st->typed == st->targetRomaji) {   // 単語完成
					st->bossHP--;
					if (st->host->audio->PlaySE) { /* 攻撃音があれば */ }
					pickWord(st);
					if (st->bossHP <= 0) st->cleared = true;
				}
			} else {
				// タイプミス：ペナルティ
				st->spellmiss--;
				if (st->spellmiss < 0) {
					st->spellmiss = 3;
					st->typed.clear();
					pickWord(st);
					if (st->HP <= 0) st->dead = true;
				}
			}
		}
	}
	// 伸ばし棒（'-'キー = VK_OEM_MINUS 0xBD）
	if (in.IsPressed(0xBD)) {
		char c = '-';
		if (st->targetRomaji.substr(0, st->typed.size() + 1) == st->typed + c) {
			st->typed += c;
			if (st->typed == st->targetRomaji) {
				st->bossHP--; pickWord(st);
				if (st->bossHP <= 0) st->cleared = true;
			}
		}
	}
}

// ゲーム状態を初期状態に戻す（リスタート用）
static void resetGame(BossRushState* st) {
	st->player = Player();
	st->bossHP = kBossInitHP;
	st->HP = 3;
	st->spellmiss = 3;
	st->cleared = false;
	st->dead = false;
	st->prevWordIndex = -1;
	pickWord(st);
}

static void Boss_OnUpdate(void* self, double deltaMs) {
	BossRushState* st = (BossRushState*)self;

	if (!st->cleared && !st->dead) {
		updatePlayer(st);
		updateTyping(st);
	} else {
		// クリア／ゲームオーバー後：左Shiftで再スタート
		if (st->input.IsPressed(VK_LSHIFT)) resetGame(st);
	}

	// 入力の瞬間フラグはフレーム末でクリア（判定を読んだ後に呼ぶ）
	st->input.Update(deltaMs);
}

static void Boss_OnKey(void* self, int vk, int down) {
	BossRushState* st = (BossRushState*)self;
	st->input.OnKey(vk, down != 0);
}

// 矩形をローカル座標で塗るヘルパ（ステージ原点オフセットを足して表示）
static void fill(const DrawContext* dc, int x, int y, int w, int h,
	float r, float g, float b, float a) {
	RECT rc = { gOriginX + x, gOriginY + y, gOriginX + x + w, gOriginY + y + h };
	dc->FillRect(dc->impl, rc, r, g, b, a);
}

// 文字をステージ原点オフセット込みで描くヘルパ
static void text(const DrawContext* dc, const char* s, int x, int y) {
	if (dc->DrawText) dc->DrawText(dc->impl, s, gOriginX + x, gOriginY + y);
}

// 画像をステージ原点オフセット込みで描くヘルパ（frame=0）
static void image(const DrawContext* dc, int tex, int x, int y, int w, int h) {
	if (tex > 0 && dc->DrawImage)
		dc->DrawImage(dc->impl, Placement{ Anchor::TopLeft, gOriginX + x, gOriginY + y, w, h }, tex, 0);
}

static void Boss_OnDraw(void* self, int surfaceId, const DrawContext* dc) {
	BossRushState* st = (BossRushState*)self;
	if (surfaceId != kStage) return;

	// --- プレイエリア内の背景（黒の半透明。文字・キャラの視認性を上げる）---
	fill(dc, kLeftWall, kCeiling, kRightWall - kLeftWall, kFloor - kCeiling,
		0.0f, 0.0f, 0.0f, 0.55f);

	// --- ステージ枠（白～薄灰。下の画面に馴染むよう少しだけ灰色）---
	const float fr = 0.85f, fg = 0.85f, fb = 0.88f, fa = 0.95f;
	fill(dc, kLeftWall, kFloor, kRightWall - kLeftWall, 20, fr, fg, fb, fa);           // 床
	fill(dc, kLeftWall, kCeiling - 20, kRightWall - kLeftWall, 20, fr, fg, fb, fa);    // 天井
	fill(dc, kLeftWall - 20, kCeiling, 20, kFloor - kCeiling, fr, fg, fb, fa);         // 左壁
	fill(dc, kRightWall, kCeiling, 20, kFloor - kCeiling, fr, fg, fb, fa);             // 右壁
	// 足場（枠と同系の白灰）
	for (int i = 0; i < kPlatformCount; ++i) {
		fill(dc, kPlatforms[i].x, kPlatforms[i].y, kPlatformW, 12, 0.80f, 0.80f, 0.83f, 0.95f);
	}

	// --- ボス（棒立ち）。画像があれば画像、無ければ矩形 ---
	if (st->bossHP > 0) {
		if (st->bossTex > 0) {
			image(dc, st->bossTex, st->bossX, st->bossY, kBossW, kBossH);
		} else {
			float hpRatio = (float)st->bossHP / kBossInitHP;
			fill(dc, st->bossX, st->bossY, kBossW, kBossH, 0.7f, 0.2f, 0.3f, 0.4f + 0.5f * hpRatio);
		}
	}

	// --- プレイヤー。画像があれば画像、無ければ矩形 ---
	// 見た目は判定より少し大きく、足元を判定の下端に合わせる
	//（当たり判定と絵が別物でよい、というのは基盤と同じ考え方）。
	const Player& p = st->player;
	if (st->playerTex > 0) {
		image(dc, st->playerTex,
			p.x + (kPPixel - kPDrawW) / 2, p.y + kPPixel - kPDrawH, kPDrawW, kPDrawH);
	}
	else {
		fill(dc, p.x, p.y, kPPixel, kPPixel, 0.2f, 0.6f, 0.9f, 1.0f);
	}

	// --- タイピング表示（日本語＋ローマ字。色が無いので括弧で進行を示す）---
	if (st->bossHP > 0) {
		int cx = (kLeftWall + kRightWall) / 2 - 100;
		int ty = kCeiling + 20;
		text(dc, st->targetJp.c_str(), cx, ty);
		std::string shown = "[" + st->typed + "]" + st->targetRomaji.substr(st->typed.size());
		text(dc, shown.c_str(), cx, ty + 36);
	}

	// --- 状態表示（HP・ボスHP・勝敗）---
	char buf[64];
	sprintf_s(buf, "HP:%d  miss:%d", st->HP, st->spellmiss);
	text(dc, buf, kLeftWall, kCeiling + 10);
	sprintf_s(buf, "BOSS:%d", st->bossHP);
	text(dc, buf, kRightWall - 140, kCeiling + 10);

	if (st->cleared) {
		text(dc, "CLEAR!", (kLeftWall + kRightWall) / 2 - 40, kFloor / 2);
		text(dc, "Press LSHIFT to restart", (kLeftWall + kRightWall) / 2 - 130, kFloor / 2 + 40);
	}
	if (st->dead) {
		text(dc, "GAME OVER", (kLeftWall + kRightWall) / 2 - 70, kFloor / 2);
		text(dc, "Press LSHIFT to restart", (kLeftWall + kRightWall) / 2 - 130, kFloor / 2 + 40);
	}
}

// 全面透過だが、ゲーム操作のためクリックでフォーカスは取りたい。
// プレイエリア内なら不透明（フォーカス＆キー入力対象）、外は透明（デスクトップ素通し）。
static int Boss_OnHitTest(void* self, int surfaceId, const HitTestContext* hc) {
	// 表示は原点オフセット分ずらしているので、判定も同じ分ずらして比べる
	int lx = hc->lx - gOriginX;
	int ly = hc->ly - gOriginY;
	if (lx >= kLeftWall - 20 && lx <= kRightWall + 20 &&
		ly >= kCeiling - 20 && ly <= kFloor + 20) {
		return 1;   // プレイエリア：フォーカスを取る
	}
	return 0;       // 外：デスクトップ素通し
}

extern "C" __declspec(dllexport)
int MemeStickerCreatePlugin(IPlugin* out) {
	static BossRushState state;
	out->self = &state;
	out->OnInit = Boss_OnInit;
	out->OnShutdown = Boss_OnShutdown;
	out->OnUpdate = Boss_OnUpdate;
	out->OnDraw = Boss_OnDraw;
	out->OnHitTest = Boss_OnHitTest;
	out->OnKey = Boss_OnKey;
	out->QueryInterface = nullptr;
	return 0;
}

// sdkのverを答える。ホストはこれを見て、合わないDLLは読み込まない。
extern "C" __declspec(dllexport)
unsigned int MemeStickerSdkVersion() { return MEMESTICKER_SDK_VERSION; }

// 開発版でビルドした時だけ、開発版の印を付ける（Plugin.h の MEMESTICKER_DEV_MARK）
MEMESTICKER_DEV_MARK
