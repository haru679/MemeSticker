//============================================================
// Plugin.h — ホストとプラグインDLLが共有する「契約」ヘッダ
//   両者ともこの1枚だけをincludeする。境界はC関数テーブルのみ。
//============================================================
#pragma once
#include <windows.h>   // RECT

extern "C" {

    // 描画リモコン：OnDrawの中でこれ越しに描く。座標はローカル(左上0,0〜)。
    struct DrawContext {
        void* impl;              // ホスト側の描画状態。プラグインは中身を見ない
        int   width, height;     // このサーフェスのローカルサイズ（自分のキャンバスの大きさ）
        void (*FillRect)(void* impl, RECT localRect, float r, float g, float b, float a);
    };

    // 関数テーブル（住所録）：プラグインが自分の関数の住所を埋めて返す。
    struct IPlugin {
        void* self;    // プラグイン自身のインスタンス。各関数の第1引数で渡る

        // 必須（全プラグインが埋める）
        void (*OnInit)(void* self);
        void (*OnShutdown)(void* self);
        void (*OnDraw)(void* self, int surfaceId, const DrawContext* dc);
        int  (*OnHitTest)(void* self, int surfaceId, int lx, int ly);   // 1=不透明/0=透明

        // 拡張スロット（任意・空でよい）。将来 featureName で追加機能を差す入口。
        // 今は誰も使わず、HelloSurface では nullptr のまま。
        void* (*QueryInterface)(void* self, const char* featureName);
    };

    // 入口関数の「型」と「名前」。実体はプラグイン側の.cppが dllexport で定義する。
    typedef int (*CreatePluginFn)(IPlugin* out);
#define MEMESTICKER_ENTRY_NAME "MemeStickerCreatePlugin"

} // extern "C"