#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vector>
#include <functional>
#include <string>
#include <utility>
#include "Plugin.h"
#include "Json.h"

class SurfaceManager;
class AssetManager;
class AudioManager;
class HotkeyManager;
class TextInput;

// プラグイン識別IDの定数は Plugin.h（kNoFocus / kHostPluginId / kFirstDllId）。

class PluginManager
{
public:
    // plugins フォルダを走査し、見つかった全 DLL をロードして OnInit まで行う。
    // surfaces は CreateSurface 要求の実体が使う（サーフェス台帳への橋渡し）。
    // assets は LoadImage 要求の実体が使う（画像ロード／GPU化への橋渡し）。
    void LoadAll(const std::wstring& pluginDir, SurfaceManager& surfaces, AssetManager& assets, AudioManager& audio);

    // 全プラグインの OnUpdate を呼ぶ（毎フレーム1回、描画の前）。
    // paused=true の時は keepUpdating を立てたプラグインだけ更新する。
    void UpdateAll(double deltaMs, bool paused);

    // フォーカス中プラグインへキー入力を配る。pluginId で宛先を決める。
    // （0=無し→何もしない / 基盤ID→呼ぶ側で処理 / DLLのID→そのDLLのOnKey）
    void DispatchKey(int pluginId, int vk, bool down);

    // ロード済みプラグインが1つでもあるか（アニメ継続の再描画判定用）。
    bool HasPlugins() const { return !m_plugins.empty(); }

    // plugins フォルダを再走査し、増減したDLLだけを反映する（ホットリロード）。
    // ・消えたDLL … 安全に停止して FreeLibrary（認識から外す）
    // ・増えたDLL … ロードして認識に追加（autoStart なら OnInit まで）
    // ・変化なし   … 触らない（動作中のプラグインを中断させない）
    // 同一判定は plugin.json の name。パスやフォルダ名を変えても同じ扱いになる。
    void Reload(const std::wstring& pluginDir, SurfaceManager& surfaces,
                AssetManager& assets, AudioManager& audio);

    // 起動／停止（ロードは保ったまま、動作だけを切り替える）。
    // 停止：所有サーフェスを破棄し OnShutdown を呼ぶ。DLL は解放しない
    // 　　　（＝一覧には残り、いつでも起動し直せる）
    // 起動：OnInit を呼び直す
    // 戻り値は状態が変わったか。
    bool StartPlugin(int pluginId);
    bool StopPlugin(int pluginId);
    bool IsRunning(int pluginId) const;

    // 表示／非表示（動作はそのまま、画面から消すだけ）。
    // 停止とは別の軸：止めずに隠せるので、常駐したまま視界から外せる。
    // 非表示にするとフォーカスも外す（見えないものへ入力を送らない）。
    bool ShowPlugin(int pluginId);
    bool HidePlugin(int pluginId);
    bool IsPluginVisible(int pluginId) const;

    //--- ショートカットによる一時退避 -------------------------------
    // 作業の合間にプラグインを触り、いったん引っ込めて、また出す、という
    // 使い方のための仕組み。ランチャーの表示切替とは意図が違うので履歴を分ける。
    //   退避　　：非表示にしてフォーカスを外し、履歴に積む
    //   1つ復帰：履歴の最後を戻し、フォーカスも返す（すぐ触る前提）
    //   一括復帰：退避した全部を戻す。どれを触るかは決まらないのでフォーカスは触らない
    // ランチャーから表示に戻された・停止された・アンロードされた場合は
    // 履歴から取り除く（既に消えたものを復帰しようとしないため）。
    bool StashPlugin(int pluginId);   // 退避（成功でtrue）
    bool RestoreLastStashed();        // 直近の1つを復帰（フォーカスも返す）
    int  RestoreAllStashed();         // 退避した全部を復帰（戻した数を返す）
    bool HasStashed() const { return !m_stashed.empty(); }

