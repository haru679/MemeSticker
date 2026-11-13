//============================================================
// SettingsPanel — 基盤とプラグインの設定を変える画面
//
//   画面の作りは基盤の画面（ランチャー・キー設定・設定）でそろえる（制作時のメモや資料/UIの方針.md）：
//     1段目 … 画面の名前「設定」と、Save・×
//     2段目 … 検索の欄（abc＝項目の名前、@abc＝プラグインの名前、空白＝and、|＝or、-＝not）と「@ プラグイン」
//     3段目 … 表示の切替（全部・変更済み）
//     列の見出し・一覧（持ち主ごとに見出しと件数。はみ出したら枠を目立たせ、下にまだあれば「▼」）・詳細欄
//
//   基盤の項目を先頭に置き、プラグインは表示名の A-Z 順（キー設定と同じ並び）。
//   動作中・停止中のプラグインを出す。停止中は見出しに薄く「停止中」。読み込めなかったものは出さない
//   （操作できないので。確認はランチャーで行う）。
//
//   一覧の各行は [項目名] [値] [Default]。作者が固定した項目は薄く描き、触れない。
//   既定から変えている項目は、行の左端に目立つ色の帯（何を触ったか分かるように）。
//   詳細欄に、カーソルのある行（無ければ最後に触れた行）の省略しない名前と注記（反映のタイミングなど）。
//   設定はプラグインごとに持ち、保存する。全体の常時描画（検証用）はここには置かない（開発用のキー）。
//
//   変更はその場で効く（効くのが次回起動からの項目もある）。Save で config へ書き、
//   Save せずに閉じたら（×・ホットキー・ランチャーのどれでも）、保存してある状態に戻す。
//   Save と取り消しは、絞り込みに関係なく全部の持ち主が対象。
//============================================================
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <functional>
#include "Placement.h"
#include "UiWidgets.h"

class SurfaceManager;
struct HostLayout;
class PluginManager;
class InputState;
struct HostSettings;
class TextInput;

class SettingsPanel
{
public:
    void Create(SurfaceManager& surfaces, PluginManager& plugins, HostSettings& hostSettings,
                InputState& input, const int& cursorX, const int& cursorY,
                const int& wheelNotches, const std::wstring& configDir);

    // 検索の欄に文字を打つための、基盤の文字入力（キー設定と同じ）
    void SetTextInput(TextInput* text) { m_text = text; }

    bool Update();                       // 毎フレーム。戻り値は再描画が要るか

    // 出す時は一覧を取り直して最前面へ。閉じる時、未保存の変更は捨てる。
    void SetVisible(bool v);
    bool IsVisible() const { return m_visible; }

    // 一覧を取り直す。プラグインの読み込み・アンロード・起動・停止の後に呼ぶ。
    void RefreshRows();

    // 持ち主 owner の項目 key の行まで送って開き、その行を青い枠で示す（DLL の OpenSettings）。
    // 絞り込みは外す。枠は、ほかの行を押すか閉じるまで残す。戻り値：その項目があったか
    bool OpenAt(int owner, const std::string& key);

    // Save した時に呼ぶ処理（main が通知を出す）
    void SetOnSaved(std::function<void()> fn) { m_onSaved = std::move(fn); }

    // 「アプリを終了」を押した時の処理（main がウィンドウを閉じる）
    void SetOnQuit(std::function<void()> fn) { m_onQuit = std::move(fn); }

    // 押すと動く項目（更新・引き継ぎの書き出し／読み込み）を押した時の処理。key は
    // "update" "exportUser" "importUser"。zip を選ばせるのは main
    void SetOnAction(std::function<void(const std::string& key)> fn) { m_onAction = std::move(fn); }

    // モニターのリフレッシュレート。描画の上限の表示（実際に何fpsになるか）に使う。
    void SetRefreshHz(int hz) { m_refreshHz = hz; m_dirty = true; }

    // 基盤の画面（状態表示・通知）の置き場所。値のボタンを押すと位置の変更を始め、
    // もう一度押すと終える。変更中はドラッグで動かせ、離した位置がすぐ保存される
    // （Save・破棄の対象外。起動した時の位置になる）。Default で既定に戻す。
    //   onReset … 戻した位置を画面へ当てる処理
    //   onEdit  … 位置の変更の開始(true)・終了(false)。key は "statusPos" か "notifyPos"
    using EditFn = std::function<void(const std::string& key, bool on)>;
    void SetLayout(HostLayout* layout, std::function<void()> onReset, EditFn onEdit) {
        m_layout = layout; m_onLayoutReset = std::move(onReset); m_onLayoutEdit = std::move(onEdit);
        m_dirty = true;
    }

private:
    void Draw(const DrawContext* dc);
    int  HitTest(const HitTestContext* hc);
    void SaveAll();                      // 変更を config へ書く
    void DiscardAll();                   // 保存していない変更を捨てる（ファイルの状態に戻す）
    void ApplyRowRects();
    void RebuildView();                  // 検索・表示から、一覧に出す行を組み直す
    LONG ListHotBottom() const;          // 一覧のボタンを押せる下端（「▼」の帯の上）
    bool IsChanged(int row) const;       // 既定から変えているか（m_rows の添字）
    bool PumpText();                     // 検索の欄の文字入力（変わったら true）
    void DrawDetail(const DrawContext* dc, const RECT& box);

