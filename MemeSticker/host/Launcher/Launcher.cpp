#include "Launcher.h"
#include "SurfaceManager.h"
#include "InputState.h"
#include "AssetManager.h"
#include "AudioManager.h"
#include "PlacementResolve.h"
#include <shellapi.h>
#include <cstdio>

#pragma comment(lib, "shell32.lib")

namespace {
    // 寸法は1箇所に集めて、描画と判定がずれないようにする。
    // 行の中は [表示] 名前 [起動] [終了] の固定幅。名前が長ければ見切る
    // （正式な名前は下の詳細欄で見せる）。
    const int kPad      = 12;
    const int kHeaderH  = 32;   // 上段（件数＋リロード）
    const int kRowH     = 34;   // 一覧の1行
    const int kListRows = 6;    // 見せる行数
    const int kGap      = 6;

    const int kStatusW = 26;    // 起動状態の印（ボタンではなく表示のみ）
    const int kVisW    = 34;    // 表示トグル
    const int kNameW   = 350;   // 名前（固定幅・見切る）
    const int kBtnW    = 68;    // 起動／終了
    const int kReloadW = 90;
    const int kOpenDirW = 90;   // plugins フォルダを開く

    // パネル幅は行の中身から決める（余りが出ないように）
    const int kPanelW = kPad + kStatusW + kGap + kVisW + kGap + kNameW + kGap
                      + kBtnW + kGap + kBtnW + kPad;

    // 状態を表す記号（画像を使わず文字で示す）
    const char* kMarkRunning = "\xE2\x96\xB6";   // ▶ 動作中
    const char* kMarkStopped = "\xE2\x96\xA0";   // ■ 停止中
    const char* kMarkShown   = "\xE2\x97\x8F";   // ● 表示中
    const char* kMarkHidden  = "\xE2\x97\x8B";   // ○ 非表示

    const int kDetailH = 86;    // 詳細欄
    const int kPanelH  = kPad + kHeaderH + kGap + kRowH * kListRows + kPad + kDetailH;

    RECT HeaderRect() { return RECT{ kPad, kPad, kPanelW - kPad, kPad + kHeaderH }; }
    RECT ReloadRect() {
        RECT h = HeaderRect();
        return RECT{ h.right - kReloadW, h.top, h.right, h.bottom };
    }
    RECT OpenDirRect() {
        RECT r = ReloadRect();
        return RECT{ r.left - kGap - kOpenDirW, r.top, r.left - kGap, r.bottom };
    }
    RECT ListRect() {
        LONG top = HeaderRect().bottom + kGap;
        return RECT{ kPad, top, kPanelW - kPad, top + (LONG)kRowH * kListRows };
    }
    LONG DetailTop() { return ListRect().bottom + kPad; }
}

// 1行を「表示トグル / 名前 / 起動 / 終了」に切り分ける。
// 描画も判定もこの関数を通すので、見た目と当たり判定がずれない。
Launcher::RowRects Launcher::RowLayout(int i) const
{
    const RECT row = m_list.RowRect(i);
    RowRects r{};
    LONG x = row.left;
    r.vis    = RECT{ x, row.top, x + kVisW, row.bottom };    x = r.vis.right + kGap;
    r.name   = RECT{ x, row.top, x + kNameW, row.bottom };   x = r.name.right + kGap;
    // 起動状態は Start/Stop の直前に置く（操作とその状態を隣り合わせにする）
    r.status = RECT{ x, row.top, x + kStatusW, row.bottom }; x = r.status.right + kGap;
    r.start  = RECT{ x, row.top, x + kBtnW, row.bottom };    x = r.start.right + kGap;
    r.stop   = RECT{ x, row.top, x + kBtnW, row.bottom };
    return r;
}

