//============================================================
// Plugin.h — ホストとプラグインDLLが共有する「契約」ヘッダ
//   境界はC関数テーブルのみ。両者ともこの1枚を include する。
//============================================================
#pragma once
#include <windows.h>     // RECT
#include "Placement.h"   // Anchor / Placement（型だけ。変換はホスト内部）

extern "C" {

    // 前方宣言：IPlugin.OnInit が HostApi* を使うため先に名前だけ出す。
    struct HostApi;

    // 描画リモコン：OnDraw の中でこれ越しに描く。
    //   FillRect はローカル座標(左上0,0〜)の矩形。
    //   DrawImage はサーフェス内 Placement（Anchor基準）で画像を配置する。
    //     サーフェスサイズが変わっても Anchor で追従する。
    //     texIndex はホストが発行した画像番号、frame はコマ番号（静止画は0）。
    struct DrawContext {
        void* impl;
        int   width, height;
        void (*FillRect)(void* impl, RECT localRect, float r, float g, float b, float a);
        void (*DrawImage)(void* impl, Placement local, int texIndex, int frame);
    };

    // 座標・サイズをここでまとめて渡す。将来ボタン種別や修飾キーを足せる。
    struct HitTestContext {
        int width, height;   // サーフェスのローカルサイズ
        int lx, ly;          // ローカル座標（判定したい点）
    };

    //------------------------------------------------------------
    // HostApi：プラグイン→ホストへの窓口（「頼む」方向）。
    //   OnInit で渡され、プラグインは self に保存して実行中いつでも使う。
    //   起動時の初期サーフェスも、実行中の動的増減も、すべてこれ経由。
    //   ※これは「お願い」だけ。強制的な移動/削除/表示切替はホストの専権で、
    //     ここには含めない（管理権限はホスト側に閉じる）。
    //------------------------------------------------------------
    struct HostApi {
        void* host;   // ホスト実体＋呼び出し元プラグインを束ねた不透明トークン

        // pluginSurfaceId：プラグインが自分で決める番号（OnDraw/OnHitTestで返る）。
        // 位置・サイズを指定してサーフェスを1枚もらう。戻り値=ホスト内部のサーフェスID。
        int  (*CreateSurface)(void* host, int pluginSurfaceId, Placement placement);

        // 自分が持つサーフェスを1枚消す（弾が消えた等の動的削除に使う）。
        void (*DestroySurface)(void* host, int surfaceId);

        // 画像をロードして描画用の番号(texIndex)をもらう。utf8Path はUTF-8。
        // 戻り値=texIndex（0=失敗）。OnDrawの dc->DrawImage に渡して使う。
        // 同じパスは二重ロードされない（ホストが番号を使い回す）。
        int  (*LoadImage)(void* host, const char* utf8Path);

        // スプライトシートを cols×rows で分割してロードし、texIndex をもらう。
        // 戻り値のテクスチャは frameCount=cols*rows のコマを持つ。
        // アニメのコマ計算は AnimationPlayer.h（共有ヘッダ）でDLL側が行い、
        // dc->DrawImage の frame にコマ番号を渡して描く。
        int  (*LoadSprite)(void* host, const char* utf8Path, int cols, int rows);

        // 音をロードして再生用のハンドルをもらう（0=失敗）。パスはDLLフォルダ基準。
        // 得たハンドルを PlayBGM / PlaySE に渡して鳴らす（同じパスは二重ロードしない）。
        int  (*LoadSound)(void* host, const char* utf8Path);
        void (*PlayBGM)(void* host, int soundHandle);   // ループ再生（切り替え式）
        void (*StopBGM)(void* host);
        void (*PlaySE)(void* host, int soundHandle);     // 多重再生（撃ちっぱなし）
    };

    //------------------------------------------------------------
    // IPlugin：ホスト→プラグインへの窓口（「呼ぶ」方向）。住所録。
    //------------------------------------------------------------
    struct IPlugin {
        void* self;

        // OnInit で HostApi を受け取り、self に保存すること。
        void (*OnInit)(void* self, const HostApi* host);
        void (*OnShutdown)(void* self);

        // 毎フレーム1回、描画の前に呼ばれる（サーフェス数に依存しない）。
        // deltaMs は前フレームからの経過時間。キャラのアニメ進行やAI・タイマー等、
        // 描画以外のロジック更新はここで行う（OnDrawは描画専念）。
        // ポーズ中は呼ばれない（keepUpdating を立てたプラグインは呼ばれ続ける）。
        void (*OnUpdate)(void* self, double deltaMs);

        void (*OnDraw)(void* self, int surfaceId, const DrawContext* dc);
        int  (*OnHitTest)(void* self, int surfaceId, const HitTestContext* hc);  // 1=不透明/0=透明

        // 拡張スロット（任意・空でよい）。将来の追加機能を名前で差す入口。
        void* (*QueryInterface)(void* self, const char* featureName);
    };

    // 入口関数の型と名前。実体はプラグイン側の .cpp が dllexport で定義する。
    typedef int (*CreatePluginFn)(IPlugin* out);
#define MEMESTICKER_ENTRY_NAME "MemeStickerCreatePlugin"

} // extern "C"