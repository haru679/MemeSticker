#include "SettingsPanel.h"
#include "HostUiStyle.h"
#include "SurfaceManager.h"
#include "PluginManager.h"
#include "HostSettings.h"
#include "HostLayout.h"
#include "AnchorSnap.h"
#include "InputState.h"
#include "PlacementResolve.h"
#include "AutoStart.h"
#include "HostTextApi.h"
#include <algorithm>

namespace {
    const int kPad      = 16;
    const int kTitleH   = 32;   // 1段目：画面の名前・Save・×
    const int kSearchH  = 30;   // 2段目：検索の欄と「@ プラグイン」
    const int kFilterH  = 28;   // 3段目：表示の切替
    const int kColH     = 20;   // 列の見出し
    const int kRowH     = 32;
    const int kListRows = 10;
    const int kGap      = 10;
    const int kScrollW  = 10;

    const int kNameW   = 270;   // 項目名（見切る。省略しない名前は詳細欄に出す）
    const int kToggleW = 180;   // 値（ON/OFF・選択肢。「モニターに合わせる」が入る幅）
    const int kMiniW   = 74;    // Default
    const int kSaveW   = 74;
    const int kCloseW  = 32;    // ×
    const int kAtW     = 124;   // 「@ プラグイン」

    const int kPanelW = kPad + kNameW + kGap + kToggleW + kGap + kMiniW + kGap + kScrollW + kPad;
    const int kNoteH  = 132;    // 詳細欄（名前＋注記3行）

    const char* const kFilterLabel[] = { "全部", "変更済み" };

    // 中身の注意の行のキー（"tag:sexual" など）。基盤の設定の blockedTags を読み書きする
    const char* const kTagKeyPrefix = "tag:";
    bool IsTagKey(const std::string& key) { return key.rfind(kTagKeyPrefix, 0) == 0; }
    std::string TagOf(const std::string& key) { return key.substr(4); }

    RECT TitleRect() { return RECT{ kPad, kPad, kPanelW - kPad, kPad + kTitleH }; }
    RECT CloseRect() { const RECT t = TitleRect(); return RECT{ t.right - kCloseW, t.top, t.right, t.bottom }; }
    RECT SaveRect() { const RECT c = CloseRect(); return RECT{ c.left - kGap - kSaveW, c.top, c.left - kGap, c.bottom }; }
    LONG TitleLineY() { return TitleRect().bottom + 5; }

    RECT SearchRowRect() { const LONG t = TitleLineY() + 7; return RECT{ kPad, t, kPanelW - kPad, t + kSearchH }; }
    RECT AtRect() { const RECT s = SearchRowRect(); return RECT{ s.right - kAtW, s.top, s.right, s.bottom }; }
    RECT SearchRect() { const RECT s = SearchRowRect(); const RECT a = AtRect(); return RECT{ s.left, s.top, a.left - 6, s.bottom }; }
    RECT FilterRowRect() { const LONG t = SearchRowRect().bottom + 6; return RECT{ kPad, t, kPanelW - kPad, t + kFilterH }; }
    RECT ColumnRect() { const LONG t = FilterRowRect().bottom + 8; return RECT{ kPad, t, kPanelW - kPad, t + kColH }; }
    RECT ListRect() {
        const LONG top = ColumnRect().bottom + 2;
        return RECT{ kPad, top, kPanelW - kPad, top + (LONG)kRowH * kListRows };
    }
    RECT NoteRect() {
        const LONG top = ListRect().bottom + kGap;
        return RECT{ kPad, top, kPanelW - kPad, top + kNoteH };
    }
    const int kPanelH = (int)NoteRect().bottom + kPad;
}

SettingsPanel::RowRects SettingsPanel::RowLayout(int i) const
{
    const RECT row = m_list.RowRect(i);
    RowRects r{};
    LONG x = row.left;
    r.name   = RECT{ x, row.top, x + kNameW, row.bottom };              x += kNameW + kGap;
    r.toggle = RECT{ x, row.top + 3, x + kToggleW, row.bottom - 3 };    x += kToggleW + kGap;
    r.reset  = RECT{ x, row.top + 3, x + kMiniW, row.bottom - 3 };
    return r;
}

// はみ出していて下にまだ行がある時は、一覧の下端に「▼」の帯が重なる。
// 帯の下に隠れたボタンは押せないようにする（見えない物を押させない）。
LONG SettingsPanel::ListHotBottom() const
{
    return UiListHotBottom(m_list);
}

