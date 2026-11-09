#include "HotkeyPanel.h"
#include "HostUiStyle.h"
#include "SurfaceManager.h"
#include "InputState.h"
#include "PlacementResolve.h"
#include "ConfigPaths.h"
#include "HostTextApi.h"
#include <cstdio>
#include <algorithm>

namespace {
    const int kPad      = 16;
    const int kTitleH   = 32;   // 1段目：画面の名前・保存・×
    const int kSearchH  = 30;   // 2段目：検索の欄と、記号を足すボタン
    const int kFilterH  = 28;   // 3段目：表示の切替と並びの切替
    const int kColH     = 20;   // 列の見出し
    const int kRowH     = 32;
    const int kListRows = 9;
    const int kGap      = 10;
    const int kScrollW  = 10;

    const int kNameW  = 220;   // 機能名（見切る。省略しない名前は詳細欄に出す）
    const int kKeyW   = 200;   // 今の割り当て（重なりの札も入る）
    const int kMiniW  = 64;    // Clear／Default
    const int kRunW   = 56;    // 実行
    const int kSaveW  = 74;    // 保存
    const int kReloadW = 84;   // 読み直す
    const int kCloseW = 32;    // ×
    const int kAtW    = 124;   // 「@ プラグイン」
    const int kHashW  = 80;    // 「# キー」
    const int kSortW  = 168;   // 「並び：持ち主ごと」

    const int kPanelW = kPad + kNameW + kGap + kRunW + kGap + kKeyW + kGap + kMiniW + kGap
                      + kMiniW + kGap + kScrollW + kPad;
    const int kDetailH = 172;  // 名前・札・説明2行・重なり2行

    // 表示の切替の文字（Filter の順）
    const char* const kFilterLabel[] = { "全部", "割り当て済み", "なし", "重なり" };   // Filter の並びと同じ

    // 開発用の機能の色（名前と札。名前に「開発中」と書かなくても分かるように）
    const UiColor kDebugColor{ 0.75f, 0.60f, 1.00f, 1.0f };

    RECT TitleRect() { return RECT{ kPad, kPad, kPanelW - kPad, kPad + kTitleH }; }
    RECT CloseRect() { const RECT t = TitleRect(); return RECT{ t.right - kCloseW, t.top, t.right, t.bottom }; }
    RECT SaveRect() { const RECT c = CloseRect(); return RECT{ c.left - kGap - kSaveW, c.top, c.left - kGap, c.bottom }; }
    RECT ReloadRect() { const RECT s = SaveRect(); return RECT{ s.left - kGap - kReloadW, s.top, s.left - kGap, s.bottom }; }
    LONG TitleLineY() { return TitleRect().bottom + 5; }

    RECT SearchRowRect() { const LONG t = TitleLineY() + 7; return RECT{ kPad, t, kPanelW - kPad, t + kSearchH }; }
    RECT HashRect() { const RECT s = SearchRowRect(); return RECT{ s.right - kHashW, s.top, s.right, s.bottom }; }
    RECT AtRect() { const RECT h = HashRect(); return RECT{ h.left - 4 - kAtW, h.top, h.left - 4, h.bottom }; }
    RECT SearchRect() { const RECT s = SearchRowRect(); const RECT a = AtRect(); return RECT{ s.left, s.top, a.left - 6, s.bottom }; }

    RECT FilterRowRect() { const LONG t = SearchRowRect().bottom + 6; return RECT{ kPad, t, kPanelW - kPad, t + kFilterH }; }
    RECT SortRect() { const RECT f = FilterRowRect(); return RECT{ f.right - kSortW, f.top, f.right, f.bottom }; }

    RECT ColumnRect() { const LONG t = FilterRowRect().bottom + 8; return RECT{ kPad, t, kPanelW - kPad, t + kColH }; }
    RECT ListRect() {
        const LONG top = ColumnRect().bottom + 2;
        return RECT{ kPad, top, kPanelW - kPad, top + (LONG)kRowH * kListRows };
    }
    RECT DetailRect() {
        const LONG top = ListRect().bottom + kGap;
        return RECT{ kPad, top, kPanelW - kPad, top + kDetailH };
    }
    const int kPanelH = (int)DetailRect().bottom + kPad;

}

HotkeyPanel::RowRects HotkeyPanel::RowLayout(int i) const
{
    const RECT row = m_list.RowRect(i);
    RowRects r{};
    LONG x = row.left;
    r.name  = RECT{ x, row.top, x + kNameW, row.bottom };              x += kNameW + kGap;
    r.run   = RECT{ x, row.top + 3, x + kRunW, row.bottom - 3 };       x += kRunW + kGap;
    r.key   = RECT{ x, row.top + 3, x + kKeyW, row.bottom - 3 };       x += kKeyW + kGap;
    r.clear = RECT{ x, row.top + 3, x + kMiniW, row.bottom - 3 };      x += kMiniW + kGap;
    r.reset = RECT{ x, row.top + 3, x + kMiniW, row.bottom - 3 };
    return r;
}

// はみ出していて下にまだ行がある時は、一覧の下端に「▼」の帯が重なる。
// 帯の下に隠れたボタンは押せないようにする（見えない物を押させない）。
LONG HotkeyPanel::ListHotBottom() const
{
    return UiListHotBottom(m_list);
}

