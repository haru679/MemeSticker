#include "StatusPanel.h"
#include "SurfaceManager.h"
#include <cstdio>

namespace {
    const int kPad    = 8;
    const int kWidth  = 430;
    // 見出し・入力・全体・フォーカス・フォーカスの回数・モード・描画の上限・起こしている物（3行）
    const int kAwakeRows = 3;
    const int kLines  = 7 + kAwakeRows;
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

void StatusPanel::SetStats(const StatusStats& stats)
{
    if (stats == m_stats) return;   // 変わらなければ描かない
    m_stats = stats;
    // 一覧が減ったら、行き過ぎたスクロールを戻す
    const int maxScroll = (int)m_stats.awake.size() - kAwakeRows;
    if (m_awakeScroll > maxScroll) m_awakeScroll = maxScroll > 0 ? maxScroll : 0;
    if (m_visible) m_dirty = true;
}

void StatusPanel::SetSleeping(bool sleeping)
{
    if (sleeping == m_sleeping) return;
    m_sleeping = sleeping;
    if (sleeping) {   // 眠っている間は回らない
        const std::string sleep = m_stats.sleep;
        const bool mode = m_stats.continuousMode;
        m_stats = StatusStats();
        m_stats.sleep = sleep;
        m_stats.continuousMode = mode;
    }
    if (m_visible) m_dirty = true;
}

void StatusPanel::SetLimit(const std::string& limit)
{
    if (limit == m_limit) return;
    m_limit = limit;
    if (m_visible) m_dirty = true;
}

bool StatusPanel::Update()
{
    // 移動モードの間だけ、ホイールで Awake の一覧をスクロールする
    //（普段はクリックを素通しにしているので、ホイールも下のウィンドウへ渡る）
    if (m_visible && m_interactive && m_wheel && *m_wheel != 0 && m_cursorX && m_cursorY
        && m_surfaces->TopmostIdAt(*m_cursorX, *m_cursorY) == m_surfaceId) {
        const int maxScroll = (int)m_stats.awake.size() - kAwakeRows;
        int next = m_awakeScroll - *m_wheel;
        if (next > maxScroll) next = maxScroll;
        if (next < 0) next = 0;
        if (next != m_awakeScroll) { m_awakeScroll = next; m_dirty = true; }
    }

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
    if (id == MEMESTICKER_HOST_PLUGINID) return "Host";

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

    // 2行目：入力（低レベルフックが受けたマウス・キーの数）
    char buf[128];
    sprintf_s(buf, "入力: %d/s", m_stats.inputEvents);
    const RECT line2{ 0, y, dc->width, y + lh };
    UiDrawTextClipped(dc, line2, buf, kPad);
    y += lh;

    // 3行目：全体。Loop は入力で起こされた周回を除くので、何も起きていなければ 0
    sprintf_s(buf, "全体: Loop %d/s  Update %d/s  Draw %d/s",
        m_stats.loops, m_stats.updates, m_stats.draws);
    const RECT line3{ 0, y, dc->width, y + lh };
    UiDrawTextClipped(dc, line3, buf, kPad);
    y += lh;

    // 4行目：フォーカス中のプラグイン（キー入力の宛先）。名前が長ければ名前ごと見切れてよい
    const std::string focus = "Focus: " + FocusText();
    const RECT line4{ 0, y, dc->width, y + lh };
    UiDrawTextClipped(dc, line4, focus.c_str(), kPad);
    y += lh;

    // 5行目：その回数。名前の長さで見切れないよう、行を分ける
    if (m_stats.focusUpdates >= 0) sprintf_s(buf, "    Update %d/s  Draw %d/s", m_stats.focusUpdates, m_stats.focusDraws);
    else                           sprintf_s(buf, "    -");
    const RECT line5{ 0, y, dc->width, y + lh };
    UiDrawTextClipped(dc, line5, buf, kPad);
    y += lh;

    // 6行目：描画のモード（検証用の常時描画か）と、放置でのスリープの設定
    const std::string mode = std::string(m_stats.continuousMode ? "Mode: 常時描画（検証用）" : "Mode: 最適化")
                           + "   Sleep: " + m_stats.sleep;
    const RECT line6{ 0, y, dc->width, y + lh };
    UiDrawTextClipped(dc, line6, mode.c_str(), kPad);
    y += lh;

    // 7行目：描画の上限（モニターに合わせて、割り切れる値で描いている）
    const std::string limit = "Limit: " + m_limit;
    const RECT line7{ 0, y, dc->width, y + lh };
    UiDrawTextClipped(dc, line7, limit.c_str(), kPad);
    y += lh;

    // 8〜10行目：ループを回し続けている理由。1件1行で3件まで見せ、それ以上はスクロール。
    // 理由（「固定60/s」など）は右端に必ず見せ、名前が長ければ名前の後ろ側を見切る
    const char* label = "Awake: ";
    const int labelW = dc->TextWidth ? dc->TextWidth(dc->impl, label) : 60;
    const int left = kPad + labelW;
    const int right = dc->width - kPad;
    UiDrawTextClipped(dc, RECT{ 0, y, left, y + lh }, label, kPad);

    if (m_sleeping || m_stats.awake.empty()) {
        // スリープ中は誰も起きていないので、ここで「スリープ中」と見せる
        const char* text = m_sleeping ? "スリープ中（入力で起きる）" : "なし";
        UiDrawTextClipped(dc, RECT{ left, y, right, y + lh }, text, 0);
        return;
    }

    const int count = (int)m_stats.awake.size();
    for (int row = 0; row < kAwakeRows; ++row) {
        const int i = m_awakeScroll + row;
        if (i >= count) break;
        const StatusStats::Awake& a = m_stats.awake[(size_t)i];
        const LONG top = y + row * lh;

        // 理由は右端に寄せて描く
        const std::string why = "(" + a.why + ")";
        const int whyW = dc->TextWidth ? dc->TextWidth(dc->impl, why.c_str()) : 80;
        const int whyX = right - whyW;
        dc->DrawText(dc->impl, why.c_str(), whyX, UiTextTop(dc, RECT{ whyX, top, right, top + lh }));

        // 名前は理由の手前まで。収まらなければ後ろ側を見切る
        const int nameRight = whyX - 8;
        if (nameRight > left) UiDrawTextClipped(dc, RECT{ left, top, nameRight, top + lh }, a.name.c_str(), 0);
    }

    // 4件以上ある時は、何件中どこまで見えているかを「Awake:」の下に示す
    //（移動モード Ctrl+Alt+Shift+F の間、ホイールでスクロールできる）
    if (count > kAwakeRows) {
        char more[32];
        sprintf_s(more, "%d/%d", m_awakeScroll + kAwakeRows < count ? m_awakeScroll + kAwakeRows : count, count);
        UiDrawTextClipped(dc, RECT{ 0, y + lh, left, y + lh * 2 }, more, kPad);
    }
}