    // pluginId から表示名を引く（見つからなければ空文字）。
    // 基盤の名前は呼ぶ側が持つ（ここはDLLの分だけを答える）。
    std::string DisplayNameOf(int pluginId) const;

    // ロード済みの一覧をIDの昇順で返す（ランチャーの表示用）。
    // 一覧表示用。識別は name、それ以外は人に見せる情報。
    struct PluginInfo {
        int pluginId;
        std::string name;          // ユニークID（識別に使う唯一の項目）
        std::string displayName;   // 一覧に出す名前
        std::string author;        // 詳細に出す作者
        std::string version;       // 詳細に出すバージョン
        std::string description;   // 詳細に出す説明
        int  iconAsset;            // アイコンのアセットハンドル（0=既定アイコン）
        bool running;              // 今動いているか（一覧の表示に使う）
        bool visible;              // 画面に出ているか（停止とは別の軸）
        bool valid = true;         // 読み込めたか。false は操作できない（pluginId=0）
        std::string reason;        // 読み込めなかった理由（valid=false の時だけ）
    };
    // 一覧を返す。includeRejected を立てると、読み込めなかったものを後ろに続ける。
    // 既定で返さないのは、操作できないものが普段の一覧に混ざらないようにするため。
    std::vector<PluginInfo> ListPlugins(bool includeRejected = false) const;

    // 全プラグインをロードの逆順でアンロード（所有サーフェス破棄→OnShutdown→FreeLibrary）。
    void UnloadAll();

    // カーソル位置の供給元を差す。LoadAll より先に呼ぶこと。
    void SetCursorSource(const int* x, const int* y) { m_cursorX = x; m_cursorY = y; }

    // ホイール回転量の供給元を差す。LoadAll より先に呼ぶこと。
    void SetWheelSource(const int* w) { m_wheel = w; }

    // ホットキーの一覧と、ユーザー変更差分の置き場を差す。LoadAll より先に呼ぶこと。
    // 差していなければプラグインのホットキーは読まない（無くても動く）。
    void SetHotkeys(HotkeyManager* hotkeys, const std::wstring& configDir) {
        m_hotkeys = hotkeys;
        m_hotkeyConfigDir = configDir;
    }

    // 発動したホットキーをDLLへ通知する（メインループが TakeFired の結果を配る）。
    // 宛先の決め方は DispatchKey と同じで、pluginId で引く。
    // 停止中のプラグインに来た場合は起動するだけで、通知は配らない
    //（起動すれば OnInit が走るので、そこへ通知まで配ると二重に効いてしまう）。
    // deliverOnStart が立っていれば、停止中から起動した直後にも通知を配る
    //（「押したら立ち上がって、そのまま開く」を1回の操作で済ませる）。
    void DispatchHotkey(int pluginId, const char* id, bool deliverOnStart = false);

    // 一覧の内容が変わった時に呼ばれる。ロード・アンロード・起動・停止で発火する。
    // ホットキー経由の起動など、操作した本人以外の理由でも変わるため、
    // 画面側が取り直すきっかけを毎回手で書かずに済むようにする。
    void SetOnChanged(std::function<void()> fn) { m_onChanged = std::move(fn); }

    // ファイル選択ダイアログを出す手段を差す（ホストのウィンドウ側の仕事）。
    // 戻り値 true のとき outPath に選ばれたパスがUTF-8で入る。
    void SetFileDialogSink(std::function<bool(const std::string& filter,
                                              std::string& outPath)> fn) {
        m_openFileDialog = std::move(fn);
    }

    // カーソルの表示／非表示を実際に行う手段を差す（ホストのウィンドウ側の仕事）。
    void SetCursorVisibilitySink(std::function<void(bool)> fn) {
        m_setCursorVisible = std::move(fn);
    }

    // 文字入力の受付（ホストのウィンドウ側）を差す。LoadAll より先に呼ぶこと。
    // 差していなければ文字入力の窓口は何もしない（無くても動く）。
    void SetTextInput(TextInput* textInput) { m_textInput = textInput; }