void HotkeyPanel::ApplyRowRects()
{
    const auto& entries = m_hotkeys->Entries();
    const LONG hotBottom = ListHotBottom();
    for (size_t i = 0; i < m_view.size(); ++i) {
        const RECT none{ 0, 0, 0, 0 };
        if (m_view[i].isHeader || !m_list.RowVisible((int)i)) {
            // 見出し・見えていない行にボタンは無い。矩形を潰して当たらないようにする。
            m_btnRun[i].rect = m_btnKey[i].rect = m_btnClear[i].rect = m_btnReset[i].rect = none;
            continue;
        }
        const RowRects r = RowLayout((int)i);
        if (r.key.bottom > hotBottom) {   // 帯の下に隠れた行は押せない
            m_btnRun[i].rect = m_btnKey[i].rect = m_btnClear[i].rect = m_btnReset[i].rect = none;
            continue;
        }
        const Row& row = m_rows[(size_t)m_view[i].row];
        const bool assigned = row.entryIndex >= 0 && row.entryIndex < (int)entries.size()
            && entries[(size_t)row.entryIndex].combo.IsAssigned();
        const bool isDefault = row.entryIndex >= 0 && row.entryIndex < (int)entries.size()
            && entries[(size_t)row.entryIndex].combo == entries[(size_t)row.entryIndex].defaultCombo;
        m_btnRun[i].rect   = r.run;
        m_btnKey[i].rect   = r.key;
        m_btnClear[i].rect = assigned ? r.clear : none;     // キーが無ければ Clear は押せない
        m_btnReset[i].rect = isDefault ? none : r.reset;    // 既定のままなら Default は出さない（設定と同じ）
    }
}

void HotkeyPanel::Create(SurfaceManager& surfaces, HotkeyManager& hotkeys,
    InputState& input, const int& cursorX, const int& cursorY,
    const int& wheelNotches, const std::wstring& configDir)
{
    m_style    = HostUiStyle();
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
    m_btnReload.rect = ReloadRect();
    m_btnClose.rect  = CloseRect();
    m_btnAt.rect     = AtRect();
    m_btnHash.rect   = HashRect();
    m_btnSort.rect   = SortRect();
    m_search.rect    = SearchRect();
    m_search.maxChars = 48;

    RefreshRows();

    // ランチャーと重ならないよう、少し右下に置く
    m_surfaceId = m_surfaces->CreateHostDraw(
        Placement{ Anchor::TopLeft, 80, 80, kPanelW, kPanelH },
        [this](const DrawContext* dc) { Draw(dc); },
        [this](const HitTestContext* hc) { return HitTest(hc); });
}

void HotkeyPanel::SetVisible(bool v)
{
    // 保存せずに閉じたら、保存してある状態に戻す（×・ホットキー・ランチャーのどれでも同じ）
    if (!v && m_visible && m_unsaved) DiscardAll();
    if (!v && m_search.focused) {
        // 打っている途中で閉じたら確定して、文字入力を返す
        m_search.Commit();
        if (m_text) m_text->End(MEMESTICKER_HOST_PLUGINID);
        m_searchInput.active = false;
    }
    m_visible = v;
    if (!v) m_capturing = false;   // 閉じたら待機は取りやめ
    if (v) m_viewStale = true;     // 閉じている間に割り当てが戻った（保存しないで閉じた）かもしれない
    m_surfaces->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID); // 出す時は最前面へ。奥に隠れていると、キーが効いても操作できないため。
    m_dirty = true;
}

std::string HotkeyPanel::OwnerName(int owner) const
{
    if (owner == MEMESTICKER_HOST_PLUGINID) return "基盤";
    std::string disp, name;
    if (m_ownerLookup && m_ownerLookup(owner, disp, name) && !disp.empty()) return disp;
    char tmp[32];
    sprintf_s(tmp, "Plugin %d", owner);   // アンロード直後など、名前が取れない瞬間でも一覧を壊さない
    return tmp;
}

// 全部の行を組み直す。
//
// 並べる順は発火の順とは別に決める。発火は「基盤が先、あとは読込順」で
// 説明できる規則である必要があるが、設定画面で欲しいのは探しやすさなので、
// 基盤を先頭に固定した上でプラグインは表示名の A-Z 順に並べる
// （読込順はランチャーの一覧で確認できる）。持ち主の中は申告順（作者が並べた順）。
bool HotkeyPanel::OpenAt(int owner, const std::string& id)
{
    bool found = false;
    for (const HotkeyEntry& e : m_hotkeys->Entries())
        if (e.owner == owner && e.id == id) { found = true; break; }
    if (!found) return false;

    if (!m_visible) SetVisible(true);
    else m_surfaces->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID);
    m_search.text.clear();
    m_search.caret = 0;
    m_filter = kAll;
    // 待機を先に立てる（キーが付いた時だけ並べる行も、待っている間は一覧に出るように）
    m_capturing = true;
    m_captureOwner = owner;
    m_captureId = id;
    RefreshRows();
    m_viewStale = false;
    for (size_t r = 0; r < m_rows.size(); ++r)
        if (m_rows[r].owner == owner && m_rows[r].id == id) m_selected = (int)r;
    for (size_t v = 0; v < m_view.size(); ++v) {
        if (m_view[v].isHeader || m_view[v].row != m_selected) continue;
        m_list.scroll = (int)v - 2;   // 上に2行の余裕（持ち主の見出しも見えるように）
        if (m_list.scroll > m_list.MaxScroll()) m_list.scroll = m_list.MaxScroll();
        if (m_list.scroll < 0) m_list.scroll = 0;
        break;
    }
    m_dirty = true;
    return true;
}

