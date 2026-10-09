//============================================================
// SettingsPanel — 基盤とプラグインの設定を変える画面
//
//   キー設定画面（HotkeyPanel）と同じ作り。基盤の項目を先頭に置き、
//   プラグインごとに見出しを挟む（見出しの文字は plugin.json の displayName）。
//   動作中・停止中のプラグインを出す。読み込めなかったものは出さない
//   （操作できないので。確認はランチャーで行う）。
//
//   一覧の各行は [項目名] [ON/OFF] [既定に戻す]。作者が固定した項目は薄く描き、触れない。
//   設定はプラグインごとに持ち、保存する。全体の常時描画（検証用）はここには置かず、
//   Ctrl+Alt+G でのその場限りの切り替えにする。
//   下の欄に、カーソルのある行の注記（反映のタイミングなど）を出す。
//
//   変更はその場で効く（効くのが次回起動からの項目もある）。Save で config へ書き、
//   Save せずに閉じたら（✕・ホットキー・ランチャーのどれでも）、保存してある状態に戻す。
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

class SettingsPanel
{
public:
    void Create(SurfaceManager& surfaces, PluginManager& plugins, HostSettings& hostSettings,
                InputState& input, const int& cursorX, const int& cursorY,
                const int& wheelNotches, const std::wstring& configDir);

    bool Update();                       // 毎フレーム。戻り値は再描画が要るか

    // 出す時は一覧を取り直して最前面へ。閉じる時、未保存の変更は捨てる。
    void SetVisible(bool v);
    bool IsVisible() const { return m_visible; }

    // 一覧を取り直す。プラグインの読み込み・アンロード・起動・停止の後に呼ぶ。
    void RefreshRows();

    // Save した時に呼ぶ処理（main が通知を出す）
    void SetOnSaved(std::function<void()> fn) { m_onSaved = std::move(fn); }

    // 「アプリを終了」を押した時の処理（main がウィンドウを閉じる）
    void SetOnQuit(std::function<void()> fn) { m_onQuit = std::move(fn); }

    // モニターのリフレッシュレート。描画の上限の表示（実際に何fpsになるか）に使う。
    void SetRefreshHz(int hz) { m_refreshHz = hz; m_dirty = true; }

    // 基盤の画面（状態表示・通知）の置き場所。値のボタンを押すと位置の変更を始め、
    // もう一度押すと終える。変更中はドラッグで動かせ、離した位置がすぐ保存される
    // （Save・破棄の対象外。起動した時の位置になる）。Reset で既定に戻す。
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

    // 行の値・既定・固定を、持ち主（基盤 or プラグイン）から引く
    struct Value { bool value = false; bool def = false; bool locked = false; bool ok = false; };
    Value ValueOf(int row) const;
    bool  SetValue(int row, bool v);
    bool  ResetValue(int row);

    struct RowRects { RECT name, toggle, reset; };
    RowRects RowLayout(int i) const;

    SurfaceManager* m_surfaces = nullptr;
    PluginManager*  m_plugins = nullptr;
    HostSettings*   m_host = nullptr;
    InputState*     m_input = nullptr;
    const int*      m_cursorX = nullptr;
    const int*      m_cursorY = nullptr;
    const int*      m_wheel = nullptr;
    std::wstring    m_configDir;

    int  m_surfaceId = 0;
    bool m_visible = false;      // 既定では出さない（ランチャーかホットキーで開く）
    bool m_dirty = true;
    std::function<void()> m_onSaved;
    std::function<void()> m_onQuit;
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

    UiStyle  m_style;
    UiList   m_list;
    UiButton m_btnSave;
    UiButton m_btnClose;
    std::vector<UiButton> m_btnToggle;
    std::vector<UiButton> m_btnReset;

    // 表示する行。見出しは押せない行で、key を持たない。
    struct Row {
        int         owner = 0;       // MEMESTICKER_HOST_PLUGINID か、プラグインID
        std::string key;             // 項目のキー（基盤は HostSettings のメンバ名）
        std::string label;
        std::string note;            // 反映のタイミングなど。下の欄に出す
        bool        isHeader = false;
        bool        choice = false;  // 選択肢から選ぶ項目（押すたびに次へ）。基盤のスリープ等
        bool        action = false;  // 押すと実行するだけの項目（値も既定に戻すも無い）。終了
    };
    std::vector<Row> m_rows;
};
