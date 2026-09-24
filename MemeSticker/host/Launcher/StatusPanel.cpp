#include "StatusPanel.h"
#include "SurfaceManager.h"
#include <cstdio>

namespace {
    const int kPad    = 8;
    const int kWidth  = 300;
    const int kLines  = 2;    // 見出し＋フォーカス。項目を足したらここを増やす
    const int kLineHd = 24;   // 行の高さの初期値（最初の描画で実測値に置き換わる）

    int PanelHeight(int lineHeight) { return kPad * 2 + lineHeight * kLines; }
}

void StatusPanel::Create(SurfaceManager& surfaces, NameLookup lookup)
{
    m_surfaces = &surfaces;
    m_lookup   = std::move(lookup);

    m_surfaceId = m_surfaces->CreateHostDraw(
        Placement{ Anchor::TopRight, 20, 20, kWidth, PanelHeight(kLineHd) },
        [this](const DrawContext* dc) { Draw(dc); },
        [this](const HitTestContext* hc) { return HitTest(hc); });
}

void StatusPanel::SetVisible(bool v)
{
    m_visible = v;
    // 出す時は最前面へ。後から出たランチャー等の奥に隠れていると読めない。
    if (v) m_surfaces->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID);
    m_dirty = true;
}

void StatusPanel::SetInteractive(bool v)
{
    m_interactive = v;
    if (v && !m_visible) SetVisible(true);   // 動かしたいのに見えないのは困る
    m_dirty = true;
}

int StatusPanel::HitTest(const HitTestContext*) const
{
    // 普段は常に透明（下へ素通し）。移動モードの間だけ枠全体で拾う。
    // ※旧・右上ラベルは判定を渡しておらず、見えない枠全体がクリックを奪っていた。
    return (m_visible && m_interactive) ? 1 : 0;
}

bool StatusPanel::Update()
{
    // フォーカスが変わったら描き直す。隠れている間は描く必要が無いので、
    // 記録だけ進めて再描画は頼まない（出す時に SetVisible が頼む）。
    const int fid = m_surfaces->FocusedPluginId();
    if (fid != m_lastFocusId) {
        m_lastFocusId = fid;
        if (m_visible) m_dirty = true;
    }

    // 実測した行の高さに枠を合わせる（フォントが変わっても行がはみ出さない）。
    // 高さが変わった時だけ台帳を更新する（毎フレーム書き換えない）。
    if (m_lineHeight > 0) {
        Placement pl{};
        if (m_surfaces->GetPlacement(m_surfaceId, pl)) {
            const int h = PanelHeight(m_lineHeight);
            if (pl.h != h) {
                pl.h = h;
                m_surfaces->SetPlacement(m_surfaceId, pl);
                m_dirty = true;
            }
        }
    }

    if (m_dirty) { m_dirty = false; return true; }
    return false;
}

std::string StatusPanel::FocusText() const
{
    const int id = m_surfaces->FocusedPluginId();
    if (id == MEMESTICKER_NO_FOCUS)      return "(なし)";
    if (id == MEMESTICKER_HOST_PLUGINID) return "host";

    std::string name = m_lookup ? m_lookup(id) : std::string();
    if (name.empty()) name = "(不明)";

    char buf[32];
    sprintf_s(buf, " (id=%d)", id);
    return name + buf;
}

void StatusPanel::Draw(const DrawContext* dc)
{
    if (!m_visible) return;

    const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : kLineHd;
    m_lineHeight = lh;   // 枠の高さ合わせに使う（Update から参照）

    const RECT full{ 0, 0, dc->width, dc->height };
    UiDrawPanel(dc, full, m_style);

    // 1行目：見出し。移動モード中はそれと分かるようにする
    LONG y = kPad;
    const RECT line1{ 0, y, dc->width, y + lh };
    UiDrawTextClipped(dc, line1, m_interactive ? "STATUS  [移動可]" : "STATUS", kPad);
    y += lh;

    // 2行目：フォーカス（キー入力の宛先）
    const std::string focus = "Focus: " + FocusText();
    const RECT line2{ 0, y, dc->width, y + lh };
    UiDrawTextClipped(dc, line2, focus.c_str(), kPad);
}