void Launcher::Create(SurfaceManager& surfaces, PluginManager& plugins,
    AssetManager& assets, AudioManager& audio,
    InputState& input, const int& cursorX, const int& cursorY,
    const std::wstring& pluginDir)
{
    m_surfaces = &surfaces;
    m_plugins  = &plugins;
    m_assets   = &assets;
    m_audio    = &audio;
    m_input    = &input;
    m_cursorX  = &cursorX;
    m_cursorY  = &cursorY;
    m_pluginDir = pluginDir;

    m_list.rect      = ListRect();
    m_list.rowHeight = kRowH;
    m_btnReload.rect = ReloadRect();
    m_btnOpenDir.rect = OpenDirRect();

    RefreshList();

    m_surfaceId = m_surfaces->CreateHostDraw(
        Placement{ Anchor::TopLeft, 20, 20, kPanelW, kPanelH },
        [this](const DrawContext* dc) { Draw(dc); },
        [this](const HitTestContext* hc) { return HitTest(hc); });
}

void Launcher::SetVisible(bool v)
{
    m_visible = v;
    m_dirty = true;
}

void Launcher::RefreshList()
{
    m_items = m_plugins->ListPlugins();
    m_list.count = (int)m_items.size();
    if (m_list.selected >= m_list.count) m_list.selected = -1;

    // 行ボタンを項目数に合わせて作り直し、矩形を割り当てる
    const size_t n = m_items.size();
    m_btnVis.assign(n, UiButton{});
    m_btnStart.assign(n, UiButton{});
    m_btnStop.assign(n, UiButton{});
    for (size_t i = 0; i < n; ++i) {
        RowRects r = RowLayout((int)i);
        m_btnVis[i].rect   = r.vis;
        m_btnStart[i].rect = r.start;
        m_btnStop[i].rect  = r.stop;
    }
    m_dirty = true;
}

int Launcher::HitTest(const HitTestContext* hc)
{
    return m_visible ? 1 : 0;
}

