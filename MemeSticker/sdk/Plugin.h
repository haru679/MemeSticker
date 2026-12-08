//============================================================
// Plugin.h — ホストとプラグインDLLが共有する「契約」ヘッダ
//   境界はC関数テーブルのみ。両者ともこの1枚を include する。
//============================================================
#pragma once
#include <windows.h>     // RECT
#include "Placement.h"   // Anchor / Placement（型だけ。変換はホスト内部）

// SDK の版（大きい版.小さい版）。基盤の版（MemeSticker 1.x.x）と大きい版をそろえる。
//   大きい版：表の並べ替え・削除・引数の変更（＝古いDLLが壊れる変更）をしたら上げ、小さい版を0に戻す。
//             基盤の大きい版も一緒に上がる。
//   小さい版：表の後ろに関数を足す・根っこ（HostApi）の後ろに新しい表を足す・IPlugin の後ろに
//             口を足す（＝古いDLLがそのまま動く変更）をしたら上げる。
// 基盤は「大きい版が同じで、DLLの小さい版が基盤以下」のDLLだけを読む（MsSdkIsCompatible）。
// なのでDLLは、自分がビルドした SDK にある関数を、確かめずにそのまま使ってよい。
#define MEMESTICKER_SDK_MAJOR 1
#define MEMESTICKER_SDK_MINOR 7
#define MEMESTICKER_SDK_VERSION ((unsigned int)((MEMESTICKER_SDK_MAJOR << 16) | MEMESTICKER_SDK_MINOR))

// DLLが自分の SDK の版を答える関数。実体は各DLLの.cppが dllexport で定義する
//（MEMESTICKER_SDK_VERSION を返すだけ）。表の並びとは無関係に名前で引くので、版そのものはずれない。
typedef unsigned int (*GetSdkVersionFn)();
#define MEMESTICKER_SDK_NAME "MemeStickerSdkVersion"

inline constexpr unsigned int MsSdkMajor(unsigned int v) { return v >> 16; }
inline constexpr unsigned int MsSdkMinor(unsigned int v) { return v & 0xFFFFu; }
// このDLLを読んでよいか（基盤が使う）
inline constexpr bool MsSdkIsCompatible(unsigned int dllVersion, unsigned int hostVersion = MEMESTICKER_SDK_VERSION) {
    return MsSdkMajor(dllVersion) == MsSdkMajor(hostVersion) && MsSdkMinor(dllVersion) <= MsSdkMinor(hostVersion);
}

// プラグイン識別ID。フォーカスの宛先や台帳で使う。将来JSONで半角英数の
// 名前と紐づけ、ログや内部参照に転用する（IDの直接扱いによる事故を防ぐ）。
//   0   = フォーカス無し（どこも触っていない）
//   1   = 基盤（固定。基盤はDLLでないのでダミーID）
//   2〜 = 各DLL（読み込んだ順の連番）
#define MEMESTICKER_NO_FOCUS      0
#define MEMESTICKER_HOST_PLUGINID 1
#define MEMESTICKER_FIRST_DLL_ID  2

