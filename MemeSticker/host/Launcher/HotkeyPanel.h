//============================================================
// HotkeyPanel — ホットキーの割り当てを変える画面
//
//   基盤とプラグインのホットキーを1枚にまとめて出す。持ち主が変わるところに
//   見出しを挟む（見出しの文字は plugin.json の displayName）。基盤は先頭に
//   来るので見出しを付けない。
//
//   一覧の各行は [機能名] [実行] [今の割り当て] [消す] [既定に戻す]。
//   「実行」はホットキーを押したのと同じことをするボタン。使う頻度が低くて
//   キーを割り当てるほどではない機能を、この画面から呼べるようにする。
//   割り当ての欄を押すと「待機中」になり、次に押したキーがそのまま入る。
//   Esc で取りやめ。
//
//   変更はその場で効く。Save で config/<持ち主>/hotkey.json へ書く（既定は
//   hotkey.json に残るので、いつでも戻せる）。Save せずに閉じたら（✕・ホットキー・
//   ランチャーのどれでも）、保存してある状態に戻す。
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

class HotkeyPanel
{
public:
    void Create(SurfaceManager& surfaces, HotkeyManager& hotkeys,
                InputState& input, const int& cursorX, const int& cursorY,
                const int& wheelNotches, const std::wstring& configDir);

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

    // 「実行」を押した時に呼ぶ処理（main がホットキーを押したのと同じ経路で実行する）
    using RunFn = std::function<void(int owner, const std::string& id)>;
    void SetOnRun(RunFn fn) { m_onRun = std::move(fn); }

    // Save した時に呼ぶ処理（main が通知を出す）
    void SetOnSaved(std::function<void()> fn) { m_onSaved = std::move(fn); }

private:
    void Draw(const DrawContext* dc);
    int  HitTest(const HitTestContext* hc);
    void SaveAll();                      // 変更を owner ごとの config へ書く
    void DiscardAll();                   // 保存していない変更を捨てる（ファイルの状態に戻す）
    std::wstring OwnerConfigName(int owner) const;   // config のフォルダ名（基盤は _host）
    std::string DetailText() const;      // 選んだ行の詳細（同じキーを持つ相手）
    void ApplyRowRects();

    struct RowRects { RECT name, run, key, clear, reset; };
    RowRects RowLayout(int i) const;

    SurfaceManager* m_surfaces = nullptr;
    HotkeyManager*  m_hotkeys = nullptr;
    InputState*     m_input = nullptr;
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
    RunFn m_onRun;
    bool     m_unsaved = false;   // 未保存の変更があるか（Save の表示に使う）

    // 詳細欄に出す行。ボタン以外の場所を押すと選ばれ、同じ場所を押すと外れる。
    // ホバーとは別に残るので、カーソルを動かしても表示が消えない。
    int m_selectedRow = -1;

    UiStyle  m_style;
    UiList   m_list;
    UiButton m_btnSave;
    UiButton m_btnClose;    // ✕：閉じる（未保存の変更は捨てる）
    std::vector<UiButton> m_btnRun;     // 実行（ホットキーを押したのと同じ）
    std::vector<UiButton> m_btnKey;     // 割り当ての欄（押すと待機に入る）
    std::vector<UiButton> m_btnClear;   // 割り当てを消す
    std::vector<UiButton> m_btnReset;   // 既定に戻す

    // 表示する行。HotkeyManager の並びに、持ち主の変わり目で見出しを挟んだもの。
    // 見出しは押せない行で、entry を持たない（entryIndex = -1）。
    struct Row {
        int         owner = 0;
        std::string id;
        std::string name;
        bool        isHeader = false;
        int         entryIndex = -1;   // HotkeyManager::Entries() の添字
    };
    std::vector<Row> m_rows;

    // 一覧が変わったかの簡易判定（プラグインの抜き差しに追従するため）。
    size_t m_knownEntryCount = (size_t)-1;
};
