// ============================================================
//  MemeSticker プラグイン スケルトン（スプライトアニメの実証版）
//  DLLが共有ヘッダ AnimationPlayer.h でアニメ計算を自分で行い、
//  キャラを動かす（案B）。ホストへは texIndex とコマ番号を渡すだけ。
//  ※ Plugin.h（C境界の契約）と AnimationPlayer.h（計算ヘッダ）に依存。
// ============================================================
#include "Plugin.h"
#include "AnimationPlayer.h"   // 共有ヘッダ：AnimationSet / AnimatedObject / 計算
#include "InputState.h"        // 共有ヘッダ：キー状態（押した瞬間/押してる間/リピート）
#include <vector>

namespace {
    const int kStage = 0;   // ゲーム画面に見立てた全面サーフェス
}

// このプラグイン自身の状態
struct PluginState {
    const HostApi* host = nullptr;   // OnInit で受け取る窓口
    int  spriteTex = 0;              // LoadSpriteで得たテクスチャ番号

    AnimationSet                anims;   // 名前→Clip（このキャラの定義集）
    std::vector<AnimatedObject> chars;   // 動かすキャラたち（各自が経過時間を持つ）

    InputState                  input;   // キー状態（基盤の生OnKeyから各自構築）
};

static void Plugin_OnInit(void* self, const HostApi* host) {
    PluginState* st = (PluginState*)self;
    st->host = host;

    // ゲーム画面に見立てた全面サーフェスを1枚もらう（この中に全部描く）
    st->host->CreateSurface(st->host->host, kStage,
        Placement{ Anchor::TopLeft, 0, 0, 640, 480 });

    // スプライトシートを分割込みでロード（7×11格子）
    if (st->host->LoadSprite) {
        st->spriteTex = st->host->LoadSprite(st->host->host, "assets\\adventurer-Sheet.png", 7, 11);
    }

    // アニメを名前で定義（範囲・総時間・ループ）。計算は共有ヘッダで完結。
    st->anims.Add("idle", AnimationClip::Make(0, 3, 500, true));
    st->anims.Add("run",  AnimationClip::Make(8, 13, 700, true));

    // キャラを2体、別位置・別アニメ・別位相で（独立再生の実証）
    auto add = [&](int lx, int ly, const char* anim, double phase) {
        AnimatedObject o;
        o.texIndex = st->spriteTex;
        o.place = Placement{ Anchor::TopLeft, lx, ly, 100, 74 };
        o.anims = &st->anims;
        o.Play(anim);
        o.elapsedMs = phase;
        st->chars.push_back(o);
    };
    add(60,  200, "idle", 0);
    add(240, 200, "run",  0);
}

static void Plugin_OnShutdown(void* self) {
    // 所有サーフェスはホストが一括破棄する。動的確保があればここで解放。
}

// 毎フレーム1回：キャラの時間を進める（描画とは分離したロジック更新）
static void Plugin_OnUpdate(void* self, double deltaMs) {
    PluginState* st = (PluginState*)self;

    // 入力状態を更新（瞬間判定・リピートの基準。生OnKeyはこの下で流し込み済み）
    st->input.Update(deltaMs);

    // キー操作デモ：1体目を矢印キーで動かす（押してる間＝移動、定番の使い方）
    if (!st->chars.empty()) {
        AnimatedObject& c = st->chars[0];
        const int step = (int)(deltaMs * 0.2);   // 時間基準の移動量
        bool moving = false;
        if (st->input.IsDown(VK_LEFT))  { c.place.offX -= step; moving = true; }
        if (st->input.IsDown(VK_RIGHT)) { c.place.offX += step; moving = true; }
        if (st->input.IsDown(VK_UP))    { c.place.offY -= step; moving = true; }
        if (st->input.IsDown(VK_DOWN))  { c.place.offY += step; moving = true; }

        // 押した瞬間の例：動いていれば run、スペースを押した瞬間 idle に戻す
        if (moving) c.Play("run");
        if (st->input.IsPressed(VK_SPACE)) c.Play("idle");
    }

    for (AnimatedObject& c : st->chars) {
        c.Update(deltaMs);   // 各自の経過時間に累積（共有ヘッダの計算）
    }
}

// キー入力（生イベント）：基盤から届いた押下/離上を InputState に流し込む。
static void Plugin_OnKey(void* self, int vk, int down) {
    PluginState* st = (PluginState*)self;
    st->input.OnKey(vk, down != 0);
}

// サーフェスの描画：全面ステージの中に、各キャラを今のコマで描く
static void Plugin_OnDraw(void* self, int surfaceId, const DrawContext* dc) {
    PluginState* st = (PluginState*)self;
    if (surfaceId != kStage) return;
    if (st->spriteTex <= 0 || !dc->DrawImage) return;

    for (const AnimatedObject& c : st->chars) {
        // コマ番号は共有ヘッダの計算（DLL内で完結）。ホストへは番号を渡すだけ。
        dc->DrawImage(dc->impl, c.place, c.texIndex, c.CurrentFrame());
    }
}

// 全面ステージはクリックを拾わない（デスクトップ操作を邪魔しない）
static int Plugin_OnHitTest(void* self, int surfaceId, const HitTestContext* hc) {
    return 0;   // 常に素通し
}

// 唯一の公開窓口。住所録(out)に関数の住所を書き込んで返す。
extern "C" __declspec(dllexport)
int MemeStickerCreatePlugin(IPlugin* out) {
    static PluginState state;
    out->self = &state;
    out->OnInit = Plugin_OnInit;
    out->OnShutdown = Plugin_OnShutdown;
    out->OnUpdate = Plugin_OnUpdate;
    out->OnDraw = Plugin_OnDraw;
    out->OnHitTest = Plugin_OnHitTest;
    out->OnKey = Plugin_OnKey;
    out->QueryInterface = nullptr;
    return 0;
}