    // RequestStop で予約された停止を実行する。フレームの切れ目で呼ぶこと。
    // OnHotkey / OnUpdate の中から直接止めると、呼んでいる最中に OnShutdown と
    // FreeLibrary が走るため、予約しておいて安全な場所で片付ける。
    void ProcessPendingStops();

private:
    // ロード済み1件。self を安定アドレスにするため vector<unique_ptr> ではなく
    // 要素アドレスを固定したいので、下の m_plugins は再確保しない運用にする。
    struct Loaded {
        HMODULE     dll = nullptr;
        IPlugin     plugin = {};
        HostApi     api = {};          // このプラグイン専用の窓口
        SurfaceManager* surfaces = nullptr; // CreateSurface 実体が使う
        AssetManager*   assets = nullptr;   // LoadImage 実体が使う
        AudioManager*   audio = nullptr;    // LoadSound/Play 実体が使う
        PluginManager*  manager = nullptr;  // 自分を管理している側（RequestStop 用）
        const int* wheel = nullptr;         // このフレームのホイール回転量（読むだけ）
        const int* cursorX = nullptr;       // ホストが持つカーソル位置（読むだけ）
        const int* cursorY = nullptr;
        bool running = false;               // 今動いているか（OnInit 済みか）
        bool visible = true;                // 画面に出ているか（動作とは別）
        int  iconAsset = 0;                 // plugin.json の icon を読んだもの（0=無し）
        std::wstring dllDir;                // このDLLがあるフォルダ。素材の相対パス解決の基準
        int  pluginId = 0;                  // 識別ID（読込順の連番。実行時のみ有効）

        // plugin.json 由来（作者が決める不変の情報）
        std::string name;          // ユニークID。config のファイル名・参照キーになる
        std::string displayName;   // 表示名（ランチャー一覧に出す）
        std::string author;         // 作者（表示のみ。識別には使わない）
        std::string version;        // バージョン（文字列。比較はしない＝表示のみ）
        std::string description;   // 説明
        // defaults（plugin.json の defaults 配下。ランチャーから変更できる範囲）
        bool autoStart    = true;  // 起動時に自動で開始するか
        bool focusOnStart = false; // 起動したらフォーカスを取るか
        // ポーズ中も更新を続けるか。ポーズの仕組み自体がまだ無いので json からは
        // 読まない（項目だけ先に置いてある）。
        bool keepUpdating = false;
    };

    // 窓口の実体（C関数）。host トークンから Loaded を復元する。
    static int  ApiCreateSurface(void* host, int pluginSurfaceId, Placement placement);
    static void ApiMoveSurface(void* host, int surfaceId, Placement placement);
    static int  ApiGetSurfaceRect(void* host, int surfaceId, Placement* out);
    static void ApiSetDraggable(void* host, int surfaceId, int draggable);
    static void ApiBringToFront(void* host, int surfaceId);
    static int  ApiGetCursorLocal(void* host, int surfaceId, int* lx, int* ly);
    static int  ApiIsTopmostAt(void* host, int surfaceId);
    static int  ApiGetWheel(void* host);
    static void ApiGetScreenSize(void* host, int* w, int* h);
    static void ApiRequestStop(void* host);
    static void ApiSetCursorVisible(void* host, int visible);
    static int  ApiOpenFileDialog(void* host, const char* filter, char* out, int outSize);
    static int  ApiGetPluginDir(void* host, char* out, int outSize);
    static int  ApiGetImageSize(void* host, int texIndex, int* w, int* h);
    static int  ApiGetImageFileInfo(void* host, const char* utf8Path, int* w, int* h);
    static int  ApiGetImageFrames(void* host, int texIndex, int* frameCount,
                                  int* delaysMs, int maxDelays);
    static void ApiDestroySurface(void* host, int surfaceId);
    static int  ApiLoadImage(void* host, const char* utf8Path);
    static int  ApiLoadSprite(void* host, const char* utf8Path, int cols, int rows);
    static int  ApiLoadSound(void* host, const char* utf8Path);
    static void ApiPlayBGM(void* host, int soundHandle);
    static void ApiStopBGM(void* host);
    static void ApiPlaySE(void* host, int soundHandle);
    static void ApiBeginTextInput(void* host, int surfaceId, int caretX, int caretY,
                                  int caretH, int allowIme);
    static void ApiEndTextInput(void* host);
    static int  ApiIsTextInputActive(void* host, int surfaceId);
    static int  ApiPollTextEvent(void* host, MsTextEvent* out);
    static int  ApiGetClipboardText(void* host, char* out, int outSize);
    static void ApiSetClipboardText(void* host, const char* utf8);
    static int  ApiGetCaretBlinkMs(void* host);