void HotkeyPanel::RefreshRows()
{
    const int selOwner = (m_selected >= 0 && m_selected < (int)m_rows.size()) ? m_rows[(size_t)m_selected].owner : -1;
    const std::string selId = (m_selected >= 0 && m_selected < (int)m_rows.size()) ? m_rows[(size_t)m_selected].id : std::string();

    m_rows.clear();
    const auto& entries = m_hotkeys->Entries();
    m_knownEntryCount = entries.size();

    struct Owner { int id; std::string disp; };
    std::vector<Owner> owners;
    for (const HotkeyEntry& e : entries) {
        bool known = false;
        for (const Owner& o : owners) if (o.id == e.owner) { known = true; break; }
        if (!known) owners.push_back(Owner{ e.owner, OwnerName(e.owner) });
    }
    std::sort(owners.begin(), owners.end(), [](const Owner& a, const Owner& b) {
        if (a.id == MEMESTICKER_HOST_PLUGINID) return b.id != MEMESTICKER_HOST_PLUGINID;
        if (b.id == MEMESTICKER_HOST_PLUGINID) return false;
        const int c = _stricmp(a.disp.c_str(), b.disp.c_str());
        if (c != 0) return c < 0;
        return a.id < b.id;          // 同名なら読込順で安定させる
        });

    m_selected = -1;
    for (const Owner& o : owners) {
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].owner != o.id) continue;
            Row r;
            r.owner = entries[i].owner;
            r.id = entries[i].id;
            r.name = entries[i].name;
            r.ownerName = o.disp;
            r.entryIndex = (int)i;
            // 選んでいた行は、組み直しても同じ機能を指す
            if (r.owner == selOwner && r.id == selId) m_selected = (int)m_rows.size();
            m_rows.push_back(r);
        }
    }
    RebuildView();
}

// 検索・表示・並びから、一覧に出す行を組み直す。
//   持ち主ごと … 持ち主の変わり目に見出し（件数付き）を挟む。表示が「重なり」の時は、
//               見出しの中で「効かない」→「専有」→「重なり」の順に並べる（直す必要がある物を先に）
//   名前順     … 見出しを挟まずに、機能の名前の順（同じ名前なら持ち主の順）
void HotkeyPanel::RebuildView()
{
    m_appliedQuery = m_search.text;
    const UiQuery q = UiQuery::Parse(m_appliedQuery.c_str());
    const auto& entries = m_hotkeys->Entries();

    auto conflictRank = [&](const Row& r) {
        const auto cf = m_hotkeys->Conflict(r.owner, r.id);
        if (cf.blocked) return 0;
        if (cf.blocking) return 1;
        if (cf.shared) return 2;
        return 3;
    };
    auto pass = [&](const Row& r) {
        if (r.entryIndex < 0 || r.entryIndex >= (int)entries.size()) return false;
        const HotkeyEntry& e = entries[(size_t)r.entryIndex];
        const bool assigned = e.combo.IsAssigned();
        // キーが付いた時だけ並べる物（キーを待っている間は、その行だけ出す）
        if (e.hideUnassigned && !assigned
            && !(m_capturing && r.owner == m_captureOwner && r.id == m_captureId)) return false;
        if (m_filter == kAssigned && !assigned) return false;
        if (m_filter == kUnassigned && assigned) return false;
        if (m_filter == kConflict && conflictRank(r) == 3) return false;
        const std::string key = assigned ? HotkeyDisplayString(e.combo) : std::string();
        return q.Match(r.name.c_str(), r.ownerName.c_str(), key.c_str());
    };

    std::vector<int> hits;
    for (int i = 0; i < (int)m_rows.size(); ++i) if (pass(m_rows[(size_t)i])) hits.push_back(i);

    m_view.clear();
    if (m_sort == kByName) {
        std::stable_sort(hits.begin(), hits.end(), [&](int a, int b) {
            return _stricmp(m_rows[(size_t)a].name.c_str(), m_rows[(size_t)b].name.c_str()) < 0;
            });
        for (int i : hits) { ViewRow v; v.row = i; m_view.push_back(v); }
    }
    else {
        if (m_filter == kConflict) {
            std::stable_sort(hits.begin(), hits.end(), [&](int a, int b) {
                const Row& ra = m_rows[(size_t)a];
                const Row& rb = m_rows[(size_t)b];
                if (ra.owner != rb.owner) return a < b;   // 持ち主の並びは変えない
                return conflictRank(ra) < conflictRank(rb);
                });
        }
        for (size_t k = 0; k < hits.size(); ) {
            const int owner = m_rows[(size_t)hits[k]].owner;
            size_t end = k;
            while (end < hits.size() && m_rows[(size_t)hits[end]].owner == owner) ++end;
            ViewRow h;
            h.isHeader = true;
            h.title = m_rows[(size_t)hits[k]].ownerName;
            h.count = (int)(end - k);
            m_view.push_back(h);
            for (; k < end; ++k) { ViewRow v; v.row = hits[k]; m_view.push_back(v); }
        }
    }

    m_list.count = (int)m_view.size();
    m_btnRun.assign(m_view.size(), UiButton{});
    m_btnKey.assign(m_view.size(), UiButton{});
    m_btnClear.assign(m_view.size(), UiButton{});
    m_btnReset.assign(m_view.size(), UiButton{});
    m_list.ScrollBy(0);
    ApplyRowRects();
    m_dirty = true;
}

