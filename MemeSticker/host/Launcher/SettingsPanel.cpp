#include "SettingsPanel.h"
#include "SurfaceManager.h"
#include "PluginManager.h"
#include "HostSettings.h"
#include "HostLayout.h"
#include "AnchorSnap.h"
#include "InputState.h"
#include "PlacementResolve.h"
#include "AutoStart.h"
#include <algorithm>

namespace {
    const int kPad      = 16;
    const int kHeaderH  = 34;
    const int kRowH     = 32;
    const int kListRows = 10;
    const int kGap      = 10;
    const int kScrollW  = 8;

    const int kNameW   = 300;   // 項目名（見切る）
    const int kToggleW = 130;   // ON/OFF
    const int kMiniW   = 62;    // 既定に戻す
    const int kSaveW   = 74;
    const int kCloseW  = 34;    // ✕

    const int kPanelW = kPad + kNameW + kGap + kToggleW + kGap + kMiniW + kGap + kScrollW + kPad;
    const int kNoteH  = 44;     // 注記の欄（2行）
    const int kPanelH = kPad + kHeaderH + kGap + kRowH * kListRows + kGap + kNoteH + kPad;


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
    RECT NoteRect() {
        const LONG top = ListRect().bottom + kGap;
        return RECT{ kPad, top, kPanelW - kPad, top + kNoteH };
    }
}

SettingsPanel::RowRects SettingsPanel::RowLayout(int i) const
{
    const RECT row = m_list.RowRect(i);
    RowRects r{};
    LONG x = row.left;
    r.name   = RECT{ x, row.top, x + kNameW, row.bottom };   x = r.name.right + kGap;
    r.toggle = RECT{ x, row.top, x + kToggleW, row.bottom }; x = r.toggle.right + kGap;
    r.reset  = RECT{ x, row.top, x + kMiniW, row.bottom };
    return r;
}

void SettingsPanel::ApplyRowRects()
{
    for (size_t i = 0; i < m_rows.size(); ++i) {
        if (m_rows[i].isHeader) {
            m_btnToggle[i].rect = m_btnReset[i].rect = RECT{ 0, 0, 0, 0 };   // 見出しは押せない
            continue;
        }
        const RowRects r = RowLayout((int)i);
        m_btnToggle[i].rect = r.toggle;
        m_btnReset[i].rect  = r.reset;
    }
}

void SettingsPanel::Create(SurfaceManager& surfaces, PluginManager& plugins, HostSettings& hostSettings,
    InputState& input, const int& cursorX, const int& cursorY,
    const int& wheelNotches, const std::wstring& configDir)
{
    m_surfaces = &surfaces;
    m_plugins  = &plugins;
    m_host     = &hostSettings;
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

    // キー設定画面と重ならないよう、さらに右下に置く
    m_surfaceId = m_surfaces->CreateHostDraw(
        Placement{ Anchor::TopLeft, 140, 140, kPanelW, kPanelH },
        [this](const DrawContext* dc) { Draw(dc); },
        [this](const HitTestContext* hc) { return HitTest(hc); });
}

void SettingsPanel::StopLayoutEdit()
{
    if (m_editingKey.empty()) return;
    const std::string key = m_editingKey;
    m_editingKey.clear();
    if (m_onLayoutEdit) m_onLayoutEdit(key, false);
    m_dirty = true;
}

void SettingsPanel::SetVisible(bool v)
{
    if (!v) StopLayoutEdit();   // 閉じたら位置の変更も終える
    m_quitArmed = false;
    // 保存せずに閉じたら、保存してある状態に戻す（✕・ホットキー・ランチャーのどれでも同じ）
    if (!v && m_visible && m_unsaved) DiscardAll();
    m_visible = v;
    // 自動起動はタスクマネージャーでも変えられるので、開くたびに今の状態を読み直す
    if (v && !m_unsaved) m_host->autoStart = AutoStart::IsEnabled();
    if (v) RefreshRows();
    m_surfaces->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID);   // 奥に隠れると操作できない
    m_dirty = true;
}