extern "C" {

    // 前方宣言：IPlugin.OnInit が HostApi* を使うため先に名前だけ出す。
    struct HostApi;

    // 重ね方（DrawImageEx の blend）
    enum MsBlend {
        MS_BLEND_NORMAL = 0,   // ふつうに重ねる（下の物を、濃さの分だけ隠す）
        MS_BLEND_ADD    = 1,   // 光を足す（下の物を隠さず、明るくする）。モヤ・にじみ・光の筋に使う
    };

    // 描画リモコン：OnDraw の中でこれ越しに描く。
    //   FillRect はローカル座標(左上0,0〜)の矩形。
    //   DrawImage はサーフェス内 Placement（Anchor基準）で画像を配置する。
    //     サーフェスサイズが変わっても Anchor で追従する。
    //     texIndex はホストが発行した画像番号、frame はコマ番号（静止画は0）。
    struct DrawContext {
        unsigned int size;   // sizeof(DrawContext)。基盤が入れる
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

        // 画像に色と濃さを掛けて描く。r,g,b は色の掛け算（1,1,1 で元の色）、a は濃さ（0〜1）。
        // blend は MsBlend。白い画像に色を掛ければ、1枚の画像でどの色の光も出せる（モヤ・にじみ）。
        // MS_BLEND_ADD は下の物を隠さずに明るくする。デスクトップや他のアプリの上でも光って見える。
        void (*DrawImageEx)(void* impl, Placement local, int texIndex, int frame,
                            float r, float g, float b, float a, int blend);
        // 色付きの文字。DrawText の色と濃さを指定できる版。
        void (*DrawTextColor)(void* impl, const char* utf8, int x, int y,
                              float r, float g, float b, float a);
        // 文字のフォントを選ぶ。fontId は HostApi.LoadFont の戻り値、0 は基盤の文字（Noto Sans JP 18px）。
        // 以降の DrawText・DrawTextColor・TextHeight・TextWidth に効く。OnDraw のたびに 0 から始まる。
        // 知らない番号は 0 と同じ。古い基盤では nullptr（基盤の文字だけ）。
        void (*SetFont)(void* impl, int fontId);
        // 描く範囲を絞る（ローカル座標）。範囲の外にはみ出した分は描かない（見切れる）。
        // nullptr で戻す。OnDraw のたびに絞っていない状態から始まる。古い基盤では nullptr
        void (*SetClip)(void* impl, const RECT* local);
        // 画像を、中心・大きさ・回転を小数で指定して描く（ローカル座標）。
        //   cx,cy … 画像の中心 / w,h … 描く大きさ（px）/ rotation … 時計回りの角度（ラジアン。0 で回さない）
        // 傾けた画像を描く時と、ゆっくり動く・大きさが変わる画像を描く時に使う
        //（Placement は整数なので、少しずつ動かすと1pxずつ跳んで見える）。
        // 色・濃さ・重ね方は DrawImageEx と同じ。基準点（Anchor）は使わないので、
        // サーフェスの大きさに合わせた位置はDLLが計算する。
        void (*DrawImageRotated)(void* impl, float cx, float cy, float w, float h, float rotation,
                                 int texIndex, int frame, float r, float g, float b, float a, int blend);
    };

    //------------------------------------------------------------
    // 文字入力（テキスト欄）
    //   文字はホストが OS の文字入力（IME含む）から受け取り、1つずつ渡す。
    //   DLLは windows.h の仮想キーを知らなくてよい（キーはSDK独自の番号）。
    //   ホストは文字列を持たない。文字列と上限・受け付ける文字の判定は
    //   DLL側の欄（UiWidgets.h の UiTextField）が持つ。
    //------------------------------------------------------------
    enum MsTextEventType {
        MS_TEXT_CHAR = 0,   // 文字（utf8 に1文字）
        MS_TEXT_KEY  = 1,   // 編集キー（key / mods）
    };

    enum MsEditKey {
        MS_KEY_NONE = 0,
        MS_KEY_BACKSPACE, MS_KEY_DELETE,
        MS_KEY_LEFT, MS_KEY_RIGHT, MS_KEY_HOME, MS_KEY_END,
        MS_KEY_ENTER, MS_KEY_ESCAPE,
        // 以下は Ctrl と組で届く（Ctrl が無ければ普通の文字として届く）
        MS_KEY_A, MS_KEY_C, MS_KEY_V, MS_KEY_X, MS_KEY_Y, MS_KEY_Z,
    };

    enum MsTextMod {
        MS_MOD_CTRL  = 1 << 0,
        MS_MOD_SHIFT = 1 << 1,
    };

    struct MsTextEvent {
        int  type;      // MsTextEventType
        char utf8[8];   // CHAR：1文字（UTF-8、終端あり。サロゲートはホストが結合済み）
        int  key;       // KEY：MsEditKey
        int  mods;      // KEY：MsTextMod の組み合わせ
    };

    //------------------------------------------------------------
    // サーフェスの層（SetSurfaceLayer / GetSurfaceLayer）
    //   どの層でも、描画・クリック・キー入力・位置の窓口は同じように使える。
    //   違うのは他のアプリとの重なりだけ。
    //------------------------------------------------------------
    enum MsSurfaceLayer {
        MS_LAYER_OVERLAY = 0,   // 常に手前（作った直後はこちら）。他のアプリの上に出る
        MS_LAYER_DESKTOP = 1,   // デスクトップ（アイコンのすぐ上）。他のアプリの奥に隠れる
        // 疑似フルスクリーン：普通のアプリのウィンドウと同じ重なり方をする、画面全体の不透明なウィンドウ。
        // 他のアプリを手前に出せ、Alt+Tab・タスクバーで行き来できる。この層に物がある間だけ
        // ウィンドウが出て、Alt+Tab の一覧に載る（無い時は出ない）。全画面で遊ぶゲーム向け。
        // 透明な所は黒になる。オーバーレイ層の物（ランチャー等）はこれより手前に出る。
        // この層の物は基盤のドラッグでは動かない。文字入力（BeginTextInput）は今は使えない。
        MS_LAYER_FULLSCREEN = 2,
    };

    // 座標・サイズをここでまとめて渡す。将来ボタン種別や修飾キーを足せる。
    struct HitTestContext {
        int width, height;   // サーフェスのローカルサイズ
        int lx, ly;          // ローカル座標（判定したい点）
    };

    //------------------------------------------------------------
    // HostApi：プラグイン→基盤への窓口（「頼む」方向）。役割ごとの表に分けてある。
    //   OnInit で渡され、プラグインは self に保存して実行中いつでも使う。
    //   呼び方：host->surface->CreateSurface(host->host, ...)
    //   ※これは「お願い」だけ。強制的な移動/削除/表示切替は基盤の専権で、
    //     ここには含めない（管理権限は基盤側に閉じる）。
    //
    //   【表を守る決まり】
    //   ・表の中は後ろに足すだけ。並べ替え・削除・引数の変更はしない（するなら大きい版を上げる）。
    //     要らなくなった関数も、中身を空にして残す。
    //   ・新しい役割は、HostApi の後ろに新しい表を足す。
    //   ・各表の先頭の size は sizeof(その表)。基盤が入れる。版の照合があるので、
    //     DLLは普段これを見なくてよい（将来、照合をゆるめた時の手がかり）。
    //   ・並びはこのヘッダの最後の static_assert で固定している。
    //------------------------------------------------------------

    // MsSurfaceApi：サーフェス（窓）：作る・消す・動かす・層・重なり
    struct MsSurfaceApi {
        unsigned int size;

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

        // カーソル下の最前面が自分か。手前に重なっている間は操作を受けないために使う。
        int  (*IsTopmostAt)(void* host, int surfaceId);

        //--- 置き場所の基準 --------------------------------------------------
        // 置き場所を、見た目の位置は変えずに「近い方向（9方向）の基準」に付け替えて返す。
        // 画面を縦横3つずつに区切り、中心がある区画の基準を選ぶ。右下に置いたものは
        // 右下基準になるので、解像度が違う環境で読み込んでも右下に残る（プリセットの保存など）。
        // サーフェスの基準は変えない。付け替えた値をどう使うかはDLLが決める
        //（ずらし量で物を動かしているDLLは、基準が変わると向きが逆になるため）。
        // 画面座標への変換は基盤の仕事なので、DLLは計算を基盤に頼む。
        // 戻り値：1=返した / 0=失敗（out は変えない）
        int  (*SnapPlacement)(void* host, Placement in, Placement* out);

        //--- サーフェスの層 --------------------------------------------------
        // サーフェスを別の層（MsSurfaceLayer）へ移す。IDも位置も中身もそのままで、
        // 移った層の一番手前に置く。作った直後はオーバーレイ層。自分のサーフェスだけ移せる。
        // デスクトップ層・疑似フルスクリーン層の物は、他のアプリに隠れている所ではクリックを拾わず、
        // IsTopmostAt も 0 になる（隠れている所を触らせないため）。
        // 戻り値：1=移した（既にその層なら何もせず 1）/ 0=他人の・無効なID、知らない層
        int  (*SetSurfaceLayer)(void* host, int surfaceId, int layer);

        // 今いる層（MsSurfaceLayer）。他人の・無効なIDは -1
        int  (*GetSurfaceLayer)(void* host, int surfaceId);
    };

    // ゲームパッドのボタン（MsPadState.buttons）。並びは Xbox のパッドの呼び名。
    // DirectInput のパッドは機種でボタンの並びが違うので、A〜は「1番目のボタン〜」の意味しかない
    //（方向＝十字キーとスティックは、どの機種でも同じ意味で取れる）。
    enum MsPadButton : unsigned int {
        MS_PAD_UP     = 1u << 0,   // 十字キー
        MS_PAD_DOWN   = 1u << 1,
        MS_PAD_LEFT   = 1u << 2,
        MS_PAD_RIGHT  = 1u << 3,
        MS_PAD_A      = 1u << 4,
        MS_PAD_B      = 1u << 5,
        MS_PAD_X      = 1u << 6,
        MS_PAD_Y      = 1u << 7,
        MS_PAD_LB     = 1u << 8,
        MS_PAD_RB     = 1u << 9,
        MS_PAD_BACK   = 1u << 10,
        MS_PAD_START  = 1u << 11,
        MS_PAD_LSTICK = 1u << 12,  // スティックの押し込み
        MS_PAD_RSTICK = 1u << 13,
    };

    // MsPadState.kind：どの仕組みで読んだパッドか
    enum MsPadKind : int {
        MS_PAD_NONE        = 0,
        MS_PAD_XINPUT      = 1,   // Xbox のパッドと、その互換の物
        MS_PAD_DIRECTINPUT = 2,   // それ以外（古いパッド・PlayStation のパッドなど）
    };

    // ゲームパッドの今の状態。DLL は size に sizeof(MsPadState) を入れてから GetPad に渡す
    //（後の版で後ろに項目が足されても、基盤は size の分だけ書くので古いDLLを壊さない）。
    struct MsPadState {
        unsigned int size;
        int   kind;            // MsPadKind
        unsigned int buttons;  // MsPadButton の組み合わせ（押している間 1）
        // スティック：-1〜1。右と「下」が正（画面の座標と同じ向き）。
        // 真ん中付近の遊び（デッドゾーン）は基盤が除いてある。斜めも長さ1まで
        float lx, ly;
        float rx, ry;
        float lt, rt;          // トリガー：0〜1（DirectInput のパッドは 0 のまま）
    };

    // MsInputApi：入力：カーソル・ホイール・ボタンの専有・キーボードの受け取り・ゲームパッド
    struct MsInputApi {
        unsigned int size;

        // カーソル位置をサーフェスのローカル座標で返す。押下状態は OnKey→InputState 側。
        // 戻り値：1=矩形の内側 / 0=外側または無効ID（lx,ly は外側でも書き込む）
        int  (*GetCursorLocal)(void* host, int surfaceId, int* lx, int* ly);

        // このフレームに溜まったホイールの回転量（奥へ回すと正）。
        // カーソル位置と同様に、DLLは必要な時に取りに来る。
        int (*GetWheel)(void* host);

        // カーソルの表示／非表示を申請する。全画面を覆って自前の照準を描くDLL向け。
        // 申請したプラグインが止まったら基盤が自動で戻す（消したまま行方不明にしない）。
        void (*SetCursorVisible)(void* host, int visible);

        //--- マウスボタンの専有 ----------------------------------------------
        // 右・中ボタン（VK_RBUTTON / VK_MBUTTON）を自分だけが受け取る（claim=1 始める / 0 やめる）。
        // 専有している間、そのボタンは画面のどこで押しても他のアプリへは届かず、
        // フォーカスに関係なく自分の OnKey に届く。サーフェスを素通しにしたまま、
        // ボタンで道具を構えるDLL（スナイパーの覗き）向け。
        // 左ボタンは専有できない（クリックの逃げ道を残すため）。
        // 同じボタンは後から頼んだDLLが専有する。止まった・隠れた（退避）DLLの専有は効かない。
        // 戻り値：1=受け付けた / 0=専有できないボタン
        int  (*ClaimMouseButton)(void* host, int vk, int claim);

        //--- キーボードの受け取り ----------------------------------------------
        // オーバーレイを前面にして、キーボードの入力が他のアプリへ行かないようにする。
        // 疑似フルスクリーン層のサーフェスを渡すと、そのウィンドウを前面にする。
        // 基盤はふだんキーを横取りせず、前面のアプリにも流している。全画面で遊ぶ時など、
        // キーを打つ間だけこれを呼ぶ。キーの宛先（フォーカス）もこのサーフェスの持ち主に移す。
        // クリック等でユーザーが操作した直後に呼ぶこと（Windows は、操作の直後でないと前面にさせない）。
        // 戻り値：1=前面にした / 0=できなかった（他人の・無効なサーフェス、Windows に断られた）
        int  (*TakeKeyboardFocus)(void* host, int surfaceId);

        // オーバーレイか疑似フルスクリーンのウィンドウが今前面か（キーボードを受け取っているか）。
        // Alt+Tab などで離れたら 0。
        // 全画面で遊ぶDLLは、これが 0 になったらポーズする（毎フレーム聞いてよい。軽い）。
        int  (*IsKeyboardFocused)(void* host);

        //--- ゲームパッド（XInput・DirectInput）--------------------------------
        // パッドの今の状態を out に書く（押した瞬間が要る時は、前回の状態と比べる）。
        // キーと同じく、キーの宛先（フォーカス）を持っていて、オーバーレイが前面の時だけ受け取れる。
        // 他のアプリを触っている間にパッドで動いてしまわないように（別のゲームを遊んでいるなど）。
        //   index … 0〜＝つながっている順（XInput の物が先）。-1＝全部を合わせた物
        //           （ボタンはどれかで押していれば押した扱い、スティックは一番倒れている物）
        // 戻り値：1=受け取れた / 0=つながっていない / -1=つながっているが、今は受け取れない
        //         （0 と -1 の時、out は size 以外を 0 にする）
        // 基盤は、どれかのDLLが呼んでいる間だけ別の作業でパッドを見張る（呼ばれなくなって
        // 数秒で止める）。毎フレーム呼んでよい（軽い）。押しても起こされはしないので、
        // パッドを使うDLLは毎フレーム動く物（段階0）か固定型にする。
        int  (*GetPad)(void* host, int index, MsPadState* out);
    };

    // MsTextApi：文字入力：IME・編集キー・クリップボード・カーソルの点滅
    struct MsTextApi {
        unsigned int size;

        //--- 文字入力 ----------------------------------------------------
        // 文字入力を始める（または位置を更新する）。何度呼んでもよい。
        //   caretX/Y/H はサーフェス内ローカル座標のキャレット（Yは上端）。
        //   ホストが画面座標に直し、IMEの変換窓・候補窓をそこへ寄せる。
        //   allowIme=0 なら IME を使わない（数値欄など）。
        // 文字入力は同時に1つだけ。別のプラグインが始めたら前の持ち主は終わる。
        // キー入力の宛先（フォーカス）が自分でない時、自分のサーフェスでない時は何もしない。
        void (*BeginTextInput)(void* host, int surfaceId, int caretX, int caretY,
                               int caretH, int allowIme);

        // 文字入力を終える（自分が持ち主の時だけ効く）。
        void (*EndTextInput)(void* host);

        // 自分がこのサーフェスで文字入力中か。
        // ホストが勝手に終わらせた時（ホットキー・別の物を触った・別アプリへ
        // 移った・停止/退避など）に0になる。欄はそれを見て取り消しにする。
        int  (*IsTextInputActive)(void* host, int surfaceId);

        // 届いた文字・編集キーを1件取り出す。1=取り出した / 0=空。
        // 持ち主以外が呼んでも何も返らない。
        int  (*PollTextEvent)(void* host, MsTextEvent* out);

        // クリップボードの文字列をUTF-8で得る。入りきらない分は文字の切れ目で切る。
        // 文字入力の持ち主の時だけ読める（常駐DLLが勝手に覗けないように）。
        // 戻り値：書いたバイト数（0=無い／読めない）
        int  (*GetClipboardText)(void* host, char* out, int outSize);

        // クリップボードへUTF-8の文字列を書く。文字入力の持ち主の時だけ効く。
        void (*SetClipboardText)(void* host, const char* utf8);

        // キャレットの点滅の半周期(ms)。OSの設定に従う。0=点滅しない設定。
        int  (*GetCaretBlinkMs)(void* host);
    };

    // MsAssetApi：素材：画像・スプライト・フォント
    struct MsAssetApi {
        unsigned int size;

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

        //--- フォント ----------------------------------------------------------
        // フォントファイル（.ttf / .otf）を、この大きさ（px。6〜128）で読んで番号を返す。
        // 描く時は DrawContext.SetFont(番号) で選ぶ。1つのDLLがいくつ読んでもよい
        // （見出し用・本文用、同じファイルの大きさ違いなど。大きさごとに1つの番号）。
        // path は画像と同じくDLLのフォルダ基準。nullptr か "" なら基盤の文字（Noto Sans JP）をこの大きさで。
        // ・読むのは OnInit で（ファイルを読むので、OnDraw の中では呼ばない）。
        // ・文字の形は、その文字が初めて描かれた時に作る（最初の1回だけ少し重い）。
        // ・同じファイル・同じ大きさは同じ番号（DLLをまたいでも使い回す）。読んだ物は基盤が終わるまで持つ
        //   （止めて起動し直した時も、同じ番号が返る）。
        // ・ファイルの中の最初のファミリを使う。可変フォントは既定の太さ。
        // 戻り値：番号（1以上）/ 0=失敗（ファイルが無い・読めない・大きさが範囲外・数の上限）
        int  (*LoadFont)(void* host, const char* utf8Path, int px);

        //--- 別の作業で読む ------------------------------------------------------
        // 画像を、基盤の別の作業（スレッド）で読む。番号(texIndex)はすぐに返る（0=失敗）。
        // 同期の LoadImage は読み終わるまで戻らず、その間は基盤のループが止まる。基盤は
        // PC全体のマウスとキーの見張りも同じループで回すので、大きいGIFを何枚も読むと
        // PC全体の入力まで固まる。起動時や一覧など、まとめて読む所はこちらを使う。
        // ・読み終わるまで、その番号は描いても何も出ず、GetImageSize / GetImageFrames は 0 を返す。
        //   大きさだけ先に要る時は GetImageFileInfo（ヘッダだけ読む）。
        // ・読み終わる（読めなかった時も）と、頼んだDLLを起こす（OnUpdate が呼ばれる）。
        //   そこで GetImageState を見て受け取る。
        // ・同じパスは LoadImage と同じ番号。読んでいる途中に LoadImage を呼ぶと、その場で読み終える。
        int  (*LoadImageAsync)(void* host, const char* utf8Path);

        // LoadImage / LoadImageAsync でもらった番号の状態。
        // 戻り値：1=描ける / 0=読んでいる途中 / -1=読めなかった・知らない番号
        int  (*GetImageState)(void* host, int texIndex);
    };

    // MsAudioApi：音：読み込み・BGM・効果音
    struct MsAudioApi {
        unsigned int size;

        // 音をロードして再生用のハンドルをもらう（0=失敗）。パスはDLLフォルダ基準。
        // 得たハンドルを PlayBGM / PlaySE に渡して鳴らす（同じパスは二重ロードしない）。
        int  (*LoadSound)(void* host, const char* utf8Path);

        void (*PlayBGM)(void* host, int soundHandle);   // ループ再生（切り替え式）

        void (*StopBGM)(void* host);

        // 効果音を鳴らす。同じ音を重ねて鳴らせる（撃ちっぱなし）。何回呼んでも基盤は止まらないが、
        // 同時に鳴らす数には基盤が上限を持つ：同じ音は8つまで（超えたら、その音の一番古いものを
        // 止めて鳴らし直す）、1つのプラグインは32まで・全体で64まで（超えたら、一番重なっている音の
        // 一番古いものを止めて譲る）。上限を超えるほど詰めて鳴らすと、聞こえ方が変わる。
        void (*PlaySE)(void* host, int soundHandle);
    };

    // MsTimeApi：時間と描き直し：予約・描き直し・常時更新・補間
    struct MsTimeApi {
        unsigned int size;

        //--- 更新と描画の申請（ダーティ制御への参加。すべて任意）------------
        // plugin.json の "updatePolicy" で参加の段階を決める。書かなければ段階0
        // （表示中は毎フレーム更新・描画）で、以下を呼ぶ必要は無い。
        //   "onEvent" … 起こされた時だけ OnUpdate、呼んだら描き直す
        //   "manual"  … 起こされた時だけ OnUpdate、描き直すのは RequestRedraw の時だけ
        // 起こされる時：自分のサーフェスにカーソルが乗った・離れた・動いた・押した、
        //   自分にキーやホットキーが来た、文字入力が届いた、RequestUpdateAfter の時刻が来た。

        // ms 後に1回 OnUpdate を呼んでほしい（0 = 次のフレーム）。
        // 申請は1回で消費される。時間で変わるもの（GIFのコマ・点滅・演出）は、
        // OnUpdate の中で次の時刻を申請し直す。複数回申請したら一番早いものが有効。
        void (*RequestUpdateAfter)(void* host, int ms);

        // 描き直してほしい（段階2で見た目が変わった時に呼ぶ。段階0・1では不要）。
        void (*RequestRedraw)(void* host);

        // 一時的に毎フレーム回す（1）／やめる（0）。段階1以上のDLLが、
        // ゲームのプレイ中だけ普通のゲームループとして動きたい時に使う。
        void (*SetContinuous)(void* host, int on);

        //--- 描画の補間（任意。既定は参加しない）------------------------------
        // 固定型（plugin.json の "updateRate"）で "interpolate": true を書いたプラグインは、
        // 計算は刻みごとのまま、描画は描画の枠ごとに行われる。OnDraw の中でこれを読み、
        // 1つ前の刻みの状態と今の状態の間を、この割合の位置に描けば滑らかになる。
        // 前の状態を覚えておくのはプラグインの仕事。基盤は「どこまで進んだか」を答えるだけ。
        // 戻り値：0.0〜1.0（前の刻み→次の刻み）。参加していなければ常に 1.0。
        float (*GetUpdateAlpha)(void* host);
    };

    // MsSystemApi：その他：停止のお願い・フォルダ・ファイル選択・ホットキーの文字
    struct MsSystemApi {
        unsigned int size;

        // 自分から停止を申し出る。単発で終わる種類のDLLが、仕事を終えたら
        // 常駐から降りるための窓口。実際に止まるのはフレームの切れ目
        //（呼び出しの最中に OnShutdown と FreeLibrary を走らせないため）。
        void (*RequestStop)(void* host);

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

        //--- ホットキーの問い合わせ ------------------------------------------
        // 持ち主と id から、今の割り当てを表示用の文字（"Ctrl+Alt+A" など。記号キーは
        // 今のキーボード配列の刻印）で得る。ユーザーがキー設定で変えていても、
        // 正しいキーを案内できる（チュートリアルや操作説明に使う）。
        //   owner … "_host"（基盤）か、プラグインの plugin.json の name
        //   id    … hotkey.json の id（AddHotkey で足した id も）
        // 戻り値：1=割り当てあり / 0=割り当て無し・見つからない・入りきらない（out は空）
        int  (*GetHotkeyText)(void* host, const char* owner, const char* id, char* out, int outSize);

        //--- 実行中に足すホットキー --------------------------------------------
        // 数が決まっていない物（ユーザーが作った物ごとのキーなど）は、hotkey.json に書けないので
        // 実行中に足す。キー設定の一覧にすぐ並び、ユーザーがキーを付けられる。
        // 押されると hotkey.json の物と同じく OnHotkey(id) が来る。
        // ・同じ id を足し直すと、名前・説明・既定を入れ替える（付いているキーはそのまま）。
        // ・ユーザーが付けたキーは基盤が覚えておく。DLLを止めても、消しても、同じ id を足し直せば戻る。
        //   基盤は足した物を覚えていないので、DLL は起動のたび（OnInit）に足し直す。
        // ・DLLを外すと、足した物も一緒に消える。
        //   id         … DLL の中で一意。保存の鍵なので、名前を変えても同じ id を使い続ける。
        //                hotkey.json と同じ id は使えない
        //   name, desc … キー設定の一覧と詳細欄に出す（desc は nullptr でよい）
        //   defaultKey … 既定のキー（"Ctrl+Alt+1" など）。"" か nullptr なら割り当て無し
        //   flags      … MsHotkeyFlag の組み合わせ（hotkey.json の whileStopped などと同じ性質）
        // 戻り値：1=足した・入れ替えた / 0=失敗（id が空・hotkey.json と同じ id）
        int  (*AddHotkey)(void* host, const char* id, const char* utf8Name, const char* utf8Desc,
                          const char* defaultKey, unsigned int flags);

        // AddHotkey で足したホットキーを消す（hotkey.json の物は消せない）。
        // 戻り値：1=消した / 0=見つからない
        int  (*RemoveHotkey)(void* host, const char* id);

        // 基盤のキー設定を開き、自分のホットキー id の行を「キーを押す」待ちにする。
        // DLL の画面に「キーを付ける」ボタンを置いて、押した人をそのまま付ける所まで連れて行くため
        //（キーを決めるのはユーザーなので、DLL が直接キーを入れる窓口は無い）。
        // 戻り値：1=開いた / 0=その id が無い
        int  (*OpenHotkeySettings)(void* host, const char* id);

        //--- 保存データの置き場所 ------------------------------------------------
        // このプラグインの保存データの置き場所（user\data\<name>）をUTF-8で得る。無ければ作る。
        // ユーザーが作った物・遊んだ記録（セーブ・作ったステッカー・記録・ユーザーの設定）はここに置く。
        // プラグインのフォルダ（GetPluginDir）は配布物の置き場で、更新で上書きされ、配る時に
        // そのまま渡される。こちらは更新でも配る時にも触られず、引き継ぎでまとめて持ち出される。
        // 前の版でプラグインのフォルダに置いていた物は、PluginData.h の MsMoveToDataDir で移せる。
        // 末尾に \ は付かない。戻り値：1=取れた / 0=入りきらない・作れない
        int  (*GetDataDir)(void* host, char* out, int outSize);

        // 基盤の設定画面を開き、自分の設定項目 key（"autoStart" など。plugin.json の defaults の名前）の
        // 行まで送って枠で示す。DLL の画面に「自動で出さない…」のようなボタンを置き、押した人を
        // その項目の所まで連れて行くため（値を決めて Save するのはユーザー。DLL が設定を書く窓口は無い）。
        // 開けるのは自分の項目だけ。戻り値：1=開いた / 0=その項目が無い
        int  (*OpenSettings)(void* host, const char* key);
    };

    // AddHotkey の flags（hotkey.json の同じ名前の項目と同じ意味）
    enum MsHotkeyFlag : unsigned int {
        MS_HOTKEY_WHILE_STOPPED    = 1u << 0,   // 止まっている間も受け取る（押すと起動する）
        MS_HOTKEY_EXCLUSIVE        = 1u << 1,   // 同じキーの後ろの項目へ流さない
        MS_HOTKEY_DELIVER_ON_START = 1u << 2,   // 押して起動した直後にも OnHotkey を配る
        // キーが付いていない間は、キー設定の一覧に出さない（OpenHotkeySettings で開いた時の待機中だけ出る）。
        // 数の多い物（プリセットごとのキーなど）を、使う物だけ一覧に並べるため
        MS_HOTKEY_HIDE_UNASSIGNED  = 1u << 3,
    };

    // 根っこ。プラグインごとに1つ。表は全プラグインで共通。
    struct HostApi {
        unsigned int size;   // sizeof(HostApi)。基盤が入れる
        void* host;          // 基盤の実体＋呼び出し元プラグインを束ねた札。どの関数にも第1引数で渡す
        const MsSurfaceApi* surface;
        const MsInputApi* input;
        const MsTextApi* text;
        const MsAssetApi* asset;
        const MsAudioApi* audio;
        const MsTimeApi* time;
        const MsSystemApi* system;
    };

    //------------------------------------------------------------
    // IPlugin：ホスト→プラグインへの窓口（「呼ぶ」方向）。住所録。
    //------------------------------------------------------------
    //   基盤は IPlugin を0で埋めてから CreatePlugin に渡す。後ろに足した口は、古いDLLでは
    //   nullptr のまま残るので、基盤は nullptr の口を呼ばない（DLLは使わない口を nullptr にしてよい）。
    struct IPlugin {
        void* self;

        // OnInit で HostApi を受け取り、self に保存すること。
        void (*OnInit)(void* self, const HostApi* host);
        void (*OnShutdown)(void* self);

        // 描画の前に呼ばれる。段階0（既定）なら表示中は毎フレーム、段階1以上なら
        // 起こされた時だけ（HostApi の updatePolicy の説明を参照）。
        //
        // 実行FPSは2つの型から選ぶ（plugin.json の上の階層。設計メモ：フレームレート）。
        //   時間型（既定。書かない）… 描画の枠ごとに1回。deltaMs は実際の経過。
        //     【決まり】時間で変わるものは deltaMs で計算し、フレームを数えないこと。
        //     呼ばれる回数はモニター（60Hz・144Hz…）・描画の上限・ダーティ制御で変わるので、
        //     「1フレームに2px」と書くと環境によって速さが変わる。「1秒に120px」なら
        //     120 * deltaMs / 1000。
        //   固定型（"updateRate": 60 など）… 実時間の 1/N 秒ごとに1回。deltaMs は常に 1000/N。
        //     「1回呼ばれたら1フレーム進める」旧来の書き方のまま、どの環境でも同じ速さになる。
        //     1回も呼ばれないフレームも、2回呼ばれるフレームもある。刻みで進んだ時だけ描く。
        //     値は 60・30 など、よく使われるモニター（60・120・240Hz）で割り切れる数がよい。
        // deltaMs はこのプラグインの前回の OnUpdate からの経過時間。眠っていた後は
        // 大きな値（数分〜数時間）が来うるので、物理やAIを持つものは上限を設けること。
        // keepUpdating のものは、基盤のスリープ（放置・ロック・画面の消灯）の間も時間が流れ、
        // 起きた時に眠っていた分がまとめて届く（オフライン報酬と同じ）。
        // 「16msずつ刻んで経過分だけ繰り返す」書き方だと、数時間分で固まるので、
        // 「経過時間×速さ」のように一度に計算すること。途中経過が要る（計測など）なら
        // RequestUpdateAfter で頼めば、スリープ中もその時刻にだけ起こされる。
        // キャラのアニメ進行やAI・タイマー等、描画以外のロジック更新はここで行う。
        // 退避・非表示の間は呼ばれない（defaults.keepUpdating を立てたものは呼ばれ続ける。
        // その間も描画はされない）。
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
        // 基盤が「この機能を受け持つか」を名前で尋ねる。受け持つなら、その機能の表（下の Ms… 構造体）を、
        // 受け持たないなら nullptr を返す。返す表は、DLLが読み込まれている間ずっと同じ物にすること。
        // 知らない名前には nullptr を返す（後から足した名前を古いDLLに尋ねても困らないように）。
        void* (*QueryInterface)(void* self, const char* featureName);
    };

    //------------------------------------------------------------
    // QueryInterface で尋ねる機能の名前と、答える表
    //------------------------------------------------------------
    //   公式のプラグインも同じ名前・同じ決まりで名乗り出る（基盤は特定のプラグインを特別扱いしない）。
    //   表の先頭の size は sizeof の値。後ろに項目を足した時、基盤が古い表を見分けるのに使う。

    // 起動演出：基盤が起動した直後に流す演出を受け持つ。
    //   基盤は起動の後、動いているプラグインに尋ね、最初に答えた1つの演出が終わるまで、
    //   ・そのプラグインのサーフェスを、他のプラグインの物（後から起動した物も）より手前に置き、
    //     キー入力をそのプラグインへ渡す（終わったら、前に受けていた物へ返す）
    //   ・ランチャーを出すのを待つ（演出の手前にランチャーが出ないように）
    //   元に戻す時：そのプラグインが止まった時（RequestStop）／上限の15秒が来た時。
    //   使う人がホットキーやトレイからランチャーを出した時は、ランチャーはすぐ出す（使う人の操作が優先）。
    //   受け持つプラグインは、演出が終わったら RequestStop すること。
    //   PC起動時の自動起動では、ランチャーはもともと出さないので待たない。
#define MS_FEATURE_STARTUP_INTRO "startupIntro"
    struct MsStartupIntro {
        int size;   // sizeof(MsStartupIntro)
    };

    // 入口関数の型と名前。実体はプラグイン側の .cpp が dllexport で定義する。
    typedef int (*CreatePluginFn)(IPlugin* out);
#define MEMESTICKER_ENTRY_NAME "MemeStickerCreatePlugin"

} // extern "C"