void SettingsPanel::ApplyRowRects()
{
    const LONG hotBottom = ListHotBottom();
    for (size_t i = 0; i < m_view.size(); ++i) {
        const RECT none{ 0, 0, 0, 0 };
        if (m_view[i].isHeader || !m_list.RowVisible((int)i)) {
            m_btnToggle[i].rect = m_btnReset[i].rect = none;   // 見出し・見えていない行は押せない
            continue;
        }
        const RowRects r = RowLayout((int)i);
        const bool hidden = r.toggle.bottom > hotBottom;   // 帯の下に隠れた行は押せない
        m_btnToggle[i].rect = hidden ? none : r.toggle;
        m_btnReset[i].rect  = hidden ? none : r.reset;
    }
}

void SettingsPanel::Create(SurfaceManager& surfaces, PluginManager& plugins, HostSettings& hostSettings,
    InputState& input, const int& cursorX, const int& cursorY,
    const int& wheelNotches, const std::wstring& configDir)
{
    m_style    = HostUiStyle();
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
    m_btnAt.rect     = AtRect();
    m_search.rect    = SearchRect();
    m_search.maxChars = 48;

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
    if (!v) { m_markOwner = -1; m_markKey.clear(); }   // 示していた枠も閉じたら消す
    m_quitArmed = false;
    // 保存せずに閉じたら、保存してある状態に戻す（×・ホットキー・ランチャーのどれでも同じ）
    if (!v && m_visible && m_unsaved) DiscardAll();
    if (!v && m_search.focused) {
        // 打っている途中で閉じたら確定して、文字入力を返す
        m_search.Commit();
        if (m_textApi.text && m_textApi.text->EndTextInput) m_textApi.text->EndTextInput(m_textApi.host);
        m_searchInput.active = false;
    }
    m_visible = v;
    // 自動起動はタスクマネージャーでも変えられるので、開くたびに今の状態を読み直す
    if (v && !m_unsaved) m_host->autoStart = AutoStart::IsEnabled();
    if (v) RefreshRows();
    m_surfaces->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID);   // 奥に隠れると操作できない
    m_dirty = true;
}

bool SettingsPanel::IsMarked(int row) const
{
    if (m_markKey.empty() || row < 0 || row >= (int)m_rows.size()) return false;
    return m_rows[(size_t)row].owner == m_markOwner && m_rows[(size_t)row].key == m_markKey;
}

bool SettingsPanel::OpenAt(int owner, const std::string& key)
{
    if (!m_visible) SetVisible(true);   // 一覧を取り直してから探す（止まっていた持ち主も並ぶ）
    else m_surfaces->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID);
    int found = -1;
    for (size_t r = 0; r < m_rows.size(); ++r)
        if (m_rows[r].owner == owner && m_rows[r].key == key && !m_rows[r].action) { found = (int)r; break; }
    if (found < 0) return false;

    // 絞り込みを外して、その行が必ず一覧に出るようにする
    m_search.text.clear();
    m_search.caret = 0;
    m_filter = kAll;
    RebuildView();
    m_markOwner = owner;
    m_markKey = key;
    m_noteRow = found;   // 詳細欄にもその項目の説明を出す
    for (size_t v = 0; v < m_view.size(); ++v) {
        if (m_view[v].isHeader || m_view[v].row != found) continue;
        m_list.scroll = (int)v - 1;   // 上に持ち主の見出しが見えるように
        if (m_list.scroll > m_list.MaxScroll()) m_list.scroll = m_list.MaxScroll();
        if (m_list.scroll < 0) m_list.scroll = 0;
        break;
    }
    m_dirty = true;
    return true;
}