    // plugins\ 以下を再帰的に潜り、見つかった *.dll をすべてロードする
    void LoadFolderRecursive(const std::wstring& dir, SurfaceManager& surfaces, AssetManager& assets, AudioManager& audio);

    // 1個ロード
    void LoadOne(const std::wstring& path, SurfaceManager& surfaces, AssetManager& assets, AudioManager& audio);

    // フォルダを走査して「plugin.json を持つDLL」を列挙するだけ（ロードはしない）。
    // 戻り値の pair は { name, dllパス }。ホットリロードの差分検出に使う。
    static void ScanFolderRecursive(const std::wstring& dir,
        std::vector<std::pair<std::string, std::wstring>>& out);

    // 1個を安全に片付ける（サーフェス破棄 → フォーカス解除 → OnShutdown → FreeLibrary）。
    // 消えた関数を呼ばせないため、この順序は崩さない。
    void UnloadOne(Loaded* ld);

    // name が既にロード済みか
    bool IsLoadedName(const std::string& name) const;

    // 置かれているのに読み込めなかったもの。理由を添えて覚え、一覧に出す。
    // 動かす対象ではないので Loaded とは分ける（DLLも窓口も持たない）。
    struct Rejected {
        std::string  name;          // plugin.json の name（読めていれば）
        std::string  displayName;   // 表示名。無ければ name、それも無ければファイル名
        std::wstring path;          // どのDLLか
        std::string  reason;        // 一覧の詳細に出す文
    };
    std::vector<Rejected> m_rejected;
    void AddRejected(const std::wstring& path, const Json& meta, const char* reason);

    std::vector<Loaded*> m_plugins;   // ポインタ保持＝アドレス安定（トークンに使うため）

    // 次に配るID。単調増加のみで、アンロードしても詰め直さない
    // （フォーカス等が実行中のIDを参照するため、途中で番号が動くと壊れる）。
    int m_nextPluginId = MEMESTICKER_FIRST_DLL_ID;

    // ショートカットで退避したプラグインID。後入れ先出しで戻す。
    std::vector<int> m_stashed;
    void ForgetStashed(int pluginId);   // 履歴から取り除く

    // カーソル位置の供給元（ホストのフックが更新している変数を差す）。
    const int* m_wheel = nullptr;
    const int* m_cursorX = nullptr;
    const int* m_cursorY = nullptr;

    // ホットキーの一覧（所有はホスト側）と、変更差分の置き場。
    HotkeyManager* m_hotkeys = nullptr;
    std::wstring   m_hotkeyConfigDir;

    // 自分から停止を申し出たプラグイン。フレームの切れ目でまとめて片付ける。
    std::vector<int> m_pendingStops;

    std::function<void()> m_onChanged;
    std::function<void(bool)> m_setCursorVisible;
    std::function<bool(const std::string&, std::string&)> m_openFileDialog;

    // カーソルを消したプラグイン（0=誰も消していない）。
    // そのプラグインが止まったら戻す。消したまま行方不明にしないため。
    int  m_cursorHiddenBy = 0;

    // 文字入力の受付（所有はホスト側）。
    TextInput* m_textInput = nullptr;
    void RestoreCursorIfOwnedBy(int pluginId);
    void NotifyChanged() { if (m_onChanged) m_onChanged(); }
};