//------------------------------------------------------------
// 開発版の印（任意）
//   開発版でビルドしたDLLだけが書き出す関数。基盤は、この印があるDLLだけ、
//   そのDLLの hotkey.json の "debug": true の項目を読み、ランチャーに DEV と出す。
//   他のDLLには関係しない（誰かの開発版を入れても、自分のDLLは普通のまま）。
//   印が無いDLL（前の版で作った物も）は、普通の版として扱う。
//   印はビルドで決まるので、配った後にファイルを書き換えて開発版にはできない。
// 使い方：入口（MemeStickerCreatePlugin）と同じファイルに MEMESTICKER_DEV_MARK を1行書く。
//   Debug ビルドと、MEMESTICKER_DEV_BUILD を定義したビルド（構成 DevRelease）で印が付く。
//   人に配るのは Release。開発版を配るかは作者が決める（お金を足すなどの壊れる操作も入る）。
//------------------------------------------------------------
typedef int (*IsDevBuildFn)();
#define MEMESTICKER_DEV_NAME "MemeStickerIsDevBuild"
#if defined(_DEBUG) || defined(MEMESTICKER_DEV_BUILD)
#define MEMESTICKER_DEV_MARK extern "C" __declspec(dllexport) int MemeStickerIsDevBuild() { return 1; }
#else
#define MEMESTICKER_DEV_MARK
#endif