// 全部の項目を組み直す。基盤を先頭に、プラグインは表示名の A-Z 順（キー設定画面と同じ並び）。
void SettingsPanel::RefreshRows()
{
    m_rows.clear();
    m_noteRow = -1;

    // 基盤の項目（先頭に見出し無しで並べる）。
    // 全体の常時描画（検証用）は Ctrl+Alt+G のその場限りの切り替えで、ここには置かない。
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "quit";
        r.ownerName = "基盤";
        r.label = "アプリを終了";
        r.note = "メメステを終了します（2回押し）。保存していない設定は捨てます";
        r.action = true;
        m_rows.push_back(r);
    }
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "update";
        r.ownerName = "基盤";
        r.label = "追加・更新";
        r.note = "新しい版の zip（MakeRelease で作った物か、プラグイン1つの zip）を選ぶと、何が増える・変わるかを"
                 "見せてから入れます。設定と保存データ（user）はそのままです。ランチャーの「追加・更新…」と同じ";
        r.action = true;
        m_rows.push_back(r);
    }
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "exportUser";
        r.ownerName = "基盤";
        r.label = "引き継ぎ：書き出す";
        r.note = "設定と保存データ（user フォルダ）を丸ごと1つの zip にします。別の PC の「読み込む」で持っていけます。"
                 "作ったステッカーの画像も入るので、人に渡す時は気をつけてください";
        r.action = true;
        m_rows.push_back(r);
    }
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "importUser";
        r.ownerName = "基盤";
        r.label = "引き継ぎ：読み込む";
        r.note = "書き出した zip を選ぶと、中身（基盤・プラグインごと）を見せて、選んだ物だけ置き換えます。"
                 "今の物は backup フォルダに残します。読み込んだら再起動します";
        r.action = true;
        m_rows.push_back(r);
    }
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "autoStart";
        r.ownerName = "基盤";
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
        r.ownerName = "基盤";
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
        r.ownerName = "基盤";
        r.label = "デバッグ情報の位置";
        r.note = "値を押すと位置の変更を始め、ドラッグで動かせます。もう一度押すと終わります。"
                 "離した位置がすぐ保存され、起動した時の位置になります。Default で既定（右上）に戻します";
        r.choice = true;
        m_rows.push_back(r);
    }
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "notifyPos";
        r.ownerName = "基盤";
        r.label = "通知の位置";
        r.note = "値を押すと見本の枠が出て、ドラッグで動かせます。もう一度押すと終わります。"
                 "離した位置がすぐ保存されます。Default で既定（下の中央・タスクバーの少し上）に戻します";
        r.choice = true;
        m_rows.push_back(r);
    }
    {
        Row r;
        r.owner = MEMESTICKER_HOST_PLUGINID;
        r.key = "renderLimit";
        r.ownerName = "基盤";
        r.label = "描画の上限";
        r.note = "これ以上は描かない、という天井。上限を超えない範囲で、モニターの書き換えが"
                 "割り切れる一番高い値で描く（間隔が均等になり滑らか）。押すたびに切り替わります。すぐ反映";
        r.choice = true;
        m_rows.push_back(r);
    }

    // 中身の注意（plugin.json の contentTags）。読み込まないタグを選ぶ。基盤の項目だが見出しを分ける
    {
        int n = 0;
        const PluginMeta::TagInfo* tags = PluginMeta::KnownTags(n);
        for (int i = 0; i < n; ++i) {
            Row r;
            r.owner = MEMESTICKER_HOST_PLUGINID;
            r.key = std::string(kTagKeyPrefix) + tags[i].tag;
            r.ownerName = "中身の注意（読み込むプラグイン）";
            r.label = tags[i].longLabel;
            r.note = "この注意が書かれたプラグインを読み込むか。「読み込まない」にすると、入っていても動かず、"
                     "一覧にも出ません（ランチャーの「読込失敗も出す」で理由が見られます）。Save で反映";
            r.choice = true;
            m_rows.push_back(r);
        }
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
        for (const PluginManager::SettingInfo& si : m_plugins->Settings(p.pluginId)) {
            Row r;
            r.owner = p.pluginId;
            r.key = si.key;
            r.label = si.label;
            r.note = si.note;   // 固定の説明も含めて PluginManager が決める
            r.ownerName = p.displayName;
            r.running = p.running;
            m_rows.push_back(r);
        }
    }
    // 示している行があれば、取り直した後も詳細欄に出し続ける
    for (size_t r = 0; r < m_rows.size(); ++r) if (IsMarked((int)r)) m_noteRow = (int)r;
    RebuildView();
}

// 検索・表示から、一覧に出す行を組み直す。持ち主が変わるところに見出し（件数付き）を挟む
void SettingsPanel::RebuildView()
{
    m_appliedQuery = m_search.text;
    const UiQuery q = UiQuery::Parse(m_appliedQuery.c_str());
    std::vector<int> hits;
    for (int i = 0; i < (int)m_rows.size(); ++i) {
        const Row& r = m_rows[(size_t)i];
        if (m_filter == kChanged && !IsChanged(i)) continue;
        if (!q.Match(r.label.c_str(), r.ownerName.c_str(), "")) continue;
        hits.push_back(i);
    }
    m_view.clear();
    for (size_t k = 0; k < hits.size(); ) {
        // 持ち主と見出しの名前が同じ間を1つの組にする（基盤の項目は「基盤」と「中身の注意」に分かれる）
        const Row& first = m_rows[(size_t)hits[k]];
        size_t end = k;
        while (end < hits.size() && m_rows[(size_t)hits[end]].owner == first.owner
            && m_rows[(size_t)hits[end]].ownerName == first.ownerName) ++end;
        ViewRow h;
        h.isHeader = true;
        h.title = m_rows[(size_t)hits[k]].ownerName;
        h.running = m_rows[(size_t)hits[k]].running;
        h.count = (int)(end - k);
        m_view.push_back(h);
        for (; k < end; ++k) { ViewRow v; v.row = hits[k]; m_view.push_back(v); }
    }
    m_list.count = (int)m_view.size();
    m_btnToggle.assign(m_view.size(), UiButton{});
    m_btnReset.assign(m_view.size(), UiButton{});
    m_list.ScrollBy(0);
    ApplyRowRects();
    m_dirty = true;
}

