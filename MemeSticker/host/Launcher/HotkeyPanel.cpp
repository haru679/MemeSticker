#include "HotkeyPanel.h"
#include "SurfaceManager.h"
#include "InputState.h"
#include "PlacementResolve.h"
#include "ConfigPaths.h"
#include <cstdio>
#include <algorithm>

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
    const int kRunW   = 62;    // 実行
    const int kSaveW  = 74;    // 保存
    const int kCloseW = 34;    // ✕

    const int kPanelW = kPad + kNameW + kGap + kRunW + kGap + kKeyW + kGap + kMiniW + kGap
                      + kMiniW + kGap + kScrollW + kPad;
    // 一覧の下に詳細欄。選んだ行について、同じキーを持つ相手を並べる。
    const int kDetailLines = 4;
    const int kDetailH = 22 * kDetailLines;

    const int kPanelH = kPad + kHeaderH + kGap + kRowH * kListRows
                      + kGap + kDetailH + kPad;

    RECT HeaderRect() { return RECT{ kPad, kPad, kPanelW - kPad, kPad + kHeaderH }; }
    RECT CloseRect() {
        const RECT h = HeaderRect();
        return RECT{ h.right - kCloseW, h.top, h.right, h.bottom };
    }
    RECT SaveRect() {
        const RECT c = CloseRect();
        return RECT{ c.left - kGap - kSaveW, c.top, c.left - kGap, c.bottom };
    }
    RECT ListRect() {
        const LONG top = HeaderRect().bottom + kGap;
        return RECT{ kPad, top, kPanelW - kPad, top + (LONG)kRowH * kListRows };
    }
    RECT DetailRect() {
        const LONG top = ListRect().bottom + kGap;
        return RECT{ kPad, top, kPanelW - kPad, top + kDetailH };
    }
}

HotkeyPanel::RowRects HotkeyPanel::RowLayout(int i) const
{
    const RECT row = m_list.RowRect(i);
    RowRects r{};
    LONG x = row.left;
    r.name  = RECT{ x, row.top, x + kNameW, row.bottom };  x = r.name.right + kGap;
    r.run   = RECT{ x, row.top, x + kRunW, row.bottom };   x = r.run.right + kGap;
    r.key   = RECT{ x, row.top, x + kKeyW, row.bottom };   x = r.key.right + kGap;
    r.clear = RECT{ x, row.top, x + kMiniW, row.bottom };  x = r.clear.right + kGap;
    r.reset = RECT{ x, row.top, x + kMiniW, row.bottom };
    return r;
}

void HotkeyPanel::ApplyRowRects()
{
    for (size_t i = 0; i < m_rows.size(); ++i) {
        if (m_rows[i].isHeader) {
            // 見出しにボタンは無い。矩形を潰して当たらないようにする。
            m_btnRun[i].rect = m_btnKey[i].rect = m_btnClear[i].rect = m_btnReset[i].rect = RECT{ 0, 0, 0, 0 };
            continue;
        }
        const RowRects r = RowLayout((int)i);
        m_btnRun[i].rect   = r.run;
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
    m_btnClose.rect  = CloseRect();

    RefreshRows();

    // ランチャーと重ならないよう、少し右下に置く
    m_surfaceId = m_surfaces->CreateHostDraw(
        Placement{ Anchor::TopLeft, 80, 80, kPanelW, kPanelH },
        [this](const DrawContext* dc) { Draw(dc); },
        [this](const HitTestContext* hc) { return HitTest(hc); });
}

void HotkeyPanel::SetVisible(bool v)
{
    // 保存せずに閉じたら、保存してある状態に戻す（✕・ホットキー・ランチャーのどれでも同じ）
    if (!v && m_visible && m_unsaved) DiscardAll();
    m_visible = v;
    if (!v) m_capturing = false;   // 閉じたら待機は取りやめ
    m_surfaces->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID); // 出す時は最前面へ。奥に隠れていると、キーが効いても操作できないため。
    m_dirty = true;
}