//------------------------------------------------------------
// 表の並びの固定。並べ替えや途中への追加をすると、ここでビルドが止まる。
// 後ろに足した時は、ここにも1行足す。
//------------------------------------------------------------
#include <cstddef>
#define MS_SLOT(T, first, field, n) \
    static_assert(offsetof(T, field) - offsetof(T, first) == (n) * sizeof(void*), #T "::" #field " の位置が変わった")
// MsSurfaceApi
MS_SLOT(MsSurfaceApi, CreateSurface, CreateSurface, 0);
MS_SLOT(MsSurfaceApi, CreateSurface, MoveSurface, 1);
MS_SLOT(MsSurfaceApi, CreateSurface, GetSurfaceRect, 2);
MS_SLOT(MsSurfaceApi, CreateSurface, SetDraggable, 3);
MS_SLOT(MsSurfaceApi, CreateSurface, BringToFront, 4);
MS_SLOT(MsSurfaceApi, CreateSurface, DestroySurface, 5);
MS_SLOT(MsSurfaceApi, CreateSurface, GetScreenSize, 6);
MS_SLOT(MsSurfaceApi, CreateSurface, IsTopmostAt, 7);
MS_SLOT(MsSurfaceApi, CreateSurface, SnapPlacement, 8);
MS_SLOT(MsSurfaceApi, CreateSurface, SetSurfaceLayer, 9);
MS_SLOT(MsSurfaceApi, CreateSurface, GetSurfaceLayer, 10);
// MsInputApi
MS_SLOT(MsInputApi, GetCursorLocal, GetCursorLocal, 0);
MS_SLOT(MsInputApi, GetCursorLocal, GetWheel, 1);
MS_SLOT(MsInputApi, GetCursorLocal, SetCursorVisible, 2);
MS_SLOT(MsInputApi, GetCursorLocal, ClaimMouseButton, 3);
MS_SLOT(MsInputApi, GetCursorLocal, TakeKeyboardFocus, 4);
MS_SLOT(MsInputApi, GetCursorLocal, IsKeyboardFocused, 5);
MS_SLOT(MsInputApi, GetCursorLocal, GetPad, 6);
// MsTextApi
MS_SLOT(MsTextApi, BeginTextInput, BeginTextInput, 0);
MS_SLOT(MsTextApi, BeginTextInput, EndTextInput, 1);
MS_SLOT(MsTextApi, BeginTextInput, IsTextInputActive, 2);
MS_SLOT(MsTextApi, BeginTextInput, PollTextEvent, 3);
MS_SLOT(MsTextApi, BeginTextInput, GetClipboardText, 4);
MS_SLOT(MsTextApi, BeginTextInput, SetClipboardText, 5);
MS_SLOT(MsTextApi, BeginTextInput, GetCaretBlinkMs, 6);
// MsAssetApi
MS_SLOT(MsAssetApi, GetImageSize, GetImageSize, 0);
MS_SLOT(MsAssetApi, GetImageSize, GetImageFrames, 1);
MS_SLOT(MsAssetApi, GetImageSize, GetImageFileInfo, 2);
MS_SLOT(MsAssetApi, GetImageSize, LoadImage, 3);
MS_SLOT(MsAssetApi, GetImageSize, LoadSprite, 4);
MS_SLOT(MsAssetApi, GetImageSize, LoadFont, 5);
MS_SLOT(MsAssetApi, GetImageSize, LoadImageAsync, 6);
MS_SLOT(MsAssetApi, GetImageSize, GetImageState, 7);
// MsAudioApi
MS_SLOT(MsAudioApi, LoadSound, LoadSound, 0);
MS_SLOT(MsAudioApi, LoadSound, PlayBGM, 1);
MS_SLOT(MsAudioApi, LoadSound, StopBGM, 2);
MS_SLOT(MsAudioApi, LoadSound, PlaySE, 3);
// MsTimeApi
MS_SLOT(MsTimeApi, RequestUpdateAfter, RequestUpdateAfter, 0);
MS_SLOT(MsTimeApi, RequestUpdateAfter, RequestRedraw, 1);
MS_SLOT(MsTimeApi, RequestUpdateAfter, SetContinuous, 2);
MS_SLOT(MsTimeApi, RequestUpdateAfter, GetUpdateAlpha, 3);
// MsSystemApi
MS_SLOT(MsSystemApi, RequestStop, RequestStop, 0);
MS_SLOT(MsSystemApi, RequestStop, OpenFileDialog, 1);
MS_SLOT(MsSystemApi, RequestStop, GetPluginDir, 2);
MS_SLOT(MsSystemApi, RequestStop, GetHotkeyText, 3);
MS_SLOT(MsSystemApi, RequestStop, AddHotkey, 4);
MS_SLOT(MsSystemApi, RequestStop, RemoveHotkey, 5);
MS_SLOT(MsSystemApi, RequestStop, OpenHotkeySettings, 6);
MS_SLOT(MsSystemApi, RequestStop, GetDataDir, 7);
MS_SLOT(MsSystemApi, RequestStop, OpenSettings, 8);
// HostApi
MS_SLOT(HostApi, surface, surface, 0);
MS_SLOT(HostApi, surface, input, 1);
MS_SLOT(HostApi, surface, text, 2);
MS_SLOT(HostApi, surface, asset, 3);
MS_SLOT(HostApi, surface, audio, 4);
MS_SLOT(HostApi, surface, time, 5);
MS_SLOT(HostApi, surface, system, 6);
// DrawContext
MS_SLOT(DrawContext, FillRect, FillRect, 0);
MS_SLOT(DrawContext, FillRect, DrawImage, 1);
MS_SLOT(DrawContext, FillRect, DrawText, 2);
MS_SLOT(DrawContext, FillRect, TextHeight, 3);
MS_SLOT(DrawContext, FillRect, TextWidth, 4);
MS_SLOT(DrawContext, FillRect, DrawImageEx, 5);
MS_SLOT(DrawContext, FillRect, DrawTextColor, 6);
MS_SLOT(DrawContext, FillRect, SetFont, 7);
MS_SLOT(DrawContext, FillRect, SetClip, 8);
MS_SLOT(DrawContext, FillRect, DrawImageRotated, 9);
// IPlugin
MS_SLOT(IPlugin, OnInit, OnInit, 0);
MS_SLOT(IPlugin, OnInit, OnShutdown, 1);
MS_SLOT(IPlugin, OnInit, OnUpdate, 2);
MS_SLOT(IPlugin, OnInit, OnDraw, 3);
MS_SLOT(IPlugin, OnInit, OnHitTest, 4);
MS_SLOT(IPlugin, OnInit, OnKey, 5);
MS_SLOT(IPlugin, OnInit, OnHotkey, 6);
MS_SLOT(IPlugin, OnInit, QueryInterface, 7);
#undef MS_SLOT