bool SettingsPanel::IsChanged(int row) const
{
    if (row < 0 || row >= (int)m_rows.size()) return false;
    const Row& r = m_rows[(size_t)row];
    if (r.action) return false;
    if (r.choice) return !ChoiceIsDefault(r.key);
    const Value v = ValueOf(row);
    return v.ok && v.value != v.def;
}

// 検索の欄の文字入力。基盤の文字入力を、基盤の持ち主として使う（キー設定と同じ）
bool SettingsPanel::PumpText()
{
    const unsigned long long now = GetTickCount64();
    const double delta = m_lastTickMs ? (double)(now - m_lastTickMs) : 0.0;
    m_lastTickMs = now;
    if (!m_text) return false;
    if (!m_textApi.host) HostTextApi::Init(m_textApi, m_text);
    UiTextField* fields[] = { &m_search };
    bool changed = m_searchInput.Pump(&m_textApi, m_surfaceId, fields, 1, delta);
    if (m_search.text != m_appliedQuery) { RebuildView(); changed = true; }
    return changed;
}

SettingsPanel::Value SettingsPanel::ValueOf(int row) const
{
    Value v;
    if (row < 0 || row >= (int)m_rows.size()) return v;
    const Row& r = m_rows[(size_t)row];

    if (r.owner == MEMESTICKER_HOST_PLUGINID) return v;   // 基盤の項目は選択肢（Choice…）で扱う
    for (const PluginManager::SettingInfo& si : m_plugins->Settings(r.owner)) {
        if (si.key != r.key) continue;
        v.value = si.value; v.def = si.defValue; v.locked = si.locked; v.ok = true;
        break;
    }
    return v;
}

bool SettingsPanel::SetValue(int row, bool value)
{
    const Row& r = m_rows[(size_t)row];
    if (r.owner == MEMESTICKER_HOST_PLUGINID) return false;
    return m_plugins->SetSetting(r.owner, r.key, value);
}