// 一覧を組み直す。基盤を先頭に、プラグインは表示名の A-Z 順（キー設定画面と同じ並び）。
void SettingsPanel::RefreshRows()
{
    m_rows.clear();

    // 基盤の項目（先頭に見出し無しで並べる）。
    // 全体の常時描画（検証用）は Ctrl+Alt+G のその場限りの切り替えで、ここには置かない。
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "quit";
        r.label = "アプリを終了";
        r.note = "メメステを終了します（2回押し）。保存していない設定は捨てます";
        r.action = true;
        m_rows.push_back(r);
    }
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "autoStart";
        r.label = "PCの起動時に自動で起動";
        r.note = "サインインした時に起動します（ランチャーは出しません）。Save で反映。"
                 "タスクマネージャーの「スタートアップ」で無効にした時は OFF と出ます";
        r.choice = true;
        m_rows.push_back(r);
    }
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "sleepSeconds";
        r.label = "放置したらスリープ";
        r.note = "操作が無い時間がこれを超えたら、描画と更新を止めます。ロック中・画面が"
                 "消えている時は、設定に関係なく止めます。押すたびに切り替わります。すぐ反映";
        r.choice = true;
        m_rows.push_back(r);
    }
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "statusPos";
        r.label = "状態表示の位置";
        r.note = "値を押すと位置の変更を始め、ドラッグで動かせます。もう一度押すと終わります。"
                 "離した位置がすぐ保存され、起動した時の位置になります。Reset で既定（右上）に戻します";
        r.choice = true;
        m_rows.push_back(r);
    }
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "notifyPos";
        r.label = "通知の位置";
        r.note = "値を押すと見本の枠が出て、ドラッグで動かせます。もう一度押すと終わります。"
                 "離した位置がすぐ保存されます。Reset で既定（下の中央・タスクバーの少し上）に戻します";
        r.choice = true;
        m_rows.push_back(r);
    }
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "renderLimit";
        r.label = "描画の上限";
        r.note = "これ以上は描かない、という天井。上限を超えない範囲で、モニターの書き換えが"
                 "割り切れる一番高い値で描く（間隔が均等になり滑らか）。押すたびに切り替わります。すぐ反映";
        r.choice = true;
        m_rows.push_back(r);
    }

    // 動作中・停止中のプラグイン。読み込めなかったものは出さない
    std::vector<PluginManager::PluginInfo> list = m_plugins->ListPlugins(false);
    std::sort(list.begin(), list.end(), [](const PluginManager::PluginInfo& a,
                                           const PluginManager::PluginInfo& b) {
        const int c = _stricmp(a.displayName.c_str(), b.displayName.c_str());
        return c != 0 ? c < 0 : a.pluginId < b.pluginId;
        });

    for (const PluginManager::PluginInfo& p : list) {
        if (!p.valid) continue;
        Row h;
        h.owner = p.pluginId;
        h.label = p.displayName + (p.running ? "" : "（停止中）");
        h.isHeader = true;
        m_rows.push_back(h);

        for (const PluginManager::SettingInfo& si : m_plugins->Settings(p.pluginId)) {
            Row r;
            r.owner = p.pluginId;
            r.key = si.key;
            r.label = si.label;
            r.note = si.note;   // 固定の説明も含めて PluginManager が決める
            m_rows.push_back(r);
        }
    }

    m_list.count = (int)m_rows.size();
    m_btnToggle.assign(m_rows.size(), UiButton{});
    m_btnReset.assign(m_rows.size(), UiButton{});
    m_list.ScrollBy(0);
    ApplyRowRects();
    m_dirty = true;
}

SettingsPanel::Value SettingsPanel::ValueOf(int row) const
{
    Value v;
    if (row < 0 || row >= (int)m_rows.size() || m_rows[row].isHeader) return v;
    const Row& r = m_rows[row];

    if (r.owner == MEMESTICKER_HOST_PLUGINID) return v;   // 基盤の項目は今は無い（スリープで足す）
    for (const PluginManager::SettingInfo& si : m_plugins->Settings(r.owner)) {
        if (si.key != r.key) continue;
        v.value = si.value; v.def = si.defValue; v.locked = si.locked; v.ok = true;
        break;
    }
    return v;
}

