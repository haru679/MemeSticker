#include "HotkeyPanel.h"
#include "SurfaceManager.h"
#include "InputState.h"
#include "PlacementResolve.h"
#include <cstdio>

namespace {
    const int kPad      = 16;
    const int kHeaderH  = 34;
    const int kRowH     = 32;
    const int kListRows = 9;
    const int kGap      = 10;
    const int kScrollW  = 8;

    const int kNameW  = 240;   // 機能名（見切る）
    const int kKeyW   = 170;   // 今の割り当て
    const int kMiniW  = 62;    // 消す／既定に戻す
    const int kSaveW  = 74;    // 保存

    const int kPanelW = kPad + kNameW + kGap + kKeyW + kGap + kMiniW + kGap
                      + kMiniW + kGap + kScrollW + kPad;
    const int kPanelH = kPad + kHeaderH + kGap + kRowH * kListRows + kPad;

    RECT HeaderRect() { return RECT{ kPad, kPad, kPanelW - kPad, kPad + kHeaderH }; }
    RECT SaveRect() {
        const RECT h = HeaderRect();
        return RECT{ h.right - kSaveW, h.top, h.right, h.bottom };
    }
    RECT ListRect() {
        const LONG top = HeaderRect().bottom + kGap;
        return RECT{ kPad, top, kPanelW - kPad, top + (LONG)kRowH * kListRows };
    }
}

HotkeyPanel::RowRects HotkeyPanel::RowLayout(int i) const
{
    const RECT row = m_list.RowRect(i);
    RowRects r{};
    LONG x = row.left;
    r.name  = RECT{ x, row.top, x + kNameW, row.bottom };  x = r.name.right + kGap;
    r.key   = RECT{ x, row.top, x + kKeyW, row.bottom };   x = r.key.right + kGap;
    r.clear = RECT{ x, row.top, x + kMiniW, row.bottom };  x = r.clear.right + kGap;
    r.reset = RECT{ x, row.top, x + kMiniW, row.bottom };
    return r;
}

void HotkeyPanel::ApplyRowRects()
{
    for (size_t i = 0; i < m_rows.size(); ++i) {
        const RowRects r = RowLayout((int)i);
        m_btnKey[i].rect   = r.key;
        m_btnClear[i].rect = r.clear;
        m_btnReset[i].rect = r.reset;
    }
}

void HotkeyPanel::Create(SurfaceManager& surfaces, HotkeyManager& hotkeys,
    InputState& input, const int& cursorX, const int& cursorY,
    const int& wheelNotches, const std::wstring& configDir)
{
    m_surfaces = &surfaces;
    m_hotkeys  = &hotkeys;
    m_input    = &input;
    m_cursorX  = &cursorX;
    m_cursorY  = &cursorY;
    m_wheel    = &wheelNotches;
    m_configDir = configDir;

    m_list.rect      = ListRect();
    m_list.rowHeight = kRowH;
    m_btnSave.rect   = SaveRect();

    RefreshRows();

    // ランチャーと重ならないよう、少し右下に置く
    m_surfaceId = m_surfaces->CreateHostDraw(
        Placement{ Anchor::TopLeft, 80, 80, kPanelW, kPanelH },
        [this](const DrawContext* dc) { Draw(dc); },
        [this](const HitTestContext* hc) { return HitTest(hc); });
}

void HotkeyPanel::SetVisible(bool v)
{
    m_visible = v;
    if (!v) m_capturing = false;   // 閉じたら待機は取りやめ
    m_dirty = true;
}

void HotkeyPanel::RefreshRows()
{
    m_rows.clear();
    for (const HotkeyEntry& e : m_hotkeys->Entries())
        m_rows.push_back(Row{ e.owner, e.id, e.name });

    m_list.count = (int)m_rows.size();
    m_btnKey.assign(m_rows.size(), UiButton{});
    m_btnClear.assign(m_rows.size(), UiButton{});
    m_btnReset.assign(m_rows.size(), UiButton{});
    m_list.ScrollBy(0);
    ApplyRowRects();
    m_dirty = true;
}