    // 行の値・既定・固定を、持ち主（基盤 or プラグイン）から引く（row は m_rows の添字）
    struct Value { bool value = false; bool def = false; bool locked = false; bool ok = false; };
    Value ValueOf(int row) const;
    bool  SetValue(int row, bool v);
    bool  ResetValue(int row);

    struct RowRects { RECT name, toggle, reset; };   // i は一覧（m_view）の添字
    RowRects RowLayout(int i) const;

    SurfaceManager* m_surfaces = nullptr;
    PluginManager*  m_plugins = nullptr;
    HostSettings*   m_host = nullptr;
    InputState*     m_input = nullptr;
    TextInput*      m_text = nullptr;
    const int*      m_cursorX = nullptr;
    const int*      m_cursorY = nullptr;
    const int*      m_wheel = nullptr;
    std::wstring    m_configDir;

    int  m_surfaceId = 0;
    bool m_visible = false;      // 既定では出さない（ランチャーかホットキーで開く）
    bool m_dirty = true;
    std::function<void()> m_onSaved;
    std::function<void()> m_onQuit;
    std::function<void(const std::string&)> m_onAction;
    bool m_quitArmed = false;    // 終了を1回押した（もう一度押すと終了。他を押したらやめる）
    bool m_unsaved = false;      // 未保存の変更があるか（Save の表示と、閉じた時の破棄に使う）
    int  m_refreshHz = 0;
    HostLayout* m_layout = nullptr;
    std::function<void()> m_onLayoutReset;
    EditFn      m_onLayoutEdit;
    std::string m_editingKey;      // 位置を変更中の項目（空なら無し）
    void StopLayoutEdit();         // 位置の変更を終える（閉じる時など）
    // 置き場所の項目か（すぐ保存されるので、Save の対象にしない）
    static bool IsLayoutKey(const std::string& key) { return key == "statusPos" || key == "notifyPos"; }

    // 選択肢の項目（基盤）の操作。key ごとに値・次の値・既定・表示を切り替える
    bool        ChoiceIsDefault(const std::string& key) const;
    void        ChoiceNext(const std::string& key);
    void        ChoiceReset(const std::string& key);
    std::string ChoiceLabel(const std::string& key) const;

    // 表示の切替
    enum Filter { kAll = 0, kChanged, kFilterCount };

    UiStyle  m_style;
    UiList   m_list;
    UiButton m_btnSave;
    UiButton m_btnClose;
    UiButton m_btnAt;        // 検索に「@」を足す（プラグインの名前で探す）
    UiButton m_btnFilter[kFilterCount];
    std::vector<UiButton> m_btnToggle;
    std::vector<UiButton> m_btnReset;

    // 検索・表示
    UiTextField m_search;
    UiTextInput m_searchInput;
    HostApi     m_textApi{};
    unsigned long long m_lastTickMs = 0;
    std::string m_appliedQuery;
    int  m_filter = kAll;
    int  m_noteRow = -1;          // 詳細欄に出している行（m_rows の添字。カーソルが外れても残す）
    // OpenAt で示している行（持ち主と key で覚える。一覧を取り直しても同じ行を指すように）
    int         m_markOwner = -1;
    std::string m_markKey;
    bool IsMarked(int row) const;
    int  m_lineHeight = 20;

    // 全部の項目（見出しは持たない）。保存・取り消しはこちらを見る。
    struct Row {
        int         owner = 0;       // MEMESTICKER_HOST_PLUGINID か、プラグインID
        std::string key;             // 項目のキー（基盤は HostSettings のメンバ名）
        std::string label;
        std::string note;            // 反映のタイミングなど。詳細欄に出す
        std::string ownerName;       // 持ち主の名前（見出し・検索・詳細欄）
        bool        running = true;  // 持ち主が動いているか（停止中は見出しに薄く出す）
        bool        choice = false;  // 選択肢から選ぶ項目（押すたびに次へ）。基盤のスリープ等
        bool        action = false;  // 押すと実行するだけの項目（値も既定に戻すも無い）。終了・更新・引き継ぎ
    };
    std::vector<Row> m_rows;

    // 一覧に出す行。見出しか、m_rows の添字。
    struct ViewRow {
        bool        isHeader = false;
        int         row = -1;
        std::string title;
        bool        running = true;
        int         count = 0;
    };
    std::vector<ViewRow> m_view;
};