bool SettingsPanel::ResetValue(int row)
{
    const Row& r = m_rows[(size_t)row];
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

    bool changed = PumpText();

    Placement pl{};
    if (!m_surfaces->GetPlacement(m_surfaceId, pl)) return changed;
    const RECT abs = resolveToAbsolute(pl, m_surfaces->MonitorRect());
    const int mx = *m_cursorX - abs.left;
    const int my = *m_cursorY - abs.top;

    // 重なり順を尊重する。最前面が自分でなければ操作を受けない
    if (m_surfaces->TopmostIdAt(*m_cursorX, *m_cursorY) != m_surfaceId) {
        auto clear = [&](UiButton& b) {
            if (b.hovered || b.pressed) changed = true;
            b.hovered = false; b.pressed = false;
            };
        for (auto& b : m_btnToggle) clear(b);
        for (auto& b : m_btnReset)  clear(b);
        for (auto& b : m_btnFilter) clear(b);
        clear(m_btnSave);
        clear(m_btnClose);
        clear(m_btnAt);
        if (m_list.hoveredRow != -1) { m_list.hoveredRow = -1; changed = true; }
        if (m_search.hovered) { m_search.hovered = false; changed = true; }
        if (m_dirty) { m_dirty = false; return true; }
        return changed;
    }

    const bool down     = m_input->IsDown(VK_LBUTTON);
    const bool pressed  = m_input->IsPressed(VK_LBUTTON);
    const bool released = m_input->IsReleased(VK_LBUTTON);

    // 終了を構えている間に、終了以外を押したらやめる
    if (m_quitArmed && pressed) {
        bool onQuit = false;
        for (size_t i = 0; i < m_view.size(); ++i)
            if (!m_view[i].isHeader && m_rows[(size_t)m_view[i].row].key == "quit" && UiHit(m_btnToggle[i].rect, mx, my)) onQuit = true;
        if (!onQuit) { m_quitArmed = false; changed = true; }
    }

    if (*m_wheel != 0 && UiHit(m_list.rect, mx, my)) {
        const int before = m_list.scroll;
        m_list.ScrollBy(-*m_wheel);
        if (m_list.scroll != before) changed = true;
    }

    auto button = [&](UiButton& b) {
        const bool before = b.hovered;
        const bool fired = b.Update(mx, my, down, pressed, released);
        if (b.hovered != before) changed = true;
        return fired;
    };

    // ×：閉じる。未保存の変更は SetVisible が捨てる
    if (button(m_btnClose)) { SetVisible(false); return true; }
    if (button(m_btnSave))  { SaveAll(); RebuildView(); return true; }

    // 検索の欄と「@ プラグイン」（欄に入って、末尾に @ を足す）
    if (m_search.Update(mx, my, down, pressed, released)) changed = true;
    if (button(m_btnAt)) {
        if (!m_search.focused) m_search.Focus();
        m_search.caret = m_search.text.size();
        m_search.anchor = UiTextField::kNoAnchor;
        if (!m_search.text.empty() && m_search.text.back() != ' ') m_search.InsertText(" ");
        m_search.InsertText("@");
        return true;
    }
    for (int f = 0; f < kFilterCount; ++f)
        if (button(m_btnFilter[f]) && m_filter != f) { m_filter = f; RebuildView(); return true; }

    const int prevHover = m_list.hoveredRow;
    m_list.hoveredRow = m_list.RowAt(mx, my);
    if (m_list.hoveredRow >= 0 && my >= ListHotBottom()) m_list.hoveredRow = -1;   // 帯の上は行ではない
    if (m_list.hoveredRow != prevHover) changed = true;
    // 示している枠は、ほかの行を押したら消す（示した行を押す間は残す）
    if (pressed && !m_markKey.empty() && m_list.hoveredRow >= 0 && m_list.hoveredRow < (int)m_view.size()
        && !m_view[(size_t)m_list.hoveredRow].isHeader && !IsMarked(m_view[(size_t)m_list.hoveredRow].row)) {
        m_markOwner = -1;
        m_markKey.clear();
        changed = true;
    }
    // 詳細欄：カーソルのある行を出し、外れても最後の行を残す（読んでいる途中で消えないように）
    if (m_list.hoveredRow >= 0 && m_list.hoveredRow < (int)m_view.size() && !m_view[(size_t)m_list.hoveredRow].isHeader
        && m_view[(size_t)m_list.hoveredRow].row != m_noteRow) {
        m_noteRow = m_view[(size_t)m_list.hoveredRow].row;
        changed = true;
    }

    ApplyRowRects();
    for (size_t i = 0; i < m_view.size(); ++i) {
        if (!m_list.RowVisible((int)i) || m_view[i].isHeader) continue;
        const int ri = m_view[i].row;
        const Row& row = m_rows[(size_t)ri];

        // 押すと実行するだけの項目。終了は1回目は構えるだけ（間違えて押しても止まらないように）
        if (row.action) {
            if (button(m_btnToggle[i])) {
                if (row.key != "quit") { if (m_onAction) m_onAction(row.key); return true; }
                if (m_quitArmed && m_onQuit) { m_quitArmed = false; m_onQuit(); }
                else m_quitArmed = true;
                return true;
            }
            continue;
        }

        // 選択肢の項目（基盤）：押すたびに次の選択肢へ
        if (row.choice) {
            const std::string key = row.key;
            if (button(m_btnToggle[i])) {
                if (IsLayoutKey(key)) {
                    // 置き場所：押すたびに位置の変更を始める・終える（同時に1つだけ）
                    const bool on = (m_editingKey != key);
                    StopLayoutEdit();
                    if (on) { m_editingKey = key; if (m_onLayoutEdit) m_onLayoutEdit(key, true); }
                }
                else { ChoiceNext(key); m_unsaved = true; }
                if (m_filter == kChanged) RebuildView();
                return true;
            }
            if (button(m_btnReset[i])) {
                if (!ChoiceIsDefault(key)) {
                    ChoiceReset(key);
                    if (!IsLayoutKey(key)) m_unsaved = true;   // 置き場所はすぐ保存済み
                    if (m_filter == kChanged) RebuildView();
                }
                return true;
            }
            continue;
        }

        const Value v = ValueOf(ri);
        if (button(m_btnToggle[i])) {
            if (v.ok && !v.locked && SetValue(ri, !v.value)) m_unsaved = true;
            if (m_filter == kChanged) RebuildView();
            return true;
        }
        if (button(m_btnReset[i])) {
            if (v.ok && !v.locked && v.value != v.def && ResetValue(ri)) m_unsaved = true;
            if (m_filter == kChanged) RebuildView();
            return true;
        }
    }

    if (m_dirty) { changed = true; m_dirty = false; }
    return changed;
}