// 検索の欄に記号を足す。欄に入り、末尾に（前が空白でなければ空白を挟んで）足す。
// 記号を覚えていなくても、ボタンから書き方が分かるように。
void HotkeyPanel::InsertSymbol(const char* sym)
{
    if (!m_search.focused) m_search.Focus();
    m_search.caret = m_search.text.size();
    m_search.anchor = UiTextField::kNoAnchor;
    if (!m_search.text.empty() && m_search.text.back() != ' ') m_search.InsertText(" ");
    m_search.InsertText(sym);
    m_dirty = true;
}

// 検索の欄の文字入力。基盤の文字入力を、基盤の持ち主として使う
bool HotkeyPanel::PumpText()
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
        m_viewStale = true;   // キーが付いた時だけ並べる行は、取りやめたら一覧から外れる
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
    m_viewStale = true;   // 表示の切替（割り当て済み・なし・重なり）に効くので組み直す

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

    bool changed = PumpText();
    if (m_viewStale) { m_viewStale = false; RebuildView(); changed = true; }

    Placement pl{};
    if (!m_surfaces->GetPlacement(m_surfaceId, pl)) return changed;
    const RECT abs = resolveToAbsolute(pl, m_surfaces->MonitorRect());
    const int mx = *m_cursorX - abs.left;
    const int my = *m_cursorY - abs.top;

    // 重なり順を尊重する。最前面が自分でなければ操作を受けない。
    if (m_surfaces->TopmostIdAt(*m_cursorX, *m_cursorY) != m_surfaceId) {
        auto clear = [&](UiButton& b) {
            if (b.hovered || b.pressed) changed = true;
            b.hovered = false; b.pressed = false;
            };
        for (auto& b : m_btnRun)   clear(b);
        for (auto& b : m_btnKey)   clear(b);
        for (auto& b : m_btnClear) clear(b);
        for (auto& b : m_btnReset) clear(b);
        for (auto& b : m_btnFilter) clear(b);
        clear(m_btnSave); clear(m_btnReload); clear(m_btnClose); clear(m_btnAt); clear(m_btnHash); clear(m_btnSort);
        if (m_list.hoveredRow != -1) { m_list.hoveredRow = -1; changed = true; }
        if (m_search.hovered) { m_search.hovered = false; changed = true; }
        if (m_dirty) { m_dirty = false; return true; }
        return changed;
    }

    const bool down     = m_input->IsDown(VK_LBUTTON);
    const bool pressed  = m_input->IsPressed(VK_LBUTTON);
    const bool released = m_input->IsReleased(VK_LBUTTON);

    // ホイールでスクロール
    if (*m_wheel != 0 && UiHit(m_list.rect, mx, my)) {
        const int before = m_list.scroll;
        m_list.ScrollBy(-*m_wheel);
        if (m_list.scroll != before) changed = true;
    }

    // 普通のボタン（押したら true）
    auto button = [&](UiButton& b) {
        const bool before = b.hovered;
        const bool fired = b.Update(mx, my, down, pressed, released);
        if (b.hovered != before) changed = true;
        return fired;
    };

    // ×：閉じる。未保存の変更は SetVisible が捨てる
    if (button(m_btnClose)) { SetVisible(false); return true; }
    // 保存：変更を config へ書き出す（全部既定に戻っていればファイルを消す）
    if (button(m_btnSave)) { SaveAll(); return true; }
    // 読み直す：hotkey.json と、保存してある変更を当て直す（DLLが足したキーも一覧に出し直す）。
    // 保存していない変更は消える（保存した状態に戻る）
    if (button(m_btnReload)) {
        if (m_onReload) m_onReload();
        m_unsaved = false;
        RefreshRows();
        return true;
    }

    // 検索の欄と、記号を足すボタン
    if (m_search.Update(mx, my, down, pressed, released)) changed = true;
    if (button(m_btnAt))   { InsertSymbol("@"); return true; }
    if (button(m_btnHash)) { InsertSymbol("#"); return true; }

    // 表示・並びの切替
    for (int f = 0; f < kFilterCount; ++f) {
        if (button(m_btnFilter[f]) && m_filter != f) { m_filter = f; RebuildView(); return true; }
    }
    if (button(m_btnSort)) { m_sort = (m_sort == kByOwner) ? kByName : kByOwner; RebuildView(); return true; }

    const int prevHover = m_list.hoveredRow;
    m_list.hoveredRow = m_list.RowAt(mx, my);
    if (m_list.hoveredRow >= 0 && my >= ListHotBottom()) m_list.hoveredRow = -1;   // 帯の上は行ではない
    if (m_list.hoveredRow != prevHover) changed = true;

    ApplyRowRects();
    for (size_t i = 0; i < m_view.size(); ++i) {
        if (!m_list.RowVisible((int)i) || m_view[i].isHeader) continue;   // 見出しは押せない
        const Row& row = m_rows[(size_t)m_view[i].row];

        // 実行：ホットキーを押したのと同じ（キーを割り当てていなくても呼べる）
        if (button(m_btnRun[i])) {
            if (m_onRun) m_onRun(row.owner, row.id);
            return true;
        }
        // 割り当ての欄を押すと待機に入る
        if (button(m_btnKey[i])) {
            m_capturing = true;
            m_captureOwner = row.owner;
            m_captureId = row.id;
            m_selected = m_view[i].row;   // 待っている行の詳細を出す
            return true;
        }
        // 割り当てを消す（既定は残るので、いつでも戻せる）
        if (button(m_btnClear[i])) {
            m_hotkeys->SetCombo(row.owner, row.id, HotkeyCombo{});
            m_unsaved = true;
            RebuildView();   // 「割り当て済み」で見ていれば一覧から外れる
            return true;
        }
        // 既定に戻す
        if (button(m_btnReset[i])) {
            m_hotkeys->ResetCombo(row.owner, row.id);
            m_unsaved = true;
            RebuildView();
            return true;
        }
    }

    // ボタン以外の場所を押したら、その行を詳細欄に出す（同じ行をもう一度押すと外す）。
    // ホバーとは別に残すので、カーソルを動かしても表示が消えたり切り替わったりしない。
    if (pressed && m_list.hoveredRow >= 0 && m_list.hoveredRow < (int)m_view.size()
        && !m_view[(size_t)m_list.hoveredRow].isHeader) {
        const RowRects rr = RowLayout(m_list.hoveredRow);
        const bool onButton = UiHit(rr.run, mx, my) || UiHit(rr.key, mx, my)
                           || UiHit(rr.clear, mx, my) || UiHit(rr.reset, mx, my);
        if (!onButton) {
            const int r = m_view[(size_t)m_list.hoveredRow].row;
            m_selected = (m_selected == r) ? -1 : r;
            changed = true;
        }
    }

    if (m_dirty) { changed = true; m_dirty = false; }
    return changed;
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

