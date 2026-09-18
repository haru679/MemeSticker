//============================================================
// Plugin.h — ホストとプラグインDLLが共有する「契約」ヘッダ
//   境界はC関数テーブルのみ。両者ともこの1枚を include する。
//============================================================
#pragma once
#include <windows.h>     // RECT
#include "Placement.h"   // Anchor / Placement（型だけ。変換はホスト内部）

// プラグイン識別ID。フォーカスの宛先や台帳で使う。将来JSONで半角英数の
// 名前と紐づけ、ログや内部参照に転用する（IDの直接扱いによる事故を防ぐ）。
//   0   = フォーカス無し（どこも触っていない）
//   1   = 基盤（固定。基盤はDLLでないのでダミーID）
//   2〜 = 各DLL（読み込んだ順の連番）
// Plugin.hのver。HostApi / IPlugin の並びや引数を変えたらここを上げる。
// 関数テーブルは「何番目か」で位置が決まるので、並びが変わった古いDLLは
// 別の関数を呼んで落ちる。合わない版のDLLはホストが読み込まない。
// 窓口を精査している間は変更が多いため、prealpha のうちは互換を取らない。
#define MEMESTICKER_ABI_VERSION "v0.1-prealpha"

// DLLが自分のPlugin.hのverを答える関数。実体は各DLLの.cppがdllexportで定義する。
// HostApiの並びとは無関係に名前で引くので、varそのものはずれない。
typedef const char* (*GetAbiVersionFn)();
#define MEMESTICKER_ABI_NAME "MemeStickerAbiVersion"