// 詳細欄：省略しない名前と持ち主、注記。検索の欄に触れている間は検索の書き方（記号の一覧を軽く）
void SettingsPanel::DrawDetail(const DrawContext* dc, const RECT& box)
{
    const int lh = m_lineHeight;
    const int x0 = (int)box.left + 10;
    int y = (int)box.top + 6;
    if (m_search.focused || m_search.hovered || m_btnAt.hovered) {
        struct Item { const char* sym; const char* what; };
        const Item rows[2][3] = { { { "abc", "項目" }, { "@abc", "プラグイン" }, { "", "" } },
                                  { { "空白", "and" }, { "|", "or" }, { "-abc", "not" } } };
        for (const auto& r : rows) {
            for (int i = 0; i < 3; ++i) {
                if (!*r[i].sym) continue;
                UiDrawTextColored(dc, r[i].sym, x0 + i * 180, y, m_style.accent);
                UiDrawTextColored(dc, r[i].what, x0 + i * 180 + 64, y, UiColor{ 1, 1, 1, 1 });
            }
            y += lh + 2;
        }
        UiDrawTextColored(dc, "@data　　スリープ | 描画", x0, y, m_style.dim);
        return;
    }
    if (m_noteRow < 0 || m_noteRow >= (int)m_rows.size()) {
        UiDrawTextColored(dc, "項目にカーソルを乗せると、ここに詳しく出ます", x0, y, m_style.dim);
        return;
    }
    const Row& r = m_rows[(size_t)m_noteRow];
    UiDrawTextColored(dc, r.label.c_str(), x0, y, UiColor{ 1, 1, 1, 1 });
    const int nw = dc->TextWidth ? dc->TextWidth(dc->impl, r.label.c_str()) : 100;
    UiDrawTextColored(dc, r.ownerName.c_str(), x0 + nw + 12, y, m_style.dim);
    y += lh + 4;
    if (!r.note.empty()) {
        // 読ませる文の大きさで（本文より小さく、文の量を入れる）
        UiFont(dc, m_style.fontText);
        UiDrawTextWrapped(dc, RECT{ box.left + 6, y, box.right - 8, box.bottom - 4 }, r.note.c_str(), 4);
        UiFont(dc, 0);
    }
}