// 変更を config へ保存する。基盤のぶんだけを書く
//（プラグインのぶんは、そのプラグインの名前で別ファイルに分ける）。
void HotkeyPanel::SaveIfHost(int owner)
{
    if (owner != MEMESTICKER_HOST_PLUGINID) return;
    m_hotkeys->SaveOverrides(m_configDir + L"\\host_hotkey.json", owner);
}

int HotkeyPanel::HitTest(const HitTestContext* hc)
{
    return m_visible ? 1 : 0;
}

// 待機中に押されたキーを受け取る。
bool HotkeyPanel::OnCaptureKey(int mods, int vk)
{
    if (!m_capturing) return false;

    // Esc 単独なら取りやめ。修飾キーと一緒なら割り当てとして受ける
    //（Ctrl+Alt+Esc のような組み合わせを使えるようにするため）。
    if (vk == VK_ESCAPE && mods == kHotkeyModNone) {
        m_capturing = false;
        m_dirty = true;
        return true;
    }
    // 修飾キーそのものは主キーにしない（組み合わせの途中なので待つ）
    if (vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
        vk == VK_MENU    || vk == VK_LMENU    || vk == VK_RMENU ||
        vk == VK_SHIFT   || vk == VK_LSHIFT   || vk == VK_RSHIFT)
        return false;

    HotkeyCombo c;
    c.mods = mods;
    c.vk = vk;

    // 名前を付けられないキーは扱わない（設定に書き出せないため）
    if (HotkeyToString(c).empty()) return false;

    m_hotkeys->SetCombo(m_captureOwner, m_captureId, c);
    m_unsaved = true;

    m_capturing = false;
    m_dirty = true;
    return true;
}

bool HotkeyPanel::Update()
{
    if (!m_visible) return false;

    Placement pl{};
    if (!m_surfaces->GetPlacement(m_surfaceId, pl)) return false;
    const RECT abs = resolveToAbsolute(pl, m_surfaces->MonitorRect());
    const int mx = *m_cursorX - abs.left;
    const int my = *m_cursorY - abs.top;

    // 重なり順を尊重する。最前面が自分でなければ操作を受けない。
    if (m_surfaces->TopmostIdAt(*m_cursorX, *m_cursorY) != m_surfaceId) {
        bool changed = false;
        auto clear = [&](UiButton& b) {
            if (b.hovered || b.pressed) changed = true;
            b.hovered = false; b.pressed = false;
            };
        for (auto& b : m_btnKey)   clear(b);
        for (auto& b : m_btnClear) clear(b);
        for (auto& b : m_btnReset) clear(b);
        if (m_list.hoveredRow != -1) { m_list.hoveredRow = -1; changed = true; }
        if (m_dirty) { m_dirty = false; return true; }
        return changed;
    }

    const bool down     = m_input->IsDown(VK_LBUTTON);
    const bool pressed  = m_input->IsPressed(VK_LBUTTON);
    const bool released = m_input->IsReleased(VK_LBUTTON);

    bool changed = false;

    // ホイールでスクロール
    if (*m_wheel != 0 && UiHit(m_list.rect, mx, my)) {
        const int before = m_list.scroll;
        m_list.ScrollBy(-*m_wheel);
        if (m_list.scroll != before) changed = true;
    }

    // 保存：変更を config へ書き出す（全部既定に戻っていればファイルを消す）
    const bool prevSaveHover = m_btnSave.hovered;
    if (m_btnSave.Update(mx, my, down, pressed, released)) {
        SaveIfHost(MEMESTICKER_HOST_PLUGINID);
        m_unsaved = false;
        return true;
    }
    if (m_btnSave.hovered != prevSaveHover) changed = true;

    const int prevHover = m_list.hoveredRow;
    m_list.hoveredRow = m_list.RowAt(mx, my);
    if (m_list.hoveredRow != prevHover) changed = true;

    ApplyRowRects();
    for (size_t i = 0; i < m_rows.size(); ++i) {
        if (!m_list.RowVisible((int)i)) continue;

        const bool hk = m_btnKey[i].hovered;
        const bool hc = m_btnClear[i].hovered;
        const bool hr = m_btnReset[i].hovered;

        // 割り当ての欄を押すと待機に入る
        if (m_btnKey[i].Update(mx, my, down, pressed, released)) {
            m_capturing = true;
            m_captureOwner = m_rows[i].owner;
            m_captureId = m_rows[i].id;
            return true;
        }
        // 割り当てを消す（既定は残るので、いつでも戻せる）
        if (m_btnClear[i].Update(mx, my, down, pressed, released)) {
            m_hotkeys->SetCombo(m_rows[i].owner, m_rows[i].id, HotkeyCombo{});
            m_unsaved = true;
            return true;
        }
        // 既定に戻す
        if (m_btnReset[i].Update(mx, my, down, pressed, released)) {
            m_hotkeys->ResetCombo(m_rows[i].owner, m_rows[i].id);
            m_unsaved = true;
            return true;
        }
        if (m_btnKey[i].hovered != hk || m_btnClear[i].hovered != hc
            || m_btnReset[i].hovered != hr) changed = true;
    }

    if (m_dirty) { changed = true; m_dirty = false; }
    return changed;
}