bool SettingsPanel::SetValue(int row, bool value)
{
    const Row& r = m_rows[row];
    if (r.owner == MEMESTICKER_HOST_PLUGINID) return false;   // 基盤の項目は今は無い
    return m_plugins->SetSetting(r.owner, r.key, value);
}

bool SettingsPanel::ResetValue(int row)
{
    const Row& r = m_rows[row];
    if (r.owner == MEMESTICKER_HOST_PLUGINID) return false;
    return m_plugins->ResetSetting(r.owner, r.key);
}

void SettingsPanel::SaveAll()
{
    m_host->Save(m_configDir);   // 基盤の設定（スリープ）
    int last = -1;
    for (const Row& r : m_rows) {
        if (r.owner == MEMESTICKER_HOST_PLUGINID || r.owner == last) continue;
        last = r.owner;
        m_plugins->SaveSettings(r.owner);
    }
    m_unsaved = false;
    if (m_onSaved) m_onSaved();
}

void SettingsPanel::DiscardAll()
{
    m_host->Load(m_configDir);
    int last = -1;
    for (const Row& r : m_rows) {
        if (r.owner == MEMESTICKER_HOST_PLUGINID || r.owner == last) continue;
        last = r.owner;
        m_plugins->ReloadSettings(r.owner);
    }
    m_unsaved = false;
}

int SettingsPanel::HitTest(const HitTestContext*)
{
    return m_visible ? 1 : 0;
}

bool SettingsPanel::Update()
{
    if (!m_visible) return false;

    Placement pl{};
    if (!m_surfaces->GetPlacement(m_surfaceId, pl)) return false;
    const RECT abs = resolveToAbsolute(pl, m_surfaces->MonitorRect());
    const int mx = *m_cursorX - abs.left;
    const int my = *m_cursorY - abs.top;

    // 重なり順を尊重する。最前面が自分でなければ操作を受けない
    if (m_surfaces->TopmostIdAt(*m_cursorX, *m_cursorY) != m_surfaceId) {
        bool changed = false;
        auto clear = [&](UiButton& b) {
            if (b.hovered || b.pressed) changed = true;
            b.hovered = false; b.pressed = false;
            };
        for (auto& b : m_btnToggle) clear(b);
        for (auto& b : m_btnReset)  clear(b);
        clear(m_btnSave);
        clear(m_btnClose);
        if (m_list.hoveredRow != -1) { m_list.hoveredRow = -1; changed = true; }
        if (m_dirty) { m_dirty = false; return true; }
        return changed;
    }

    const bool down     = m_input->IsDown(VK_LBUTTON);
    const bool pressed  = m_input->IsPressed(VK_LBUTTON);
    const bool released = m_input->IsReleased(VK_LBUTTON);
    bool changed = false;

    // 終了を構えている間に、終了以外を押したらやめる
    if (m_quitArmed && pressed) {
        bool onQuit = false;
        for (size_t i = 0; i < m_rows.size(); ++i)
            if (m_rows[i].action && UiHit(m_btnToggle[i].rect, mx, my)) onQuit = true;
        if (!onQuit) { m_quitArmed = false; changed = true; }
    }

    if (*m_wheel != 0 && UiHit(m_list.rect, mx, my)) {
        const int before = m_list.scroll;
        m_list.ScrollBy(-*m_wheel);
        if (m_list.scroll != before) changed = true;
    }

    // ✕：閉じる。未保存の変更は SetVisible が捨てる
    const bool prevClose = m_btnClose.hovered;
    if (m_btnClose.Update(mx, my, down, pressed, released)) {
        SetVisible(false);
        return true;
    }
    if (m_btnClose.hovered != prevClose) changed = true;

    const bool prevSave = m_btnSave.hovered;
    if (m_btnSave.Update(mx, my, down, pressed, released)) {
        SaveAll();
        return true;
    }
    if (m_btnSave.hovered != prevSave) changed = true;

    const int prevHover = m_list.hoveredRow;
    m_list.hoveredRow = m_list.RowAt(mx, my);
    if (m_list.hoveredRow != prevHover) changed = true;

    ApplyRowRects();
    for (size_t i = 0; i < m_rows.size(); ++i) {
        if (!m_list.RowVisible((int)i) || m_rows[i].isHeader) continue;

        const bool ht = m_btnToggle[i].hovered;
        const bool hr = m_btnReset[i].hovered;

        // 押すと実行するだけの項目（終了）。1回目は構えるだけ
        if (m_rows[i].action) {
            if (m_btnToggle[i].Update(mx, my, down, pressed, released)) {
                if (m_quitArmed && m_onQuit) { m_quitArmed = false; m_onQuit(); }
                else m_quitArmed = true;
                return true;
            }
            if (m_btnToggle[i].hovered != ht) changed = true;
            continue;
        }

        // 選択肢の項目（基盤）：押すたびに次の選択肢へ
        if (m_rows[i].choice) {
            const std::string& key = m_rows[i].key;
            if (m_btnToggle[i].Update(mx, my, down, pressed, released)) {
                if (IsLayoutKey(key)) {
                    // 置き場所：押すたびに位置の変更を始める・終える（同時に1つだけ）
                    const bool on = (m_editingKey != key);
                    StopLayoutEdit();
                    if (on) { m_editingKey = key; if (m_onLayoutEdit) m_onLayoutEdit(key, true); }
                }
                else { ChoiceNext(key); m_unsaved = true; }
                return true;
            }
            if (m_btnReset[i].Update(mx, my, down, pressed, released)) {
                if (!ChoiceIsDefault(key)) {
                    ChoiceReset(key);
                    if (!IsLayoutKey(key)) m_unsaved = true;   // 置き場所はすぐ保存済み
                }
                return true;
            }
            if (m_btnToggle[i].hovered != ht || m_btnReset[i].hovered != hr) changed = true;
            continue;
        }

        const Value v = ValueOf((int)i);

        if (m_btnToggle[i].Update(mx, my, down, pressed, released)) {
            if (v.ok && !v.locked && SetValue((int)i, !v.value)) m_unsaved = true;
            return true;
        }
        if (m_btnReset[i].Update(mx, my, down, pressed, released)) {
            if (v.ok && !v.locked && v.value != v.def && ResetValue((int)i)) m_unsaved = true;
            return true;
        }
        if (m_btnToggle[i].hovered != ht || m_btnReset[i].hovered != hr) changed = true;
    }

    if (m_dirty) { changed = true; m_dirty = false; }
    return changed;
}