void SettingsPanel::Draw(const DrawContext* dc)
{
    if (!m_visible) return;
    const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
    m_lineHeight = lh;
    ApplyRowRects();

    const RECT full{ 0, 0, dc->width, dc->height };
    UiDrawPanel(dc, full, m_style);
    char buf[64];

    // 1段目：画面の名前・Save・×（未保存なら Save を目立たせる）
    UiDrawTitle(dc, TitleRect(), "設定", m_style);
    if (m_unsaved) {
        const UiColor& c = m_btnSave.pressed ? m_style.itemActive : (m_btnSave.hovered ? m_style.itemHover : m_style.selected);
        dc->FillRect(dc->impl, m_btnSave.rect, c.r, c.g, c.b, c.a);
        UiDrawTextCentered(dc, m_btnSave.rect, "Save *");
    }
    else UiDrawButton(dc, m_btnSave, "Save", m_style);
    UiDrawButton(dc, m_btnClose, "×", m_style);
    dc->FillRect(dc->impl, RECT{ kPad, TitleLineY(), kPanelW - kPad, TitleLineY() + 1 },
        m_style.dim.r, m_style.dim.g, m_style.dim.b, 0.3f);

    // 2段目：検索の欄と「@ プラグイン」
    UiDrawTextFieldHint(dc, m_search, "項目・プラグインの名前で探す", m_style);
    UiDrawButton(dc, m_btnAt, "@ プラグイン", m_style);

    // 3段目：表示の切替
    {
        const RECT f = FilterRowRect();
        int x = (int)f.left + UiDrawSmall(dc, f, (int)f.left, "表示", m_style.dim, m_style) + 10;
        for (int i = 0; i < kFilterCount; ++i) {
            const int w = (dc->TextWidth ? dc->TextWidth(dc->impl, kFilterLabel[i]) : 60) + 20;
            m_btnFilter[i].rect = RECT{ x, f.top, x + w, f.bottom };   // 文字の幅で決まるので描く時に決める
            x += w;
            const UiButton& b = m_btnFilter[i];
            const UiColor& c = (i == m_filter) ? m_style.selected
                : (b.pressed ? m_style.itemActive : (b.hovered ? m_style.itemHover : m_style.item));
            dc->FillRect(dc->impl, b.rect, c.r, c.g, c.b, c.a);
            UiDrawTextCentered(dc, b.rect, kFilterLabel[i]);
        }
    }

    // 列の見出し
    {
        const RECT col = ColumnRect();
        const RowRects r = RowLayout(0);
        UiDrawSmall(dc, col, (int)r.name.left + 8, "項目", m_style.dim, m_style);
        UiDrawSmall(dc, col, (int)r.toggle.left + 4, "値", m_style.dim, m_style);
        sprintf_s(buf, "%d", (int)std::count_if(m_view.begin(), m_view.end(), [](const ViewRow& v) { return !v.isHeader; }));
        UiDrawSmall(dc, col, (int)col.right - UiSmallWidth(dc, buf, m_style), buf, m_style.faint, m_style);
    }

    dc->FillRect(dc->impl, m_list.rect, m_style.item.r, m_style.item.g, m_style.item.b, 0.25f);
    for (int i = 0; i < (int)m_view.size(); ++i) {
        if (!m_list.RowVisible(i)) continue;
        RECT rowRc = m_list.RowRect(i);
        rowRc.right -= kScrollW + 1;   // スクロールバーに掛けない

        // 見出し：持ち主の区切り。左に色の帯、右に件数。停止中は名前の横に薄く
        if (m_view[(size_t)i].isHeader) {
            const ViewRow& h = m_view[(size_t)i];
            dc->FillRect(dc->impl, rowRc, m_style.item.r, m_style.item.g, m_style.item.b, 0.7f);
            dc->FillRect(dc->impl, RECT{ rowRc.left, rowRc.top, rowRc.left + 4, rowRc.bottom },
                m_style.accent.r, m_style.accent.g, m_style.accent.b, m_style.accent.a);
            UiDrawTextClipped(dc, rowRc, h.title.c_str(), 12);
            if (!h.running) {
                const int tw = dc->TextWidth ? dc->TextWidth(dc->impl, h.title.c_str()) : 80;
                UiDrawTextColored(dc, "停止中", (int)rowRc.left + 12 + tw + 10, UiTextTop(dc, rowRc), m_style.faint);
            }
            sprintf_s(buf, "%d", h.count);
            const int cw = dc->TextWidth ? dc->TextWidth(dc->impl, buf) : 20;
            UiDrawTextColored(dc, buf, (int)rowRc.right - 8 - cw, UiTextTop(dc, rowRc), m_style.dim);
            continue;
        }

        const int ri = m_view[(size_t)i].row;
        const Row& row = m_rows[(size_t)ri];
        const RowRects r = RowLayout(i);
        if (ri == m_noteRow && i != m_list.hoveredRow)
            dc->FillRect(dc->impl, rowRc, m_style.itemActive.r, m_style.itemActive.g, m_style.itemActive.b, 0.45f);
        if (i == m_list.hoveredRow)
            dc->FillRect(dc->impl, rowRc, m_style.itemHover.r, m_style.itemHover.g, m_style.itemHover.b, m_style.itemHover.a);

        // 既定から変えている項目は、左端に目立つ色の帯（文字を足さずに、何を触ったか分かるように）
        if (IsChanged(ri))
            dc->FillRect(dc->impl, RECT{ rowRc.left, rowRc.top + 4, rowRc.left + 3, rowRc.bottom - 4 },
                m_style.accent.r, m_style.accent.g, m_style.accent.b, m_style.accent.a);
        // OpenAt で示している行：青い面と2本の枠（どこを触ればよいか一目で分かるように）
        if (IsMarked(ri)) {
            dc->FillRect(dc->impl, rowRc, m_style.selected.r, m_style.selected.g, m_style.selected.b, 0.25f);
            UiDrawFrame(dc, rowRc, m_style.selected);
            UiDrawFrame(dc, RECT{ rowRc.left + 1, rowRc.top + 1, rowRc.right - 1, rowRc.bottom - 1 }, m_style.selected);
        }
        UiDrawTextClipped(dc, RECT{ r.name.left + 4, r.name.top, r.name.right, r.name.bottom }, row.label.c_str(), 4);

        // 押せない（帯の下に隠れた）行のボタンも、見た目は同じ所に描く
        auto drawAt = [&](const UiButton& b, const RECT& at, const char* label) {
            UiButton shown = b;
            shown.rect = at;
            UiDrawButton(dc, shown, label, m_style);
        };

        if (row.action) {
            if (row.key != "quit") drawAt(m_btnToggle[i], r.toggle, row.key == "exportUser" ? "書き出す…" : "zip を選ぶ…");
            else if (m_quitArmed) {
                dc->FillRect(dc->impl, r.toggle, m_style.danger.r * 0.75f, m_style.danger.g * 0.6f, m_style.danger.b * 0.6f, 0.95f);
                UiDrawTextCentered(dc, r.toggle, "もう一度押す");
            }
            else drawAt(m_btnToggle[i], r.toggle, "終了");
            continue;
        }

        if (row.choice) {
            if (row.key == "autoStart") {
                UiButton shown = m_btnToggle[i]; shown.rect = r.toggle;
                UiDrawToggle(dc, shown, m_host->autoStart, true, m_style);
            }
            else if (row.key == m_editingKey) {
                // 位置を変えている間は、押せば終わることが分かる色に
                dc->FillRect(dc->impl, r.toggle, m_style.accent.r, m_style.accent.g, m_style.accent.b, 0.35f);
                UiDrawFrame(dc, r.toggle, m_style.accent);
                UiDrawTextCentered(dc, r.toggle, ChoiceLabel(row.key).c_str());
            }
            else drawAt(m_btnToggle[i], r.toggle, ChoiceLabel(row.key).c_str());
            if (!ChoiceIsDefault(row.key)) drawAt(m_btnReset[i], r.reset, "Default");
            continue;
        }

        const Value v = ValueOf(ri);
        {
            UiButton shown = m_btnToggle[i]; shown.rect = r.toggle;
            UiDrawToggle(dc, shown, v.value, v.ok && !v.locked, m_style);
        }
        // 既定のままなら Default は出さない（押しても何も起きないので）
        if (!v.locked && v.ok && v.value != v.def) drawAt(m_btnReset[i], r.reset, "Default");
    }
    if (m_view.empty())
        UiDrawTextColored(dc, m_search.text.empty() ? "変更した項目はありません" : "見つかりません",
            (int)m_list.rect.left + 10, UiTextTop(dc, m_list.RowRect(0)), m_style.dim);

    // 一覧のスクロール：はみ出している時だけ、つまみと目立つ枠と「▼」
    UiDrawScrollbar(dc, RECT{ m_list.rect.left, m_list.rect.top + 1, m_list.rect.right - 1, m_list.rect.bottom - 1 },
        kScrollW, m_list.scroll, m_list.VisibleRows(), m_list.count, m_style);
    UiDrawScrollFrame(dc, m_list.rect, kScrollW + 1, m_list.scroll, m_list.VisibleRows(), m_list.count, m_style);

    // 詳細欄
    const RECT note = NoteRect();
    dc->FillRect(dc->impl, note, m_style.item.r, m_style.item.g, m_style.item.b, 0.25f);
    UiDrawFrame(dc, note, UiColor{ m_style.dim.r, m_style.dim.g, m_style.dim.b, 0.35f });
    DrawDetail(dc, note);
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
    if (IsTagKey(key))         return m_host->IsTagBlocked(TagOf(key)) == d.IsTagBlocked(TagOf(key));
    return true;
}