void HotkeyPanel::Draw(const DrawContext* dc)
{
    if (!m_visible) return;

    ApplyRowRects();

    const RECT full{ 0, 0, dc->width, dc->height };
    UiDrawPanel(dc, full, m_style);

    char buf[192];
    if (m_capturing)
        sprintf_s(buf, "Hotkeys - キーを押してください（Esc で取りやめ）");
    else
        sprintf_s(buf, "Hotkeys (%d)", (int)m_rows.size());
    UiDrawTextIn(dc, HeaderRect(), buf, m_style.padX);
    UiDrawButton(dc, m_btnSave, m_unsaved ? "Save *" : "Save", m_style);

    const auto& entries = m_hotkeys->Entries();

    for (int i = 0; i < (int)m_rows.size(); ++i) {
        if (!m_list.RowVisible(i)) continue;
        const RowRects r = RowLayout(i);

        if (i == m_list.hoveredRow) {
            const RECT row = m_list.RowRect(i);
            dc->FillRect(dc->impl, row, m_style.itemHover.r, m_style.itemHover.g,
                m_style.itemHover.b, m_style.itemHover.a);
        }

        // 機能名
        UiDrawTextClipped(dc, r.name, m_rows[i].name.c_str(), 4);

        // 今の割り当て。待機中の行はそれと分かるようにする。
        // 表示は今のキーボード配列に合わせた文字にする（設定には物理キー名で持つ）。
        const bool waiting = m_capturing
            && m_captureOwner == m_rows[i].owner && m_captureId == m_rows[i].id;

        std::string label;
        if (waiting) {
            label = "...";
        } else if (i < (int)entries.size()) {
            label = HotkeyDisplayString(entries[i].combo);
            if (label.empty()) label = "-";   // 割り当て無し
        }

        // 衝突している割り当ては色を変えて知らせる
        const bool conflict = (i < (int)entries.size())
            && m_hotkeys->IsConflicting(m_rows[i].owner, m_rows[i].id);

        UiButton& kb = m_btnKey[i];
        const UiColor& c = kb.pressed || waiting ? m_style.itemActive
            : (kb.hovered ? m_style.itemHover : m_style.item);
        if (conflict) dc->FillRect(dc->impl, kb.rect, 0.55f, 0.25f, 0.25f, 0.95f);
        else          dc->FillRect(dc->impl, kb.rect, c.r, c.g, c.b, c.a);
        UiDrawTextCentered(dc, kb.rect, label.c_str());

        UiDrawButton(dc, m_btnClear[i], "Clear", m_style);
        UiDrawButton(dc, m_btnReset[i], "Reset", m_style);
    }

    UiDrawScrollbar(dc, m_list.rect, kScrollW,
        m_list.scroll, m_list.VisibleRows(), m_list.count, m_style);
}