// 一覧を組み直す。
//
// 並べる順は発火の順とは別に決める。発火は「基盤が先、あとは読込順」で
// 説明できる規則である必要があるが、設定画面で欲しいのは探しやすさなので、
// 基盤を先頭に固定した上でプラグインは表示名の A-Z 順に並べる
// （読込順はランチャーの一覧で確認できる）。
// 持ち主の変わり目には見出しを挟む。基盤は常にあるので見出しを付けない。
void HotkeyPanel::RefreshRows()
{
    m_rows.clear();

    const auto& entries = m_hotkeys->Entries();
    m_knownEntryCount = entries.size();

    // 持ち主を集める。表示名は plugin.json の displayName、引けなければIDで代用
    // （アンロード直後など、名前が取れない瞬間でも一覧を壊さない）。
    struct Owner { int id; std::string disp; };
    std::vector<Owner> owners;
    for (const HotkeyEntry& e : entries) {
        bool known = false;
        for (const Owner& o : owners) if (o.id == e.owner) { known = true; break; }
        if (known) continue;

        Owner o;
        o.id = e.owner;
        if (e.owner != MEMESTICKER_HOST_PLUGINID) {
            std::string name;
            if (!m_ownerLookup || !m_ownerLookup(e.owner, o.disp, name) || o.disp.empty()) {
                char tmp[32];
                sprintf_s(tmp, "Plugin %d", e.owner);
                o.disp = tmp;
            }
        }
        owners.push_back(o);
    }

    // 基盤を先頭に固定し、残りを表示名の A-Z 順に。大文字小文字は区別しない。
    std::sort(owners.begin(), owners.end(), [](const Owner& a, const Owner& b) {
        if (a.id == MEMESTICKER_HOST_PLUGINID) return b.id != MEMESTICKER_HOST_PLUGINID;
        if (b.id == MEMESTICKER_HOST_PLUGINID) return false;
        const int c = _stricmp(a.disp.c_str(), b.disp.c_str());
        if (c != 0) return c < 0;
        return a.id < b.id;          // 同名なら読込順で安定させる
        });

    for (const Owner& o : owners) {
        if (o.id != MEMESTICKER_HOST_PLUGINID) {
            Row h;
            h.owner = o.id;
            h.name = o.disp;
            h.isHeader = true;
            m_rows.push_back(h);
        }
        // 持ち主の中は申告順のまま（作者が並べた順序を尊重する）
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].owner != o.id) continue;
            Row r;
            r.owner = entries[i].owner;
            r.id = entries[i].id;
            r.name = entries[i].name;
            r.entryIndex = (int)i;
            m_rows.push_back(r);
        }
    }

    // 行の位置が変わるので選択は外す（別の項目を指したままにしない）
    m_selectedRow = -1;

    m_list.count = (int)m_rows.size();
    m_btnRun.assign(m_rows.size(), UiButton{});
    m_btnKey.assign(m_rows.size(), UiButton{});
    m_btnClear.assign(m_rows.size(), UiButton{});
    m_btnReset.assign(m_rows.size(), UiButton{});
    m_list.ScrollBy(0);
    ApplyRowRects();
    m_dirty = true;
}

// config のフォルダ名。基盤は _host、プラグインは name（displayName は変わり得るので使わない）。
// 名前が引けなければ空（そのプラグインは保存・破棄の対象にしない）。
std::wstring HotkeyPanel::OwnerConfigName(int owner) const
{
    if (owner == MEMESTICKER_HOST_PLUGINID) return kHostConfigName;
    std::string disp, name;
    if (!m_ownerLookup || !m_ownerLookup(owner, disp, name) || name.empty()) return std::wstring();
    return ConfigWide(name);
}

// 変更を config へ保存する。持ち主ごとに config/<持ち主>/hotkey.json へ分ける
//（DLLを消せば設定も一緒に消せる、書き込みが競合しない、手で消せば既定に戻る）。
// 一覧に出ている持ち主ぶんだけを書く。以前の置き場所のファイルは消す（移行）。
void HotkeyPanel::SaveAll()
{
    int lastOwner = -1;
    for (const Row& r : m_rows) {
        if (r.owner == lastOwner) continue;
        lastOwner = r.owner;

        const std::wstring owner = OwnerConfigName(r.owner);
        if (owner.empty()) continue;
        ConfigEnsureOwnerDir(m_configDir, owner);
        m_hotkeys->SaveOverrides(ConfigFilePath(m_configDir, owner, L"hotkey.json"), r.owner);
        DeleteFileW(ConfigLegacyHotkeyPath(m_configDir, owner).c_str());
    }
    m_unsaved = false;
    if (m_onSaved) m_onSaved();
}

