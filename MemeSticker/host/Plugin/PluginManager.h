#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vector>
#include <functional>
#include <string>
#include <utility>
#include "Plugin.h"
#include "FrameScheduler.h"
#include "PluginSettings.h"
#include "PluginMeta.h"
#include "Json.h"

class SurfaceManager;
class AssetManager;
class AudioManager;
class FontLibrary;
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

    //--- 更新と描画の判断（設計メモ：ダーティ制御）-------------------------
    // このフレームで更新すべきプラグインの OnUpdate を呼ぶ。
    //   overlayPaused   … オーバーレイ全体を隠している（全員が「見えない」扱い）
    //   forceContinuous … 検証用の常時描画。全員を段階0として扱う
    // 戻り値：描き直しが要るか、何件更新したか。
    // redraw はオーバーレイ、redrawDesktop はデスクトップ層。描き直しは、
    // そのDLLのサーフェスがある層だけに回す（オーバーレイのゲームが毎フレーム描いても、
    // デスクトップ層は止まったまま）。
    // redrawFull は疑似フルスクリーン層。
    struct FrameResult { bool redraw = false; bool redrawDesktop = false; bool redrawFull = false; int updated = 0; };
    FrameResult UpdateAll(long long nowMs, bool overlayPaused, bool forceContinuous);

    // 起こす（入力が来た等）。段階1以上のDLLは、起こされた時だけ更新される。
    // 段階0のDLLは表示中どのみち毎フレーム回るので、起こしても変わらない。
    void Wake(int pluginId);

    // 別の作業で読んでいた画像が終わった（読めた・読めなかった）。GPU識別子の一覧。
    // LoadImageAsync で頼んだDLLを起こす（そのDLLが OnUpdate で受け取る）。
    void OnImagesFinished(const std::vector<int>& gpuIds);

    // ループを毎フレーム回す必要があるか（表示中の段階0・一時的に常時のDLLがある）
    bool NeedsEveryFrame(bool overlayPaused, bool forceContinuous) const;
    // 描かずに更新だけを一定間隔で回すものがあるか（退避中も動き続けるDLL）
    bool NeedsPacedUpdate(bool overlayPaused) const;
    // 一番早い申請時刻（無ければ WakeTimer::kNone）
    long long NextWakeAt(bool overlayPaused) const;
    // OnUpdate を呼んだ回数の累計（状態表示で、フォーカス中のプラグインの回数を出すため）。
    // 無いIDなら -1
    long long UpdateCountOf(int pluginId) const;
    // このプラグインが描き直しを求めた回数の累計（画面全体の描画回数ではなく、
    // このプラグインの都合で描いた回数）。無いIDなら -1
    long long RedrawCountOf(int pluginId) const;

    // ループを回し続けている理由（状態表示用）。1件＝名前と理由（「固定60/s」など）
    struct AwakeEntry {
        std::string name, why;
        bool operator==(const AwakeEntry& o) const { return name == o.name && why == o.why; }
    };
    std::vector<AwakeEntry> AwakeList(bool overlayPaused, bool forceContinuous) const;

    //--- 既定値の設定（設定画面から使う）----------------------------------
    // plugin.json の defaults と、ユーザーの差分（config/<name>/config.json）。
    struct SettingInfo {
        std::string key, label, note;
        bool value = false;      // 今使っている値
        bool defValue = false;   // 作者の既定
        bool locked = false;     // 作者が固定（変えられない）
    };
    std::vector<SettingInfo> Settings(int pluginId) const;
    // 値を変える（その場で効く項目は、その場で効く）。固定・無いプラグインは false
    bool SetSetting(int pluginId, const std::string& key, bool value);
    bool ResetSetting(int pluginId, const std::string& key);
    // 差分を config/<name>/config.json へ書く。差分が無ければファイルを消す
    bool SaveSettings(int pluginId);
    // 保存していない変更を捨てる（ファイルの状態に戻す）
    void ReloadSettings(int pluginId);
    // config フォルダ（SetHotkeys で差したもの）
    const std::wstring& ConfigDir() const { return m_hotkeyConfigDir; }

    // 保存データの置き場所の根（user\data）。各プラグインは <根>\<name> を使う（GetDataDir）
    void SetDataRoot(const std::wstring& dir) { m_dataRoot = dir; }

    // 基盤のスリープ（放置・ロック・画面の消灯）。眠っている間は誰も描かず、
    // keepUpdating のものだけを頼まれた時刻に起こす。眠る時、keepUpdating でないものは
    // 経過を0から始め直す（起きた時に眠っていた分を渡さない）。
    // keepUpdating のものには、起きた時に眠っていた分の実時間がまとめて届く。
    void SetAsleep(bool asleep);
    bool IsAsleep() const { return m_asleep; }

    // 時刻の供給元（ホストがループの頭で更新する値を読む）。RequestUpdateAfter の基準。
    void SetClockSource(const long long* nowMs) { m_nowMs = nowMs; }

    // フォーカス中プラグインへキー入力を配る。pluginId で宛先を決める。
    // （0=無し→何もしない / 基盤ID→呼ぶ側で処理 / DLLのID→そのDLLのOnKey）
    void DispatchKey(int pluginId, int vk, bool down);

    // マウスボタン（右・中）を専有しているプラグイン。動いていて表示中のものだけ（0=無し）。
    // フックはこれを見て、そのボタンを他のアプリへ渡さずにこのプラグインへ届ける
    int  ButtonClaimOwner(int vk) const;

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

    // 機能を受け持つプラグインを探す（QueryInterface で名前を尋ねる）。
    // 動いているものから、読み込んだ順で最初に答えた1つの ID を返す（無ければ0）。
    // 返ってきた表は持たない（DLLが外れると無くなるため。必要な時に尋ね直す）
    int FindRunningWithFeature(const char* featureName) const;

    // そのプラグインのサーフェスを、いる台帳ごとに一番手前へ（基盤の決まりで並べ直す時に使う）
    void BringPluginToFront(int pluginId);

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
    int  StashAll();                  // 表示中で動いている全部を退避（しまった数を返す）
    bool HasStashed() const { return !m_stashed.empty(); }

    // pluginId から表示名を引く（見つからなければ空文字）。
    // 基盤の名前は呼ぶ側が持つ（ここはDLLの分だけを答える）。
    std::string DisplayNameOf(int pluginId) const;
    // plugin.json の icon のファイルの場所（無ければ空）。ウィンドウのアイコン（Alt+Tab 等）に使う
    std::wstring IconPathOf(int pluginId) const;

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
        bool sdkChecked = false;   // SDK の版を確かめたか（DLLを開く前に読めなかった物は false）
        unsigned int sdkVersion = 0;   // DLLが作られた SDK の版（0=版を答えない古いDLL）
        std::wstring dir;          // DLL のあるフォルダ（更新で、どのプラグインの物かを見分ける）
        std::vector<std::string> contentTags;   // 中身の注意（plugin.json の contentTags）
        PluginMeta::Permissions permissions;    // 作者の許可（書かれていなければ declared=false）
        bool devBuild = false;     // 開発版のDLLか（ランチャーに DEV と出す）
        std::wstring creditsPath;  // 素材のクレジット（credits.txt。無ければ空）
        bool blocked = false;      // 中身の注意で読み込まない設定に当たった（失敗ではない。valid=false）
    };
    // 一覧を返す。includeRejected を立てると、読み込めなかったものを後ろに続ける。
    // 既定で返さないのは、操作できないものが普段の一覧に混ざらないようにするため。
    std::vector<PluginInfo> ListPlugins(bool includeRejected = false) const;

    // 全プラグインをロードの逆順でアンロード（所有サーフェス破棄→OnShutdown→FreeLibrary）。
    void UnloadAll();

    // 読み込まない中身の注意（contentTags）。LoadAll より先に差す。
    // 当てはまるプラグインは DLL を開かずに見送り、理由を添えて「読み込めなかった物」に並べる
    void SetBlockedTags(const std::vector<std::string>& tags) { m_blockedTags = tags; }
    const std::vector<std::string>& BlockedTags() const { return m_blockedTags; }
    // 設定を変えた後に呼ぶ。新しく当てはまる物を外し、当てはまらなくなった物を読み込む
    void ApplyBlockedTags(const std::vector<std::string>& tags, const std::wstring& pluginDir,
                          SurfaceManager& surfaces, AssetManager& assets, AudioManager& audio);

    // 1つだけアンロードする（一覧からも外す）。DLL を置き換える前に、掴んでいる DLL を手放すため。
    // 読み直すには Reload。プラグインの呼び出しの中からは呼ばない（自分を消すことになる）
    bool UnloadPlugin(int pluginId);

    // デスクトップ層の台帳を差す。LoadAll より先に呼ぶこと。
    // DLLの窓口はサーフェスIDで、通常の台帳とこの台帳の両方を引く
    //（層を移ったサーフェスも、同じIDのまま触れる）。
    void SetDesktopSurfaces(SurfaceManager* desktop) { m_desktop = desktop; }
    // デスクトップ層の物が、その点で他のアプリに隠れていないかを確かめる手段を差す
    //（Z順をたどるのはホストの Windows 依存の部分。差していなければ隠れていないとみなす）
    void SetDesktopVisibleQuery(std::function<bool(int x, int y)> fn) { m_desktopVisibleAt = std::move(fn); }

    // 疑似フルスクリーン層の台帳を差す。LoadAll より先に呼ぶこと（デスクトップ層と同じ扱い）
    void SetFullscreenSurfaces(SurfaceManager* full) { m_full = full; }
    // 疑似フルスクリーンのウィンドウが、その点で他のアプリに隠れていないか（IsTopmostAt で使う）
    void SetFullscreenVisibleQuery(std::function<bool(int x, int y)> fn) { m_fullVisibleAt = std::move(fn); }

    // カーソル位置の供給元を差す。LoadAll より先に呼ぶこと。
    void SetCursorSource(const int* x, const int* y) { m_cursorX = x; m_cursorY = y; }

    // ホイール回転量の供給元を差す。LoadAll より先に呼ぶこと。
    void SetWheelSource(const int* w) { m_wheel = w; }

    // フォントの一覧（所有はホスト側）を差す。LoadAll より先に呼ぶこと。差していなければ LoadFont は 0
    void SetFonts(FontLibrary* fonts) { m_fonts = fonts; }

    // ホットキーの一覧と、ユーザー変更差分の置き場（config フォルダ）を差す。
    // LoadAll より先に呼ぶこと。差していなければ、ホットキーも既定値の差分も読まない。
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
    // DLL の OpenHotkeySettings で、キー設定を開く手段（main が差す。PluginManager は画面を知らない）
    void SetOpenHotkeySettings(std::function<bool(int owner, const std::string& id)> fn) { m_openHotkeySettings = std::move(fn); }
    // DLL の OpenSettings で、設定画面をその項目の行で開く手段（main が差す）
    void SetOpenSettings(std::function<bool(int owner, const std::string& key)> fn) { m_openSettings = std::move(fn); }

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

    // キーボードの受け取りを実際に行う手段を差す（ホストのウィンドウ側の仕事）。
    //   take      … オーバーレイ（fullscreen なら疑似フルスクリーンのウィンドウ）を前面にする。できたら true
    //   isFocused … オーバーレイか疑似フルスクリーンのウィンドウが今前面か
    void SetKeyboardFocusSink(std::function<bool(bool fullscreen)> take, std::function<bool()> isFocused) {
        m_takeKeyboard = std::move(take);
        m_isKeyboardFocused = std::move(isFocused);
    }

    // ゲームパッドの読み口（ホスト側の手段）。index は GetPad と同じ。戻り値：つながっていたか
    void SetPadSource(std::function<bool(int index, MsPadState& out)> fn) { m_padSource = std::move(fn); }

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
        SurfaceManager* surfaces = nullptr; // CreateSurface 実体が使う（作る先はいつもここ）
        SurfaceManager* desktop = nullptr;  // デスクトップ層の台帳（層を移ったサーフェスがいる）
        SurfaceManager* fullscreen = nullptr;  // 疑似フルスクリーン層の台帳
        AssetManager*   assets = nullptr;   // LoadImage 実体が使う
        AudioManager*   audio = nullptr;    // LoadSound/Play 実体が使う
        FontLibrary* fonts = nullptr; // LoadFont 実体が使う
        PluginManager*  manager = nullptr;  // 自分を管理している側（RequestStop 用）
        const int* wheel = nullptr;         // このフレームのホイール回転量（読むだけ）
        const int* cursorX = nullptr;       // ホストが持つカーソル位置（読むだけ）
        const int* cursorY = nullptr;
        bool running = false;               // 今動いているか（OnInit 済みか）
        bool visible = true;                // 画面に出ているか（動作とは別）
        int  iconAsset = 0;                 // plugin.json の icon を読んだもの（0=無し）
        std::wstring iconPath;              // そのファイルの場所（空=無し）
        std::wstring dllDir;                // このDLLがあるフォルダ。素材の相対パス解決の基準
        int  pluginId = 0;                  // 識別ID（読込順の連番。実行時のみ有効）

        // plugin.json 由来（作者が決める不変の情報）
        std::string name;          // ユニークID。config のファイル名・参照キーになる
        std::string displayName;   // 表示名（ランチャー一覧に出す）
        std::string author;         // 作者（表示のみ。識別には使わない）
        std::string version;        // バージョン（文字列。比較はしない＝表示のみ）
        std::string description;   // 説明
        std::vector<std::string> contentTags;   // 中身の注意
        PluginMeta::Permissions permissions;    // 作者の許可
        std::wstring creditsPath;  // credits.txt（無ければ空）
        unsigned int sdkVersion = 0;   // DLLが作られた SDK の版（ランチャーで基盤の版と見比べる）
        bool devBuild = false;     // 開発版の印があるDLLか（Plugin.h の MEMESTICKER_DEV_MARK）
        // defaults（plugin.json の defaults 配下。ランチャーから変更できる範囲）
        bool autoStart    = true;  // 起動時に自動で開始するか
        bool focusOnStart = false; // 起動したらフォーカスを取るか
        // 退避・非表示の間も更新を続けるか（原則A の選択。描画はどちらでも止まる）。
        bool keepUpdating = false;

        // 設定画面で「常時描画にする」が選ばれている（updatePolicy を段階0として扱う）
        bool forceContinuous = false;

        // 上の4つの、作者の既定・固定・ユーザーの差分（PluginSettings.h の DefaultSettingKeys の順）。
        // 実際に使う値は ApplySettings で autoStart 等へ書き写す。
        static const int kSettingCount = 4;
        DefaultSetting settings[kSettingCount];

        // ダーティ制御への参加（plugin.json の updatePolicy。defaults の外＝作者の申告）
        UpdatePolicy policy = UpdatePolicy::Always;
        bool      continuous = false;       // SetContinuous(1) 中
        WakeTimer wake;                     // RequestUpdateAfter の申請
        bool      woken = false;            // 入力などで起こされた
        bool      redrawRequested = false;  // RequestRedraw が呼ばれた
        long long lastUpdateMs = -1;        // 前回の OnUpdate の時刻（-1=次は経過0から始める）

        // 実行FPS（plugin.json の updateRate。0=時間型、N=固定型で1/N秒ごと）
        int        updateRate = 0;
        bool       interpolate = false;     // 固定型で、描画の補間に参加する（plugin.json の interpolate）
        FixedClock clock;                   // 固定型の時計（実時間を貯めて刻む）
        long long  updateCalls = 0;         // OnUpdate を呼んだ回数の累計（状態表示用）
        long long  redrawCalls = 0;         // このプラグインが描き直しを求めた回数の累計（状態表示用）
    };

    // 既定値の設定の内部処理
    static int  SettingIndex(const std::string& key);   // DefaultSettingKeys の添字（無ければ -1）
    void LoadSettingOverrides(Loaded* ld);               // config/<name>/config.json を読む
    static void ApplySettings(Loaded* ld);              // 実際に使う値を各項目へ書き写す
    Loaded* Find(int pluginId);
    const Loaded* Find(int pluginId) const;

    // このフレームでの状態（判断は FrameScheduler.h の純粋な関数に任せる）
    PluginFrameState FrameStateOf(const Loaded* ld, bool overlayPaused, long long nowMs) const;

    // このプラグインが持つサーフェスか。サーフェスIDを受け取る窓口の入口で確かめる。
    // IDは全プラグインと基盤で通しの連番なので、他人の番号も有効に見えてしまうため。
    static bool OwnsSurface(const Loaded* ld, int surfaceId);
    // サーフェスIDがいる台帳（通常かデスクトップ層）。どちらにも無ければ nullptr
    static SurfaceManager* LedgerOf(const Loaded* ld, int surfaceId);
    // このDLLのサーフェスがいる全部の台帳に、同じことをする（消す・見せる/隠す）
    template <typename Fn> static void ForEachLedger(Loaded* ld, Fn fn) {
        if (ld->surfaces) fn(*ld->surfaces);
        if (ld->desktop)  fn(*ld->desktop);
        if (ld->fullscreen) fn(*ld->fullscreen);
    }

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
    static int  ApiLoadImageAsync(void* host, const char* utf8Path);
    static int  ApiGetImageState(void* host, int texIndex);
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
    static void ApiRequestUpdateAfter(void* host, int ms);
    static void ApiRequestRedraw(void* host);
    static void ApiSetContinuous(void* host, int on);
    static int  ApiGetHotkeyText(void* host, const char* owner, const char* id, char* out, int outSize);
    static int  ApiAddHotkey(void* host, const char* id, const char* utf8Name, const char* utf8Desc,
        const char* defaultKey, unsigned int flags);
    static int  ApiRemoveHotkey(void* host, const char* id);
    static int  ApiOpenHotkeySettings(void* host, const char* id);
    static int  ApiOpenSettings(void* host, const char* key);
    static int  ApiGetDataDir(void* host, char* out, int outSize);
    static float ApiGetUpdateAlpha(void* host);
    static int   ApiSnapPlacement(void* host, Placement in, Placement* out);
    static int   ApiSetSurfaceLayer(void* host, int surfaceId, int layer);
    static int   ApiGetSurfaceLayer(void* host, int surfaceId);
    static int   ApiClaimMouseButton(void* host, int vk, int claim);
    static int   ApiTakeKeyboardFocus(void* host, int surfaceId);
    static int   ApiIsKeyboardFocused(void* host);
    static int   ApiGetPad(void* host, int index, MsPadState* out);
    static int   ApiLoadFont(void* host, const char* utf8Path, int px);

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
        std::string  author;        // plugin.json の author・version（読めていれば。詳細に出す）
        std::string  version;
        std::wstring path;          // どのDLLか
        std::string  reason;        // 一覧の詳細に出す文
        bool         sdkChecked = false;   // SDK の版を確かめたか
        unsigned int sdkVersion = 0;
        std::vector<std::string> contentTags;
        bool         blocked = false;      // 中身の注意で見送った（失敗ではない）
    };
    std::vector<Rejected> m_rejected;
    std::vector<std::string> m_blockedTags;   // 読み込まない中身の注意
    // sdkChecked … SDK の版まで確かめた時だけ立てる（版の合わない物は、ランチャーで版を見比べられるように）
    void LoadHotkeyOverrides(Loaded* ld);   // ユーザーのキーの変更差分を当てる
    void AddRejected(const std::wstring& path, const Json& meta, const char* reason,
        bool sdkChecked = false, unsigned int sdkVersion = 0, bool blocked = false);

    std::vector<Loaded*> m_plugins;   // ポインタ保持＝アドレス安定（トークンに使うため）

    // 次に配るID。単調増加のみで、アンロードしても詰め直さない
    // （フォーカス等が実行中のIDを参照するため、途中で番号が動くと壊れる）。
    int m_nextPluginId = MEMESTICKER_FIRST_DLL_ID;

    // ショートカットで退避したプラグインID。後入れ先出しで戻す。
    std::vector<int> m_stashed;
    void ForgetStashed(int pluginId);   // 履歴から取り除く

    // カーソル位置の供給元（ホストのフックが更新している変数を差す）。
    const int* m_wheel = nullptr;
    FontLibrary* m_fonts = nullptr;
    const int* m_cursorX = nullptr;
    const int* m_cursorY = nullptr;

    // ホットキーの一覧（所有はホスト側）と、変更差分の置き場。
    HotkeyManager* m_hotkeys = nullptr;
    std::wstring   m_hotkeyConfigDir;
    std::wstring   m_dataRoot;          // 保存データの置き場所の根（user\data）

    // 自分から停止を申し出たプラグイン。フレームの切れ目でまとめて片付ける。
    std::vector<int> m_pendingStops;

    // 別の作業で読んでいる画像と、読み終わったら起こすDLL
    struct ImageWaiter { int gpuId; int pluginId; };
    std::vector<ImageWaiter> m_imageWaiters;

    std::function<void()> m_onChanged;
    std::function<bool(int owner, const std::string& id)> m_openHotkeySettings;
    std::function<bool(int owner, const std::string& key)> m_openSettings;
    std::function<void(bool)> m_setCursorVisible;
    std::function<bool(bool)> m_takeKeyboard;    // キーボードの受け取り（ホスト側の手段）
    std::function<bool()> m_isKeyboardFocused;
    std::function<bool(int, MsPadState&)> m_padSource;
    std::function<bool(const std::string&, std::string&)> m_openFileDialog;

    // カーソルを消したプラグイン（0=誰も消していない）。
    // そのプラグインが止まったら戻す。消したまま行方不明にしないため。
    int  m_cursorHiddenBy = 0;

    // マウスボタンを専有しているプラグイン（[0]=右 / [1]=中。0=無し）。止まったら外す
    int  m_buttonClaim[2] = {};
    static int ButtonSlot(int vk) { return vk == VK_RBUTTON ? 0 : (vk == VK_MBUTTON ? 1 : -1); }
    void ReleaseButtonClaimsOf(int pluginId);

    // 文字入力の受付（所有はホスト側）。
    TextInput* m_textInput = nullptr;

    // デスクトップ層の台帳（所有はホスト側）と、その点で見えているかの問い合わせ
    SurfaceManager* m_desktop = nullptr;
    std::function<bool(int, int)> m_desktopVisibleAt;
    // 疑似フルスクリーン層の台帳（所有はホスト側）と、その点で見えているかの問い合わせ
    SurfaceManager* m_full = nullptr;
    std::function<bool(int, int)> m_fullVisibleAt;

    // 時刻（ホストがループの頭で更新する）。無ければ0として扱う。
    const long long* m_nowMs = nullptr;
    bool m_asleep = false;           // 基盤がスリープ中か
    long long NowMs() const { return m_nowMs ? *m_nowMs : 0; }
    void RestoreCursorIfOwnedBy(int pluginId);
    void NotifyChanged() { if (m_onChanged) m_onChanged(); }
};