// 検索の書き方（欄に触れている間、詳細欄に出す）。知らなくても名前で探せるので、記号の一覧を軽く
void HotkeyPanel::DrawSearchHelp(const DrawContext* dc, const RECT& box)
{
    const int lh = m_lineHeight;
    int y = (int)box.top + 6;
    const int x = (int)box.left + 10;
    struct Item { const char* sym; const char* what; };
    // 列をそろえる（記号の列と意味の列）
    const int colW = 200, symW = 64;
    auto row = [&](const Item* items, int n) {
        for (int i = 0; i < n; ++i) {
            UiDrawTextColored(dc, items[i].sym, x + i * colW, y, m_style.accent);
            UiDrawTextColored(dc, items[i].what, x + i * colW + symW, y, UiColor{ 1, 1, 1, 1 });
        }
        y += lh + 2;
    };
    const Item kinds[] = { { "abc", "名前" }, { "@abc", "プラグイン" }, { "#abc", "キー" } };
    const Item ops[] = { { "空白", "and" }, { "|", "or" }, { "-abc", "not" } };
    row(kinds, 3);
    row(ops, 3);
    UiDrawTextColored(dc, "@data #f　　端末 | お店", x, y, m_style.dim);
}

// 詳細欄：省略しない名前と持ち主、性質の札、説明、重なりの状態と直し方
void HotkeyPanel::DrawDetail(const DrawContext* dc, const RECT& box)
{
    const auto& entries = m_hotkeys->Entries();
    if (m_selected < 0 || m_selected >= (int)m_rows.size()) {
        UiDrawTextColored(dc, "行の名前を押すと、ここに詳しく出ます", (int)box.left + 10, (int)box.top + 8, m_style.dim);
        return;
    }
    const Row& row = m_rows[(size_t)m_selected];
    if (row.entryIndex < 0 || row.entryIndex >= (int)entries.size()) return;
    const HotkeyEntry& e = entries[(size_t)row.entryIndex];
    const int lh = m_lineHeight;
    const int x0 = (int)box.left + 10;
    int y = (int)box.top + 6;

    // 1行目：省略しない名前と持ち主
    UiDrawTextColored(dc, row.name.c_str(), x0, y, e.debug ? kDebugColor : UiColor{ 1, 1, 1, 1 });
    const int nw = dc->TextWidth ? dc->TextWidth(dc->impl, row.name.c_str()) : 0;
    UiDrawTextColored(dc, row.ownerName.c_str(), x0 + nw + 12, y, m_style.dim);
    y += lh + 4;

    // 2行目：性質の札（hotkey.json の申告から自動で決まる）
    {
        struct Chip { const char* text; UiColor color; };
        std::vector<Chip> chips;
        if (e.debug) chips.push_back(Chip{ "開発用（開発者モードの時だけ）", kDebugColor });
        // 普通（動いている時だけ効く・重ねても両方動く）は札にしない。普通と違う所だけ見せる
        if (e.exclusive) chips.push_back(Chip{ "専有（同じキーの他は動かない）", m_style.warn });
        if (e.whileStopped && row.owner != MEMESTICKER_HOST_PLUGINID) chips.push_back(Chip{ "停止中も効く", m_style.accent });
        if (e.deliverOnStart) chips.push_back(Chip{ "押すと起動して開く", m_style.accent });
        int x = x0;
        if (chips.empty()) y -= lh + 8;   // 札が無ければ行を詰める
        for (const Chip& c : chips) {
            const int w = (dc->TextWidth ? dc->TextWidth(dc->impl, c.text) : 100) + 14;
            if (x > x0 && x + w > (int)box.right - 8) { x = x0; y += lh + 6; }   // 入らなければ次の行へ
            const RECT r{ x, y, x + w, y + lh + 2 };
            dc->FillRect(dc->impl, r, c.color.r, c.color.g, c.color.b, 0.16f);
            UiDrawFrame(dc, r, UiColor{ c.color.r, c.color.g, c.color.b, 0.6f });
            UiDrawTextColored(dc, c.text, x + 7, y + 1, c.color);
            x += w + 6;
        }
        y += lh + 8;
    }

    // 説明（hotkey.json の desc。無ければ出さない）。2行まで
    if (!e.desc.empty()) {
        // 読ませる文の大きさで（本文より小さく、文の量を入れる）
        UiFont(dc, m_style.fontText);
        const int dlh = dc->TextHeight ? dc->TextHeight(dc->impl) : lh;
        const int maxW = (int)(box.right - box.left) - 20;
        const auto lines = UiWrapText(dc, e.desc.c_str(), maxW, 2);
        for (const auto& l : lines) { dc->DrawText(dc->impl, l.c_str(), x0, y); y += dlh; }
        UiFont(dc, 0);
        y += 4;
    }

    // 重なりの状態と直し方（重なっていない時・キーが無い時は出さない。一覧を見れば分かる）
    if (!e.combo.IsAssigned()) return;
    const auto cf = m_hotkeys->Conflict(row.owner, row.id);
    const std::string key = HotkeyDisplayString(e.combo);
    // 同じキーを持つ相手（「名前」（持ち主）を並べる）
    std::string others;
    for (const HotkeyEntry& o : entries) {
        if (o.owner == row.owner && o.id == row.id) continue;
        if (!o.combo.IsAssigned() || !(o.combo == e.combo)) continue;
        if (!others.empty()) others += "・";
        others += "「" + o.name + "」（" + OwnerName(o.owner) + "）";
    }
    char buf[512];
    if (cf.blocked) {
        sprintf_s(buf, "%s は「%s」が専有で先に受けるので、これは動きません。", key.c_str(), cf.blockedBy.c_str());
        UiDrawTextColored(dc, buf, x0, y, m_style.danger); y += lh;
        dc->DrawText(dc->impl, "別のキーにするか、相手のキーを変えてください。", x0, y);
    }
    else if (cf.blocking) {
        sprintf_s(buf, "%s は %s にも割り当てられていますが、", key.c_str(), others.c_str());
        UiDrawTextColored(dc, buf, x0, y, m_style.warn); y += lh;
        dc->DrawText(dc->impl, "こちらが専有なので、相手は動きません。", x0, y);
    }
    else if (cf.shared) {
        sprintf_s(buf, "%s は %s とも重なっています。", key.c_str(), others.c_str());
        UiDrawTextColored(dc, buf, x0, y, m_style.warn); y += lh;
        dc->DrawText(dc->impl, "押すと両方が動きます（わざと重ねてもかまいません）。", x0, y);
    }

}