// 保存していない変更を捨てる。持ち主ごとに、いったん全部を作者の既定へ戻してから
// ファイルの差分を当て直す（＝起動した時と同じ手順で、保存してある状態を作る）。
void HotkeyPanel::DiscardAll()
{
    int lastOwner = -1;
    for (const Row& r : m_rows) {
        if (r.owner == lastOwner) continue;
        lastOwner = r.owner;

        const std::wstring owner = OwnerConfigName(r.owner);
        if (owner.empty()) continue;
        for (const HotkeyEntry& e : m_hotkeys->Entries())
            if (e.owner == r.owner) m_hotkeys->ResetCombo(e.owner, e.id);
        m_hotkeys->ApplyOverrides(ConfigHotkeyReadPath(m_configDir, owner), r.owner);
    }
    m_capturing = false;
    m_unsaved = false;
}

// 選んだ行と同じキーを持つ相手を並べた文。重なりが無ければ空。
// 自分は含めない（見たいのは「誰と重なっているか」なので）。
std::string HotkeyPanel::DetailText() const
{
    if (m_selectedRow < 0 || m_selectedRow >= (int)m_rows.size()) return std::string();
    const Row& sel = m_rows[m_selectedRow];
    if (sel.isHeader || sel.entryIndex < 0) return std::string();

    const auto& entries = m_hotkeys->Entries();
    const HotkeyCombo& mine = entries[sel.entryIndex].combo;
    if (!mine.IsAssigned()) return std::string();

    std::string body;
    for (const HotkeyEntry& e : entries) {
        if (e.owner == sel.owner && e.id == sel.id) continue;   // 自分は数えない
        if (!e.combo.IsAssigned() || !(e.combo == mine)) continue;

        std::string who = "基盤";
        if (e.owner != MEMESTICKER_HOST_PLUGINID) {
            std::string disp, name;
            if (!m_ownerLookup || !m_ownerLookup(e.owner, disp, name) || disp.empty()) {
                char tmp[32];
                sprintf_s(tmp, "Plugin %d", e.owner);
                disp = tmp;
            }
            who = disp;
        }
        if (!body.empty()) body += " / ";
        body += who + ":" + e.name;
        if (e.exclusive) body += "（専有）";
    }
    if (body.empty()) return std::string();

    return HotkeyDisplayString(mine) + " を共有：" + body;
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
    // プラグインの抜き差しで項目が増減したら組み直す。閉じている時も追従させる
    //（開いた瞬間に古い一覧が出ないように）。正確な更新は主に呼ぶ側の
    //  RefreshRows() が行い、ここは取りこぼしの保険。
    if (m_hotkeys->Entries().size() != m_knownEntryCount) RefreshRows();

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
        for (auto& b : m_btnRun)   clear(b);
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

    // ✕：閉じる。未保存の変更は SetVisible が捨てる
    const bool prevCloseHover = m_btnClose.hovered;
    if (m_btnClose.Update(mx, my, down, pressed, released)) {
        SetVisible(false);
        return true;
    }
    if (m_btnClose.hovered != prevCloseHover) changed = true;

    // 保存：変更を config へ書き出す（全部既定に戻っていればファイルを消す）
    const bool prevSaveHover = m_btnSave.hovered;
    if (m_btnSave.Update(mx, my, down, pressed, released)) {
        SaveAll();
        return true;
    }
    if (m_btnSave.hovered != prevSaveHover) changed = true;

    const int prevHover = m_list.hoveredRow;
    m_list.hoveredRow = m_list.RowAt(mx, my);
    if (m_list.hoveredRow != prevHover) changed = true;

    ApplyRowRects();
    for (size_t i = 0; i < m_rows.size(); ++i) {
        if (!m_list.RowVisible((int)i)) continue;
        if (m_rows[i].isHeader) continue;   // 見出しは押せない

        const bool hx = m_btnRun[i].hovered;
        const bool hk = m_btnKey[i].hovered;
        const bool hc = m_btnClear[i].hovered;
        const bool hr = m_btnReset[i].hovered;

        // 実行：ホットキーを押したのと同じ（キーを割り当てていなくても呼べる）
        if (m_btnRun[i].Update(mx, my, down, pressed, released)) {
            if (m_onRun) m_onRun(m_rows[i].owner, m_rows[i].id);
            return true;
        }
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
        if (m_btnRun[i].hovered != hx || m_btnKey[i].hovered != hk || m_btnClear[i].hovered != hc
            || m_btnReset[i].hovered != hr) changed = true;
    }

    // ボタン以外の場所を押したら、その行を詳細欄に出す（同じ場所でもう一度押すと外す）。
    // ホバーとは別に残すので、カーソルを動かしても表示が消えたり切り替わったりしない。
    if (pressed && m_list.hoveredRow >= 0
        && m_list.hoveredRow < (int)m_rows.size()
        && !m_rows[m_list.hoveredRow].isHeader) {
        const RowRects rr = RowLayout(m_list.hoveredRow);
        const bool onButton = UiHit(rr.key, mx, my) || UiHit(rr.clear, mx, my)
                           || UiHit(rr.reset, mx, my);
        if (!onButton) {
            m_selectedRow = (m_selectedRow == m_list.hoveredRow) ? -1 : m_list.hoveredRow;
            changed = true;
        }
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
        sprintf_s(buf, "Hotkeys (%d)", (int)m_hotkeys->Entries().size());  // 見出しは数えない
    UiDrawTextIn(dc, HeaderRect(), buf, m_style.padX);
    UiDrawButton(dc, m_btnSave, m_unsaved ? "Save *" : "Save", m_style);
    UiDrawButton(dc, m_btnClose, "\xC3\x97", m_style);   // ×

    const auto& entries = m_hotkeys->Entries();

    for (int i = 0; i < (int)m_rows.size(); ++i) {
        if (!m_list.RowVisible(i)) continue;

        // 見出し：持ち主の区切り。文字だけ置いて、押せる物は何も描かない。
        if (m_rows[i].isHeader) {
            const RECT row = m_list.RowRect(i);
            dc->FillRect(dc->impl, row, m_style.item.r, m_style.item.g,
                m_style.item.b, m_style.item.a * 0.6f);
            UiDrawTextClipped(dc, row, m_rows[i].name.c_str(), 8);
            continue;
        }

        const RowRects r = RowLayout(i);

        // 選択した行は残して光らせる。ホバーとは別なので、2箇所光ることがある。
        if (i == m_selectedRow) {
            const RECT row = m_list.RowRect(i);
            dc->FillRect(dc->impl, row, m_style.itemActive.r, m_style.itemActive.g,
                m_style.itemActive.b, m_style.itemActive.a);
        }
        else if (i == m_list.hoveredRow) {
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

        const int ei = m_rows[i].entryIndex;

        std::string label;
        if (waiting) {
            label = "...";
        } else if (ei >= 0 && ei < (int)entries.size()) {
            label = HotkeyDisplayString(entries[ei].combo);
            if (label.empty()) label = "-";   // 割り当て無し
        }

        // キーの重なりを知らせる。重なること自体は異常ではない（使う時だけ起動する
        // DLL 同士など、意図して重ねる使い方がある）ので、ただ重なっているなら
        // 印を足すだけに留め、exclusive で他を止めている側だけを赤くする。
        // 「誰に止められているか」は文字数が入らないので出さない
        // （ランチャーのような詳細欄を付ける時にそちらへ回す）。
        const auto cf = (ei >= 0) ? m_hotkeys->Conflict(m_rows[i].owner, m_rows[i].id)
                                  : HotkeyManager::HotkeyConflict{};
        if (cf.shared && !waiting) label += " *";

        UiButton& kb = m_btnKey[i];
        const UiColor& c = kb.pressed || waiting ? m_style.itemActive
            : (kb.hovered ? m_style.itemHover : m_style.item);
        if (cf.blocking) dc->FillRect(dc->impl, kb.rect, 0.55f, 0.25f, 0.25f, 0.95f);
        else             dc->FillRect(dc->impl, kb.rect, c.r, c.g, c.b, c.a);
        UiDrawTextCentered(dc, kb.rect, label.c_str());

        UiDrawButton(dc, m_btnRun[i], "実行", m_style);
        UiDrawButton(dc, m_btnClear[i], "Clear", m_style);
        UiDrawButton(dc, m_btnReset[i], "Reset", m_style);
    }

    UiDrawScrollbar(dc, m_list.rect, kScrollW,
        m_list.scroll, m_list.VisibleRows(), m_list.count, m_style);

    // 詳細欄：選んだ行と同じキーを持つ相手。重なりが無ければ何も出さない
    //（「衝突なし」とわざわざ言わない）。入りきらない分は見切れる。
    const std::string detail = DetailText();
    if (!detail.empty())
        UiDrawTextWrapped(dc, DetailRect(), detail.c_str(), 4);
}
