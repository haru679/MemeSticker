//============================================================
// HotkeyPanel — ホットキーの割り当てを変える画面（キー設定）
//
//   基盤とプラグインのホットキーを1枚にまとめて出す。
//
//   画面の作りは基盤の画面（ランチャー・キー設定・設定）でそろえる：
//     1段目 … 画面の名前「キー設定」と、Reload・Save・×
//     2段目 … 検索の欄と、記号を足すボタン（@ プラグイン・# キー）
//     3段目 … 表示の切替（全部・割り当て済み・なし・重なり）と、並びの切替（持ち主ごと・名前順）
//     列の見出し・一覧・詳細欄
//
//   一覧の各行は [機能名] [実行] [今の割り当て] [Clear] [Default]。Default は既定から変えている時だけ出す。
//   「実行」はホットキーを押したのと同じことをするボタン。使う頻度が低くて
//   キーを割り当てるほどではない機能を、この画面から呼べるようにする。
//   割り当ての欄を押すと「待機中」になり、次に押したキーがそのまま入る。Esc で取りやめ。
//
//   表示の既定は「全部」。キーの無い機能も最初から並べて、キーを付けられる・「実行」で呼べることに
//   気づけるようにする。普段使う物だけ見たい時は「割り当て済み」。
//   並びが「持ち主ごと」の時は、持ち主が変わるところに見出し（plugin.json の displayName）と数を挟む。
//
//   検索の書き方は UiQuery（語＝名前、@語＝プラグインの名前、#語＝キー、空白＝and、|＝or、-＝not）。
//   記号を覚えていなくても、欄の横のボタンで記号を足せる。欄に触れている間は、詳細欄に書き方を出す。
//
//   キーの重なり（HotkeyManager::Conflict）は3つに分けて見せる：
//     重なり   … 同じキーで両方が動く（わざと重ねてもよい）。注意の色
//     専有     … 自分が先に受けて、同じキーの後ろの機能を止めている。注意の色
//     効かない … 前の「専有」に止められていて動かない。問題の色（直さないと動かない）
//
//   詳細欄（行を押すと出る）：省略しない名前と持ち主、性質の札（普通と違う所だけ：開発用・専有・
//   停止中も効く・押すと起動して開く）、説明（hotkey.json の desc）、重なっている時だけその状態と直し方。
//   開発用の機能（hotkey.json の debug）は、名前の色と札で自動で分かる（名前に書かなくてよい）。
//
//   見せる量の決まり：基本の操作（名前で探す・押して割り当てる）は文字で丁寧に、知らなくても使える
//   近道（検索の記号）は記号と短い英語で軽く。見れば分かる事（重なっていない・キーが無い）は書かない。
//
//   変更はその場で効く。Save で config/<持ち主>/hotkey.json へ書く（既定は
//   hotkey.json に残るので、いつでも戻せる）。Save せずに閉じたら（×・ホットキー・
//   ランチャーのどれでも）、保存してある状態に戻す。Save と取り消しは、絞り込みに関係なく全部の持ち主が対象。
//
//   ランチャーとは別のサーフェスに置く。台帳の移動・重なり順・表示切替を
//   そのまま使うため、1枚に詰め込まない。
//============================================================
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <functional>
#include "Placement.h"
#include "UiWidgets.h"
#include "HotkeyManager.h"

class SurfaceManager;
class InputState;
class TextInput;

class HotkeyPanel
{
public:
    void Create(SurfaceManager& surfaces, HotkeyManager& hotkeys,
                InputState& input, const int& cursorX, const int& cursorY,
                const int& wheelNotches, const std::wstring& configDir);

    // 検索の欄に文字を打つための、基盤の文字入力（プラグインと同じ仕組みを、基盤の持ち主として使う）
    void SetTextInput(TextInput* text) { m_text = text; }

    bool Update();                       // 毎フレーム。戻り値は再描画が要るか

    void SetVisible(bool v);
    bool IsVisible() const { return m_visible; }

    // キー待ち中か。待っている間、フックは押されたキーをここへ渡す。
    bool IsCapturing() const { return m_capturing; }

    // 待機中に押されたキーを受け取る。Esc なら取りやめ。
    // 修飾キーだけの押下は主キー待ちとして無視する。
    // 戻り値：待機を終えたか（フック側はこれを見て消費を判断する）
    bool OnCaptureKey(int mods, int vk);

    // owner（プラグインID）から表示名と name を引く手段を差す。
    // 見出しの文字と、config のファイル名（<name>_hotkey.json）に使う。
    // 基盤のぶんは自分で答えるので、問い合わせるのは DLL の分だけ。
    using OwnerLookup = std::function<bool(int owner, std::string& displayName,
                                           std::string& name)>;
    // 差した時点で一覧を組み直す。Create より後に差しても見出しが正しく出るように
    // （呼ぶ順番に依存させない）。Create 前なら一覧がまだ無いので何もしない。
    void SetOwnerLookup(OwnerLookup fn) {
        m_ownerLookup = std::move(fn);
        if (m_hotkeys) RefreshRows();
    }

    // 一覧を取り直す。プラグインの読み込み・アンロードの後に呼ぶ。
    void RefreshRows();

    // 画面を出し、その機能の行を選んで「キーを押す」待ちにする（DLL の「キーを付ける」ボタンから）。
    // 検索・表示の絞り込みは解いて、行が見える所までスクロールする。無い機能なら false
    bool OpenAt(int owner, const std::string& id);