void SettingsPanel::Draw(const DrawContext* dc)
{
    if (!m_visible) return;
    ApplyRowRects();

    const RECT full{ 0, 0, dc->width, dc->height };
    UiDrawPanel(dc, full, m_style);

    UiDrawTextIn(dc, HeaderRect(), "Settings", m_style.padX);
    UiDrawButton(dc, m_btnSave, m_unsaved ? "Save *" : "Save", m_style);
    UiDrawButton(dc, m_btnClose, "\xC3\x97", m_style);   // ×

    for (int i = 0; i < (int)m_rows.size(); ++i) {
        if (!m_list.RowVisible(i)) continue;
        const RECT row = m_list.RowRect(i);

        if (m_rows[i].isHeader) {
            dc->FillRect(dc->impl, row, m_style.item.r, m_style.item.g,
                m_style.item.b, m_style.item.a * 0.6f);
            UiDrawTextClipped(dc, row, m_rows[i].label.c_str(), 8);
            continue;
        }

        if (i == m_list.hoveredRow)
            dc->FillRect(dc->impl, row, m_style.itemHover.r, m_style.itemHover.g,
                m_style.itemHover.b, m_style.itemHover.a);

        const RowRects r = RowLayout(i);

        if (m_rows[i].action) {
            UiDrawTextClipped(dc, r.name, m_rows[i].label.c_str(), 4);
            if (m_quitArmed) {
                dc->FillRect(dc->impl, m_btnToggle[i].rect, 0.75f, 0.30f, 0.25f, 0.95f);
                UiDrawTextCentered(dc, m_btnToggle[i].rect, "もう一度押す");
            }
            else UiDrawButton(dc, m_btnToggle[i], "終了", m_style);
            continue;
        }

        if (m_rows[i].choice) {
            std::string label = m_rows[i].label;
            if (!ChoiceIsDefault(m_rows[i].key)) label += " *";
            UiDrawTextClipped(dc, r.name, label.c_str(), 4);
            if (m_rows[i].key == "autoStart") UiDrawToggle(dc, m_btnToggle[i], m_host->autoStart, true, m_style);
            else UiDrawButton(dc, m_btnToggle[i], ChoiceLabel(m_rows[i].key).c_str(), m_style);
            UiDrawButton(dc, m_btnReset[i], "Reset", m_style);
            continue;
        }

        const Value v = ValueOf(i);

        // 既定から変えている項目は印を付ける（何を触ったか分かるように）
        std::string label = m_rows[i].label;
        if (v.ok && v.value != v.def) label += " *";
        UiDrawTextClipped(dc, r.name, label.c_str(), 4);

        UiDrawToggle(dc, m_btnToggle[i], v.value, v.ok && !v.locked, m_style);
        if (!v.locked) UiDrawButton(dc, m_btnReset[i], "Reset", m_style);
    }

    UiDrawScrollbar(dc, m_list.rect, kScrollW,
        m_list.scroll, m_list.VisibleRows(), m_list.count, m_style);

    // 注記：カーソルのある行の、反映のタイミングや固定の説明
    const int hv = m_list.hoveredRow;
    if (hv >= 0 && hv < (int)m_rows.size() && !m_rows[hv].isHeader && !m_rows[hv].note.empty())
        UiDrawTextWrapped(dc, NoteRect(), m_rows[hv].note.c_str(), 4);
}