void SettingsPanel::ChoiceNext(const std::string& key)
{
    if (key == "autoStart") m_host->autoStart = !m_host->autoStart;
    else if (key == "sleepSeconds") m_host->sleepSeconds = HostSettings::NextSleepChoice(m_host->sleepSeconds);
    else if (key == "renderLimit") m_host->renderLimit = HostSettings::NextRenderLimit(m_host->renderLimit);
    else if (IsTagKey(key)) m_host->SetTagBlocked(TagOf(key), !m_host->IsTagBlocked(TagOf(key)));
}

void SettingsPanel::ChoiceReset(const std::string& key)
{
    const HostSettings d;
    if (key == "autoStart") m_host->autoStart = d.autoStart;
    else if (key == "sleepSeconds") m_host->sleepSeconds = d.sleepSeconds;
    else if (key == "renderLimit") m_host->renderLimit = d.renderLimit;
    else if (IsTagKey(key)) m_host->SetTagBlocked(TagOf(key), d.IsTagBlocked(TagOf(key)));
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
    if (IsTagKey(key))         return m_host->IsTagBlocked(TagOf(key)) ? "読み込まない" : "読み込む";
    if (key == "statusPos" || key == "notifyPos") {
        if (key == m_editingKey) return "移動中";
        if (!m_layout) return "Default";
        const PanelPosition& p = (key == "statusPos") ? m_layout->status : m_layout->notify;
        return p.custom ? std::string(AnchorName(p.anchor)) + " 基準" : std::string("Default");
    }
    return std::string();
}