bool Launcher::Update()
{
    if (!m_visible) return false;

    // サーフェスの絶対位置を台帳から取り、カーソルをローカル座標へ直す
    Placement pl{};
    if (!m_surfaces->GetPlacement(m_surfaceId, pl)) return false;
    const RECT abs = resolveToAbsolute(pl, m_surfaces->MonitorRect());
    const int mx = *m_cursorX - abs.left;
    const int my = *m_cursorY - abs.top;

    const bool down     = m_input->IsDown(VK_LBUTTON);
    const bool pressed  = m_input->IsPressed(VK_LBUTTON);
    const bool released = m_input->IsReleased(VK_LBUTTON);

    bool changed = false;

    // 名前の欄を押したら選択（ボタンの上では選択を変えない）
    const int prevSel = m_list.selected;
    const int prevHover = m_list.hoveredRow;
    m_list.hoveredRow = m_list.RowAt(mx, my);
    if (pressed && m_list.hoveredRow >= 0) {
        RowRects r = RowLayout(m_list.hoveredRow);
        if (UiHit(r.name, mx, my)) m_list.selected = m_list.hoveredRow;
    }
    if (m_list.selected != prevSel || m_list.hoveredRow != prevHover) changed = true;

    // 行ごとのボタン
    for (size_t i = 0; i < m_items.size(); ++i) {
        const int id = m_items[i].pluginId;

        const bool hv = m_btnVis[i].hovered, hs = m_btnStart[i].hovered, hx = m_btnStop[i].hovered;

        if (m_btnVis[i].Update(mx, my, down, pressed, released)) {
            if (m_items[i].visible) m_plugins->HidePlugin(id);
            else                    m_plugins->ShowPlugin(id);
            RefreshList();
            return true;   // 一覧を作り直したので、このフレームはここで終える
        }
        if (m_btnStart[i].Update(mx, my, down, pressed, released)) {
            m_plugins->StartPlugin(id);
            RefreshList();
            return true;
        }
        if (m_btnStop[i].Update(mx, my, down, pressed, released)) {
            m_plugins->StopPlugin(id);
            RefreshList();
            return true;
        }
        if (m_btnVis[i].hovered != hv || m_btnStart[i].hovered != hs
            || m_btnStop[i].hovered != hx) changed = true;
    }

    // plugins フォルダを開く（DLLを入れる場所をすぐ出せるように）
    const bool prevOpenHover = m_btnOpenDir.hovered;
    if (m_btnOpenDir.Update(mx, my, down, pressed, released)) {
        // 無ければ作ってから開く（初回や、まだ何も入れていない時のため）
        CreateDirectoryW(m_pluginDir.c_str(), nullptr);
        ShellExecuteW(nullptr, L"open", m_pluginDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        changed = true;
    }
    if (m_btnOpenDir.hovered != prevOpenHover) changed = true;

    // リロード
    const bool prevReloadHover = m_btnReload.hovered;
    if (m_btnReload.Update(mx, my, down, pressed, released)) {
        m_plugins->Reload(m_pluginDir, *m_surfaces, *m_assets, *m_audio);
        RefreshList();
        return true;
    }
    if (m_btnReload.hovered != prevReloadHover) changed = true;

    if (m_dirty) { changed = true; m_dirty = false; }
    return changed;
}

void Launcher::Draw(const DrawContext* dc)
{
    if (!m_visible) return;

    const RECT full{ 0, 0, dc->width, dc->height };
    UiDrawPanel(dc, full, m_style);

    char buf[192];

    // 上段：左に件数、右にリロード
    sprintf_s(buf, "Plugins (%d)", (int)m_items.size());
    UiDrawTextIn(dc, HeaderRect(), buf, m_style.padX);
    UiDrawButton(dc, m_btnOpenDir, "Folder", m_style);
    UiDrawButton(dc, m_btnReload, "Reload", m_style);

    // 一覧：[表示] 名前 [起動] [終了]
    for (int i = 0; i < (int)m_items.size() && i < kListRows; ++i) {
        const auto& it = m_items[i];
        const RowRects r = RowLayout(i);

        // 行の背景（選択・ホバー）
        const RECT row = m_list.RowRect(i);
        if (i == m_list.selected)
            dc->FillRect(dc->impl, row, m_style.selected.r, m_style.selected.g,
                m_style.selected.b, m_style.selected.a);
        else if (i == m_list.hoveredRow)
            dc->FillRect(dc->impl, row, m_style.itemHover.r, m_style.itemHover.g,
                m_style.itemHover.b, m_style.itemHover.a);

        // 表示トグル（押せるので背景あり）
        UiDrawButton(dc, m_btnVis[i], it.visible ? kMarkShown : kMarkHidden, m_style);

        // 名前（固定幅。長ければ見切る＝正式な名前は詳細欄で見せる）
        UiDrawTextClipped(dc, r.name, it.displayName.c_str(), 4);

        // 起動状態の印。背景を塗らないことで「押せない表示」と分かるようにする
        UiDrawTextCentered(dc, r.status, it.running ? kMarkRunning : kMarkStopped);

        // 起動／終了。今の状態でできない方は押しても何も起きない
        UiDrawButton(dc, m_btnStart[i], "Start", m_style);
        UiDrawButton(dc, m_btnStop[i], "Stop", m_style);
    }

    // 詳細（選択中のもの）
    if (m_list.selected >= 0 && m_list.selected < (int)m_items.size()) {
        const auto& it = m_items[m_list.selected];
        const LONG y = DetailTop();
        const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;

        sprintf_s(buf, "%s  v%s", it.displayName.c_str(),
            it.version.empty() ? "-" : it.version.c_str());
        dc->DrawText(dc->impl, buf, kPad, (int)y);

        if (!it.author.empty()) {
            sprintf_s(buf, "by %s", it.author.c_str());
            dc->DrawText(dc->impl, buf, kPad, (int)y + lh);
        }
        if (!it.description.empty()) {
            const RECT box{ kPad, y + lh * 2, kPanelW - kPad, y + lh * 3 };
            UiDrawTextClipped(dc, box, it.description.c_str(), 0);
        }
    }
}