//------------------------------------------------------------
// 選択肢の項目（基盤）
//------------------------------------------------------------
bool SettingsPanel::ChoiceIsDefault(const std::string& key) const
{
    const HostSettings d;
    if (key == "autoStart")    return m_host->autoStart == d.autoStart;
    if (key == "sleepSeconds") return m_host->sleepSeconds == d.sleepSeconds;
    if (key == "renderLimit")  return m_host->renderLimit == d.renderLimit;
    if (key == "statusPos")    return !m_layout || !m_layout->status.custom;
    if (key == "notifyPos")    return !m_layout || !m_layout->notify.custom;
    return true;
}

void SettingsPanel::ChoiceNext(const std::string& key)
{
    if (key == "autoStart") m_host->autoStart = !m_host->autoStart;
    else if (key == "sleepSeconds") m_host->sleepSeconds = HostSettings::NextSleepChoice(m_host->sleepSeconds);
    else if (key == "renderLimit") m_host->renderLimit = HostSettings::NextRenderLimit(m_host->renderLimit);
}

void SettingsPanel::ChoiceReset(const std::string& key)
{
    const HostSettings d;
    if (key == "autoStart") m_host->autoStart = d.autoStart;
    else if (key == "sleepSeconds") m_host->sleepSeconds = d.sleepSeconds;
    else if (key == "renderLimit") m_host->renderLimit = d.renderLimit;
    else if (IsLayoutKey(key) && m_layout) {
        // 置き場所は Save を待たずにすぐ保存し、画面にも当てる
        if (key == "statusPos") m_layout->status = PanelPosition();
        else                    m_layout->notify = PanelPosition();
        m_layout->Save(m_configDir);
        if (m_onLayoutReset) m_onLayoutReset();
    }
}

std::string SettingsPanel::ChoiceLabel(const std::string& key) const
{
    if (key == "autoStart")    return m_host->autoStart ? "ON" : "OFF";
    if (key == "sleepSeconds") return HostSettings::SleepLabel(m_host->sleepSeconds);
    if (key == "renderLimit")  return HostSettings::RenderLimitLabel(m_host->renderLimit, m_refreshHz);
    if (key == "statusPos" || key == "notifyPos") {
        if (key == m_editingKey) return "移動中（押して終了）";
        if (!m_layout) return "既定";
        const PanelPosition& p = (key == "statusPos") ? m_layout->status : m_layout->notify;
        return p.custom ? std::string(AnchorName(p.anchor)) + " 基準" : std::string("既定");
    }
    return std::string();
}