void HotkeyPanel::Draw(const DrawContext* dc)
{
    if (!m_visible) return;

    const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
    m_lineHeight = lh;
    ApplyRowRects();

    const RECT full{ 0, 0, dc->width, dc->height };
    UiDrawPanel(dc, full, m_style);
    char buf[192];

    // 1段目：画面の名前・保存・×。キー待ちの間は、何をすればよいかを名前の横に出す
    const int titleW = UiDrawTitle(dc, TitleRect(), "キー設定", m_style);
    {
        const int tw = titleW;
        const RECT t = TitleRect();
        const int x = (int)t.left + 2 + tw + 16;
        // キー待ちの間だけ、何をすればよいかを出す（それ以外は「保存 *」で足りる）
        if (m_capturing)
            UiDrawTextColored(dc, "キーを押す（Esc で取りやめ）", x, UiTextTop(dc, t), m_style.accent);
    }
    if (m_unsaved) {
        // 保存していない変更がある時は、保存を目立たせる
        const UiColor& c = m_btnSave.pressed ? m_style.itemActive : (m_btnSave.hovered ? m_style.itemHover : m_style.selected);
        dc->FillRect(dc->impl, m_btnSave.rect, c.r, c.g, c.b, c.a);
        UiDrawTextCentered(dc, m_btnSave.rect, "Save *");
    }
    else UiDrawButton(dc, m_btnSave, "Save", m_style);
    UiDrawButton(dc, m_btnReload, "Reload", m_style);
    UiDrawButton(dc, m_btnClose, "×", m_style);
    dc->FillRect(dc->impl, RECT{ kPad, TitleLineY(), kPanelW - kPad, TitleLineY() + 1 },
        m_style.dim.r, m_style.dim.g, m_style.dim.b, 0.3f);

    // 2段目：検索の欄と、記号を足すボタン
    UiDrawTextFieldHint(dc, m_search, "機能・プラグインの名前で探す", m_style);
    UiDrawButton(dc, m_btnAt, "@ プラグイン", m_style);
    UiDrawButton(dc, m_btnHash, "# キー", m_style);

    // 3段目：表示の切替（今の物を選択色で）と並びの切替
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
        UiDrawButton(dc, m_btnSort, m_sort == kByOwner ? "並び：持ち主ごと ⇅" : "並び：名前順 ⇅", m_style);
    }

    // 列の見出し
    {
        const RECT col = ColumnRect();
        const RowRects r = RowLayout(0);
        UiDrawSmall(dc, col, (int)r.name.left + 4, "機能", m_style.dim, m_style);
        UiDrawSmall(dc, col, (int)r.key.left + 4, "キー", m_style.dim, m_style);
        sprintf_s(buf, "%d", (int)std::count_if(m_view.begin(), m_view.end(), [](const ViewRow& v) { return !v.isHeader; }));
        UiDrawSmall(dc, col, (int)col.right - UiSmallWidth(dc, buf, m_style), buf, m_style.faint, m_style);
    }

    const auto& entries = m_hotkeys->Entries();
    dc->FillRect(dc->impl, m_list.rect, m_style.item.r, m_style.item.g, m_style.item.b, 0.25f);

    for (int i = 0; i < (int)m_view.size(); ++i) {
        if (!m_list.RowVisible(i)) continue;
        RECT rowRc = m_list.RowRect(i);
        rowRc.right -= kScrollW + 1;   // スクロールバーに掛けない

        // 見出し：持ち主の区切り。左に色の帯、右に件数。押せる物は何も描かない
        if (m_view[(size_t)i].isHeader) {
            dc->FillRect(dc->impl, rowRc, m_style.item.r, m_style.item.g, m_style.item.b, 0.7f);
            dc->FillRect(dc->impl, RECT{ rowRc.left, rowRc.top, rowRc.left + 4, rowRc.bottom },
                m_style.accent.r, m_style.accent.g, m_style.accent.b, m_style.accent.a);
            UiDrawTextClipped(dc, rowRc, m_view[(size_t)i].title.c_str(), 12);
            sprintf_s(buf, "%d", m_view[(size_t)i].count);
            const int tw = dc->TextWidth ? dc->TextWidth(dc->impl, buf) : 40;
            UiDrawTextColored(dc, buf, (int)rowRc.right - 8 - tw, UiTextTop(dc, rowRc), m_style.dim);
            continue;
        }

        const Row& row = m_rows[(size_t)m_view[(size_t)i].row];
        const RowRects r = RowLayout(i);
        const int ei = row.entryIndex;
        if (ei < 0 || ei >= (int)entries.size()) continue;
        const HotkeyEntry& e = entries[(size_t)ei];

        // 選んだ行は残して光らせる。ホバーとは別なので、2箇所光ることがある。
        if (m_view[(size_t)i].row == m_selected)
            dc->FillRect(dc->impl, rowRc, m_style.itemActive.r, m_style.itemActive.g, m_style.itemActive.b, m_style.itemActive.a);
        else if (i == m_list.hoveredRow)
            dc->FillRect(dc->impl, rowRc, m_style.itemHover.r, m_style.itemHover.g, m_style.itemHover.b, m_style.itemHover.a);

        // 機能名（見切る。開発用は色で分かるように）。名前順の時は持ち主を右に薄く添える
        {
            const RECT nr{ r.name.left, r.name.top, r.name.right, r.name.bottom };
            std::string label = UiEllipsize(dc, row.name.c_str(), (int)(nr.right - nr.left) - 8);
            if (m_sort == kByName) {
                const std::string own = UiEllipsize(dc, row.ownerName.c_str(), 90);
                const int ow = dc->TextWidth ? dc->TextWidth(dc->impl, own.c_str()) : 60;
                label = UiEllipsize(dc, row.name.c_str(), (int)(nr.right - nr.left) - 8 - ow - 8);
                UiDrawTextColored(dc, own.c_str(), (int)nr.right - 4 - ow, UiTextTop(dc, nr), m_style.dim);
            }
            UiDrawTextColored(dc, label.c_str(), (int)nr.left + 4, UiTextTop(dc, nr),
                e.debug ? kDebugColor : UiColor{ 1, 1, 1, 1 });
        }

        // 押せない（帯の下に隠れた）行のボタンも、見た目は同じ所に描く
        auto drawAt = [&](const UiButton& b, const RECT& at, const char* label) {
            UiButton shown = b;
            shown.rect = at;
            UiDrawButton(dc, shown, label, m_style);
        };
        drawAt(m_btnRun[i], r.run, "実行");

        // 今の割り当て。待機中の行はそれと分かるようにする。
        // 表示は今のキーボード配列に合わせた文字にする（設定には物理キー名で持つ）。
        const bool waiting = m_capturing && m_captureOwner == row.owner && m_captureId == row.id;
        const UiButton& kb = m_btnKey[i];
        {
            const UiColor& c = (kb.pressed || waiting) ? m_style.itemActive : (kb.hovered ? m_style.itemHover : m_style.item);
            dc->FillRect(dc->impl, r.key, c.r, c.g, c.b, c.a);
        }
        const auto cf = m_hotkeys->Conflict(row.owner, row.id);
        const char* tag = nullptr;
        UiColor tagColor = m_style.warn;
        if (!waiting && e.combo.IsAssigned()) {
            if (cf.blocked)       { tag = "効かない"; tagColor = m_style.danger; }
            else if (cf.blocking) { tag = "専有"; }
            else if (cf.shared)   { tag = "重なり"; }
        }
        if (waiting) UiDrawTextCentered(dc, r.key, "...");
        else if (!e.combo.IsAssigned()) {
            const int tw = dc->TextWidth ? dc->TextWidth(dc->impl, "なし") : 30;
            // 選んでいる・カーソルが乗っている行の上では、弱い文字が背景に沈むので本文の濃さで
            const bool lit = m_view[(size_t)i].row == m_selected || i == m_list.hoveredRow;
            UiDrawTextColored(dc, "なし", (int)(r.key.left + r.key.right) / 2 - tw / 2, UiTextTop(dc, r.key),
                lit ? UiColor{ 1, 1, 1, 1 } : m_style.faint);
        }
        else if (tag) {
            // 重なっている時は、キーを左に寄せて右に札。枠も同じ色で囲む。入らなければキーを見切る
            const int tw = dc->TextWidth ? dc->TextWidth(dc->impl, tag) : 40;
            const RECT t{ r.key.right - tw - 12, r.key.top + 3, r.key.right - 3, r.key.bottom - 3 };
            const std::string label = UiEllipsize(dc, HotkeyDisplayString(e.combo).c_str(), (int)(t.left - r.key.left) - 12);
            UiDrawTextColored(dc, label.c_str(), (int)r.key.left + 8, UiTextTop(dc, r.key),
                cf.blocked ? UiColor{ 1, 1, 1, 0.55f } : UiColor{ 1, 1, 1, 1 });
            UiDrawFrame(dc, r.key, tagColor);
            dc->FillRect(dc->impl, t, tagColor.r, tagColor.g, tagColor.b, 0.22f);
            UiDrawTextColored(dc, tag, (int)t.left + 5, UiTextTop(dc, t), tagColor);
        }
        else UiDrawTextCentered(dc, r.key, HotkeyDisplayString(e.combo).c_str());

        // Clear（キーが無ければ押せないので薄く）・Default
        if (e.combo.IsAssigned()) drawAt(m_btnClear[i], r.clear, "Clear");
        else {
            dc->FillRect(dc->impl, r.clear, m_style.item.r, m_style.item.g, m_style.item.b, m_style.item.a * 0.4f);
            const int tw = dc->TextWidth ? dc->TextWidth(dc->impl, "Clear") : 30;
            UiDrawTextColored(dc, "Clear", (int)(r.clear.left + r.clear.right) / 2 - tw / 2, UiTextTop(dc, r.clear),
                UiColor{ 1, 1, 1, 0.3f });
        }
        if (!(e.combo == e.defaultCombo)) drawAt(m_btnReset[i], r.reset, "Default");
    }
    if (m_view.empty()) {
        const char* msg = m_search.text.empty() ? "この表示に当てはまる機能はありません" : "見つかりません（「全部」にすると広く探せます）";
        UiDrawTextColored(dc, msg, (int)m_list.rect.left + 10, UiTextTop(dc, m_list.RowRect(0)), m_style.dim);
    }

    // 一覧のスクロール：はみ出している時だけ、つまみと目立つ枠と「▼」
    UiDrawScrollbar(dc, RECT{ m_list.rect.left, m_list.rect.top + 1, m_list.rect.right - 1, m_list.rect.bottom - 1 },
        kScrollW, m_list.scroll, m_list.VisibleRows(), m_list.count, m_style);
    UiDrawScrollFrame(dc, m_list.rect, kScrollW + 1, m_list.scroll, m_list.VisibleRows(), m_list.count, m_style);

    // 詳細欄：検索の欄に触れている間は書き方、それ以外は選んだ行
    const RECT det = DetailRect();
    dc->FillRect(dc->impl, det, m_style.item.r, m_style.item.g, m_style.item.b, 0.25f);
    UiDrawFrame(dc, det, UiColor{ m_style.dim.r, m_style.dim.g, m_style.dim.b, 0.35f });
    if (m_search.focused || m_search.hovered || m_btnAt.hovered || m_btnHash.hovered) DrawSearchHelp(dc, det);
    else DrawDetail(dc, det);
}
