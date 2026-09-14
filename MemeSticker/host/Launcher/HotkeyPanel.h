//============================================================
// HotkeyPanel — ホットキーの割り当てを変える画面
//
//   一覧の各行は [機能名] [今の割り当て] [消す] [既定に戻す]。
//   割り当ての欄を押すと「待機中」になり、次に押したキーがそのまま入る。
//   Esc で取りやめ。
//
//   変更はその場で config へ保存する（既定は hotkey.json に残るので、
//   いつでも戻せる）。
//
//   ランチャーとは別のサーフェスに置く。台帳の移動・重なり順・表示切替を
//   そのまま使うため、1枚に詰め込まない。
//============================================================
#pragma once
#include <windows.h>
#include <string>
#include <vector>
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

private:
    void Draw(const DrawContext* dc);
    int  HitTest(const HitTestContext* hc);
    void RefreshRows();                  // 一覧を取り直す
    void SaveIfHost(int owner);          // 変更を config へ書く
    void ApplyRowRects();

    struct RowRects { RECT name, key, clear, reset; };
    RowRects RowLayout(int i) const;

    SurfaceManager* m_surfaces = nullptr;
    HotkeyManager*  m_hotkeys = nullptr;
    InputState*     m_input = nullptr;
    const int*      m_cursorX = nullptr;
    const int*      m_cursorY = nullptr;
    const int*      m_wheel = nullptr;
    std::wstring    m_configDir;

    int  m_surfaceId = 0;
    bool m_visible = false;      // 既定では出さない（ホットキーで開く）
    bool m_dirty = true;

    // キー待ちの状態
    bool        m_capturing = false;
    int         m_captureOwner = 0;
    std::string m_captureId;

    bool     m_unsaved = false;   // 未保存の変更があるか（Save の表示に使う）

    UiStyle  m_style;
    UiList   m_list;
    UiButton m_btnSave;
    std::vector<UiButton> m_btnKey;     // 割り当ての欄（押すと待機に入る）
    std::vector<UiButton> m_btnClear;   // 割り当てを消す
    std::vector<UiButton> m_btnReset;   // 既定に戻す

    // 表示する行。HotkeyManager の並びをそのまま持つ。
    struct Row { int owner; std::string id, name; };
    std::vector<Row> m_rows;
};
