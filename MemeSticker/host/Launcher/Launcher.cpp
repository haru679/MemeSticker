#include "Launcher.h"
#include "SurfaceManager.h"
#include "InputState.h"
#include "AssetManager.h"
#include "AudioManager.h"
#include "PlacementResolve.h"
#include <cstdio>

namespace {
    // パネルの寸法。数値を1箇所に集めて、描画と判定がずれないようにする。
    const int kPanelW   = 320;
    const int kPanelH   = 320;
    const int kPad      = 12;   // 内側の余白
    const int kTitleH   = 30;   // タイトル行
    const int kRowH     = 32;   // 一覧の1行（文字が収まる高さにする）
    const int kListRows = 5;    // 一覧に見せる行数
    const int kBtnH     = 30;   // ボタンの高さ
    const int kBtnW     = 130;

    RECT TitleRect()  { return RECT{ kPad, kPad, kPanelW - kPad, kPad + kTitleH }; }
    RECT ListRect() {
        LONG top = TitleRect().bottom + 4;
        return RECT{ kPad, top, kPanelW - kPad, top + (LONG)kRowH * kListRows };
    }
    // 下段のボタン2つ（左：起動/停止、右：再読み込み）
    RECT ToggleRect() {
        LONG top = ListRect().bottom + kPad;
        return RECT{ kPad, top, kPad + kBtnW, top + kBtnH };
    }
    RECT ReloadRect() {
        LONG top = ListRect().bottom + kPad;
        return RECT{ kPanelW - kPad - kBtnW, top, kPanelW - kPad, top + kBtnH };
    }
    LONG DetailTop() { return ToggleRect().bottom + kPad; }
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
    m_btnToggle.rect = ToggleRect();
    m_btnReload.rect = ReloadRect();

    RefreshList();

    // 描画と判定の両方をこのサーフェスに持たせる（プラグインと同じ窓口を通る）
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
    m_dirty = true;
}

// 非表示のときは全て透明にして、下のデスクトップを普通に触れるようにする。
int Launcher::HitTest(const HitTestContext* hc)
{
    return m_visible ? 1 : 0;
}

bool Launcher::Update()
{
    if (!m_visible) return false;

    // サーフェスの絶対位置を台帳から取り、カーソルをローカル座標へ直す。
    // 位置の真実は台帳が持つので、ドラッグで動かされていてもここで追従する。
    Placement pl{};
    if (!m_surfaces->GetPlacement(m_surfaceId, pl)) return false;
    const RECT abs = resolveToAbsolute(pl, m_surfaces->MonitorRect());
    const int mx = *m_cursorX - abs.left;
    const int my = *m_cursorY - abs.top;

    const bool down     = m_input->IsDown(VK_LBUTTON);
    const bool pressed  = m_input->IsPressed(VK_LBUTTON);
    const bool released = m_input->IsReleased(VK_LBUTTON);

    bool changed = false;

    // 一覧の選択
    const int prevSel   = m_list.selected;
    const int prevHover = m_list.hoveredRow;
    m_list.Update(mx, my, pressed);
    if (m_list.selected != prevSel || m_list.hoveredRow != prevHover) changed = true;

    // 起動／停止（選択中のプラグインに対して）
    const bool prevToggleHover = m_btnToggle.hovered;
    if (m_btnToggle.Update(mx, my, down, pressed, released)) {
        if (m_list.selected >= 0 && m_list.selected < (int)m_items.size()) {
            const int id = m_items[m_list.selected].pluginId;
            if (m_plugins->IsRunning(id)) m_plugins->StopPlugin(id);
            else                          m_plugins->StartPlugin(id);
            RefreshList();
            changed = true;
        }
    }
    if (m_btnToggle.hovered != prevToggleHover) changed = true;

    // 再読み込み（フォルダの抜き差しを反映）
    const bool prevReloadHover = m_btnReload.hovered;
    if (m_btnReload.Update(mx, my, down, pressed, released)) {
        m_plugins->Reload(m_pluginDir, *m_surfaces, *m_assets, *m_audio);
        RefreshList();
        changed = true;
    }
    if (m_btnReload.hovered != prevReloadHover) changed = true;

    if (m_dirty) { changed = true; m_dirty = false; }
    return changed;
}

void Launcher::Draw(const DrawContext* dc)
{
    if (!m_visible) return;

    // 背景（描画は SDK のヘルパを通す＝DLL でも同じ見た目を作れる）
    const RECT full{ 0, 0, dc->width, dc->height };
    UiDrawPanel(dc, full, m_style);

    // タイトル
    char buf[192];
    sprintf_s(buf, "Plugins (%d)", (int)m_items.size());
    UiDrawTextIn(dc, TitleRect(), buf, m_style.padX);

    // 一覧（動作中かどうかを行頭に出す）
    for (int i = 0; i < (int)m_items.size() && i < kListRows; ++i) {
        sprintf_s(buf, "%s %s", m_items[i].running ? "[ON ]" : "[OFF]",
            m_items[i].displayName.c_str());
        UiDrawListRow(dc, m_list, i, buf, m_style);
    }

    // ボタン2つ。起動/停止は選択中の状態で表示を変える。
    const bool hasSel = (m_list.selected >= 0 && m_list.selected < (int)m_items.size());
    const bool selRunning = hasSel && m_items[m_list.selected].running;
    UiDrawButton(dc, m_btnToggle, hasSel ? (selRunning ? "Stop" : "Start") : "-", m_style);
    UiDrawButton(dc, m_btnReload, "Reload", m_style);

    // 選択中の詳細（バージョン・作者・説明）
    if (hasSel) {
        const auto& it = m_items[m_list.selected];
        const LONG y = DetailTop();
        const int  lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;

        sprintf_s(buf, "%s  v%s", it.displayName.c_str(),
            it.version.empty() ? "-" : it.version.c_str());
        dc->DrawText(dc->impl, buf, kPad, (int)y);

        if (!it.author.empty()) {
            sprintf_s(buf, "by %s", it.author.c_str());
            dc->DrawText(dc->impl, buf, kPad, (int)y + lh);
        }
        if (!it.description.empty())
            dc->DrawText(dc->impl, it.description.c_str(), kPad, (int)y + lh * 2);
    }
}