#define MEMESTICKER_NO_FOCUS      0
#define MEMESTICKER_HOST_PLUGINID 1
#define MEMESTICKER_FIRST_DLL_ID  2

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
        // 文字列を描く（UTF-8）。x,y はサーフェス内ローカル座標（左上→ベースライン付近）。
        // フォントは基盤が持つ（DirectWrite）。色は今は白。1文字ずつ並べて描く。
        void (*DrawText)(void* impl, const char* utf8, int x, int y);
        // 1行の文字の高さ（px）。文字を縦中央に揃える時の基準に使う。
        int  (*TextHeight)(void* impl);
        // 文字列の幅（px）。枠に収めるか見切るかの判断に使う。
        int  (*TextWidth)(void* impl, const char* utf8);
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
        // サーフェスの位置・大きさを更新する（プログラムでの移動：AI・キー操作等）。
        // ユーザーのドラッグ移動はホストが行うが、DLL自身が動かしたい時はこれを呼ぶ。
        // 判定（掴める範囲）もこの矩形に追従する＝描画とクリック判定が一致する。
        void (*MoveSurface)(void* host, int surfaceId, Placement placement);

        // 現在の位置・サイズを取得する。位置の真実はホストの台帳が持つので、
        // DLLは自分で座標を覚えず、動かす前にこれで今の値を取る。
        // （基盤のドラッグで動かされていても正しい位置が返る＝二重管理を避ける）
        // 戻り値：1=取得成功 / 0=失敗（無効IDなど。out は変更されない）
        int  (*GetSurfaceRect)(void* host, int surfaceId, Placement* out);

        // 「基盤のマウスで動かせるか」を切り替える（default true）。
        // 全面透過でDLL内座標を持つゲーム等は false にして、基盤に動かされないようにする。
        // CreateSurface の直後に呼ぶか、後から切り替えてもよい。
        void (*SetDraggable)(void* host, int surfaceId, int draggable);

        // 自分のサーフェスを一番手前へ。ホットキーで出す画面が、既にある物の
        // 奥に隠れて触れなくなるのを防ぐ（キーが効いても操作できなければ
        // 逃げ道にならない）。フォーカスは動かさない。
        void (*BringToFront)(void* host, int surfaceId);

        // 自分が持つサーフェスを1枚消す（弾が消えた等の動的削除に使う）。
        void (*DestroySurface)(void* host, int surfaceId);

        // オーバーレイが覆っている範囲の大きさ。全画面サーフェスを作る時に使う。
        // 画面サイズを各DLLがベタ書きすると、環境が変わった時に覆えない帯が出る。
        void (*GetScreenSize)(void* host, int* w, int* h);

        // 自分から停止を申し出る。単発で終わる種類のDLLが、仕事を終えたら
        // 常駐から降りるための窓口。実際に止まるのはフレームの切れ目
        //（呼び出しの最中に OnShutdown と FreeLibrary を走らせないため）。
        void (*RequestStop)(void* host);

        // カーソル位置をサーフェスのローカル座標で返す。押下状態は OnKey→InputState 側。
        // 戻り値：1=矩形の内側 / 0=外側または無効ID（lx,ly は外側でも書き込む）
        int  (*GetCursorLocal)(void* host, int surfaceId, int* lx, int* ly);

        // このフレームに溜まったホイールの回転量（奥へ回すと正）。
        // カーソル位置と同様に、DLLは必要な時に取りに来る。
        int (*GetWheel)(void* host);

        // カーソル下の最前面が自分か。手前に重なっている間は操作を受けないために使う。
        int  (*IsTopmostAt)(void* host, int surfaceId);

        // カーソルの表示／非表示を申請する。全画面を覆って自前の照準を描くDLL向け。
        // 申請したプラグインが止まったら基盤が自動で戻す（消したまま行方不明にしない）。
        void (*SetCursorVisible)(void* host, int visible);

        // ファイルを選ばせる。選ばれたパスを out にUTF-8で書く。
        // filter は "説明|*.png;*.jpg" の形（複数なら | で続ける）。
        // ダイアログを出すのはホストの仕事。オーバーレイより手前に出し、
        // 開いている間はクリックの横取りを止めるため。
        // 戻り値：1=選ばれた / 0=取り消し
        int (*OpenFileDialog)(void* host, const char* filter, char* out, int outSize);

        // このプラグインのフォルダ（plugin.json がある場所）をUTF-8で得る。
        // DLLが自前のデータを読み書きするのに使う。末尾に \ は付かない。
        // 戻り値：1=取れた / 0=入りきらない
        int (*GetPluginDir)(void* host, char* out, int outSize);

        // 読み込んだ画像の元の大きさ。倍率の基準にする。
        // 戻り値：1=取れた / 0=無効なテクスチャ
        int (*GetImageSize)(void* host, int texIndex, int* w, int* h);

        // 画像のコマ情報。frameCount が 1 なら静止画。
        // delaysMs には各コマの表示時間(ms)を先頭から maxDelays 個まで書く
        // （コマ遅延を持たない形式では触らない）。どちらも nullptr でよい。
        // 再生位置はDLLが持つ。基盤は事実を答えるだけで進めない。
        // 戻り値：1=取れた / 0=無効なテクスチャ
        int (*GetImageFrames)(void* host, int texIndex, int* frameCount,
                              int* delaysMs, int maxDelays);

        // 画像ファイルの大きさだけを調べる（ロードはしない）。utf8Path はUTF-8。
        // ヘッダしか読まないので、大きさを知りたいだけの場面はこちらが軽い。
        // 戻り値：1=取れた / 0=読めない
        int (*GetImageFileInfo)(void* host, const char* utf8Path, int* w, int* h);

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

        // キー入力（生イベント）。フォーカス中（最後に触られたサーフェスの持ち主）の
        // プラグインにだけ、状態が変化した瞬間に呼ばれる（vk=仮想キーコード）。
        // down=true:押された瞬間 / false:離された瞬間。リピートは基盤側で除去済み。
        // 「押してる間/押した瞬間」等の状態は InputState.h（SDK）で各自構築する。
        void (*OnKey)(void* self, int vk, int down);

        // ホットキーが押された。hotkey.json に書いた id がそのまま渡るので、
        // DLL 側で分岐する（境界を渡るのは文字列だけ）。
        // フォーカスに関係なく届く。停止中には配られない。
        void (*OnHotkey)(void* self, const char* id);

        // 拡張スロット（任意・空でよい）。将来の追加機能を名前で差す入口。
        void* (*QueryInterface)(void* self, const char* featureName);
    };

    // 入口関数の型と名前。実体はプラグイン側の .cpp が dllexport で定義する。
    typedef int (*CreatePluginFn)(IPlugin* out);
#define MEMESTICKER_ENTRY_NAME "MemeStickerCreatePlugin"

} // extern "C"