    // 「実行」を押した時に呼ぶ処理（main がホットキーを押したのと同じ経路で実行する）
    using RunFn = std::function<void(int owner, const std::string& id)>;
    void SetOnRun(RunFn fn) { m_onRun = std::move(fn); }

    // 保存した時に呼ぶ処理（main が通知を出す）
    void SetOnSaved(std::function<void()> fn) { m_onSaved = std::move(fn); }

    // Reload を押した時に呼ぶ処理（main がプラグインと hotkey.json を読み直す。基盤の Reload と同じ）
    void SetOnReload(std::function<void()> fn) { m_onReload = std::move(fn); }

private:
    // 表示の切替
    // 既定は「全部」（キーの無い物も見えていないと、足せることに気づけない）。並びも全部を一番左に
    enum Filter { kAll = 0, kAssigned, kUnassigned, kConflict, kFilterCount };
    // 並び
    enum Sort { kByOwner = 0, kByName };

    void Draw(const DrawContext* dc);
    int  HitTest(const HitTestContext* hc);
    void SaveAll();                      // 変更を owner ごとの config へ書く
    void DiscardAll();                   // 保存していない変更を捨てる（ファイルの状態に戻す）
    std::wstring OwnerConfigName(int owner) const;   // config のフォルダ名（基盤は _host）
    std::string OwnerName(int owner) const;          // 見出し・詳細に出す持ち主の名前
    void RebuildView();                  // 検索・表示・並びから、一覧に出す行を組み直す
    void ApplyRowRects();
    LONG ListHotBottom() const;          // 一覧のボタンを押せる下端（「▼」の帯の上）
    void InsertSymbol(const char* sym);  // 検索の欄に記号を足す（欄に入って、末尾に）
    void DrawDetail(const DrawContext* dc, const RECT& box);
    void DrawSearchHelp(const DrawContext* dc, const RECT& box);
    bool PumpText();                     // 検索の欄の文字入力（変わったら true）

    struct RowRects { RECT name, run, key, clear, reset; };
    RowRects RowLayout(int i) const;

    SurfaceManager* m_surfaces = nullptr;
    HotkeyManager*  m_hotkeys = nullptr;
    InputState*     m_input = nullptr;
    TextInput*      m_text = nullptr;
    const int*      m_cursorX = nullptr;
    const int*      m_cursorY = nullptr;
    const int*      m_wheel = nullptr;
    std::wstring    m_configDir;
    OwnerLookup     m_ownerLookup;

    int  m_surfaceId = 0;
    bool m_visible = false;      // 既定では出さない（ホットキーで開く）
    bool m_dirty = true;

    // キー待ちの状態
    bool        m_capturing = false;
    int         m_captureOwner = 0;
    std::string m_captureId;

    std::function<void()> m_onSaved;
    std::function<void()> m_onReload;
    RunFn m_onRun;
    bool     m_unsaved = false;   // 未保存の変更があるか（保存の表示に使う）

    // 詳細欄に出す行（m_rows の添字）。ボタン以外の場所を押すと選ばれ、同じ場所を押すと外れる。
    // ホバーとは別に残るので、カーソルを動かしても表示が消えない。絞り込みを変えても残す。
    int m_selected = -1;

    // 検索・表示・並び
    UiTextField m_search;
    UiTextInput m_searchInput;
    HostApi     m_textApi{};          // 検索の欄を UiTextInput に繋ぐための窓口（中身は基盤の文字入力）
    unsigned long long m_lastTickMs = 0;
    std::string m_appliedQuery;       // 一覧に当てている検索の文字列
    int  m_filter = kAll;
    int  m_sort = kByOwner;

    UiStyle  m_style;
    UiList   m_list;
    UiButton m_btnSave;
    UiButton m_btnReload;
    UiButton m_btnClose;    // ×：閉じる（未保存の変更は捨てる）
    UiButton m_btnAt;       // 検索に「@」を足す（プラグインの名前で探す）
    UiButton m_btnHash;     // 検索に「#」を足す（キーで探す）
    UiButton m_btnFilter[kFilterCount];
    UiButton m_btnSort;
    std::vector<UiButton> m_btnRun;     // 実行（ホットキーを押したのと同じ）
    std::vector<UiButton> m_btnKey;     // 割り当ての欄（押すと待機に入る）
    std::vector<UiButton> m_btnClear;   // 割り当てを消す
    std::vector<UiButton> m_btnReset;   // 既定に戻す

    // 全部の行。HotkeyManager の並びを持ち主ごとにまとめた物（見出しは持たない）。
    // 保存・取り消しはこちらを見る（絞り込みで見えていない持ち主も対象にするため）。
    struct Row {
        int         owner = 0;
        std::string id;
        std::string name;
        std::string ownerName;
        int         entryIndex = -1;   // HotkeyManager::Entries() の添字
    };
    std::vector<Row> m_rows;

    // 一覧に出す行。見出しか、m_rows の添字。
    struct ViewRow {
        bool        isHeader = false;
        int         row = -1;          // m_rows の添字（見出しは -1）
        std::string title;             // 見出しの文字
        int         count = 0;         // 見出しの下の件数
    };
    std::vector<ViewRow> m_view;

    // 一覧が変わったかの簡易判定（プラグインの抜き差しに追従するため）。
    size_t m_knownEntryCount = (size_t)-1;
    int    m_lineHeight = 20;          // 直近に描いた時の文字の高さ
    bool   m_viewStale = false;        // 割り当てが変わったので、次の更新で一覧を組み直す
};
