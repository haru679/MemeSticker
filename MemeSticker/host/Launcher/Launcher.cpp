#include "Launcher.h"
#include "HostUiStyle.h"
#include "AppVersion.h"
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
    // 行の中は [表示] [アイコン] 名前 [状態] [起動／停止] の固定幅。名前が長ければ見切る
    // （正式な名前は下の詳細欄で見せる）。
    const int kPad      = 12;
    const int kTitleH   = 32;   // 1段目：画面の名前・別の画面へ・×
    const int kToolH    = 26;   // 2段目：一覧の数・一覧への操作
    const int kColH     = 20;   // 列の見出し
    const int kRowH     = 34;   // 一覧の1行
    const int kListRows = 6;    // 見せる行数
    const int kGap      = 6;

    const int kVisW    = 34;    // 表示トグル
    const int kIconW   = 26;    // 一覧のアイコン
    const int kNameW   = 200;   // 名前（固定幅・見切る）。オーバーレイでよく出し入れするので、邪魔にならない幅に詰める
    const int kStatusW = 82;    // 状態（▶ 動作中／■ 停止。ボタンではなく表示のみ）
    const int kBtnW    = 68;    // 起動／停止
    const int kIconBig = 64;    // 詳細のアイコン
    const int kScrollW = 10;    // スクロールバーの幅（枠の右端に重ねる）
    const int kCloseW  = 32;    // ×
    const int kKeysW   = 84;    // キー設定画面を開く
    const int kSettingsW = 64;  // 設定画面を開く
    const int kReloadW = 84;
    const int kOpenDirW = 142;  // plugins フォルダを開く
    const int kRejectW  = 160;  // 読込失敗も出す（チェック欄）

    // パネル幅は行の中身から決める（余りが出ないように）
    const int kPanelW = kPad + kVisW + kGap + kIconW + kGap + kNameW + kGap
                      + kStatusW + kGap + kBtnW + kGap + kScrollW + kPad;

    // 状態を表す記号（画像を使わず文字で示す）
    const char* kMarkShown   = "●";   // 表示中
    const char* kMarkHidden  = "○";   // 非表示


    const int kDetailH = 186;   // 詳細欄（アイコン＋名前/版＋説明）
    const int kVersionH = 34;   // 詳細欄の下の、基盤と SDK の版の行（「更新…」のボタンが入る高さ）
    const int kUpdateW = 112;   // 追加・更新…

    RECT TitleRect() { return RECT{ kPad, kPad, kPanelW - kPad, kPad + kTitleH }; }
    RECT CloseRect() { const RECT t = TitleRect(); return RECT{ t.right - kCloseW, t.top, t.right, t.bottom }; }
    RECT HotkeysRect() { const RECT c = CloseRect(); return RECT{ c.left - kGap - kKeysW, c.top, c.left - kGap, c.bottom }; }
    RECT SettingsRect() { const RECT k = HotkeysRect(); return RECT{ k.left - kGap - kSettingsW, k.top, k.left - kGap, k.bottom }; }
    LONG TitleLineY() { return TitleRect().bottom + 5; }   // 1段目の下の区切り線

    RECT ToolRect() { const LONG t = TitleLineY() + 6; return RECT{ kPad, t, kPanelW - kPad, t + kToolH }; }
    RECT OpenDirRect() { const RECT t = ToolRect(); return RECT{ t.right - kOpenDirW, t.top, t.right, t.bottom }; }
    RECT ReloadRect() { const RECT o = OpenDirRect(); return RECT{ o.left - kGap - kReloadW, o.top, o.left - kGap, o.bottom }; }
    // 読込失敗も出す（チェック欄）は左端。一覧の中身をどう見せるかなので、一覧の操作と同じ段に置く
    RECT ShowRejectedRect() { const RECT t = ToolRect(); return RECT{ t.left, t.top, t.left + kRejectW, t.bottom }; }

    RECT ColumnRect() { const LONG t = ToolRect().bottom + 8; return RECT{ kPad, t, kPanelW - kPad, t + kColH }; }
    RECT ListRect() {
        const LONG top = ColumnRect().bottom + 2;
        return RECT{ kPad, top, kPanelW - kPad, top + (LONG)kRowH * kListRows };
    }
    RECT DetailRect() { const LONG t = ListRect().bottom + kPad; return RECT{ kPad, t, kPanelW - kPad, t + kDetailH }; }
    // 基盤と SDK の版。詳細欄の外の下に置く（中に置くとDLLの説明と混ざる）。
    // DLLの詳細の「SDK x.y」と見比べて、動きそうかが分かるように
    RECT VersionRect() { const LONG t = DetailRect().bottom; return RECT{ kPad, t, kPanelW - kPad, t + kVersionH }; }
    const int kPanelH = (int)VersionRect().bottom + kPad;
}

// 1行を「表示トグル / アイコン / 名前 / 状態 / 起動・停止」に切り分ける。
// 描画も判定もこの関数を通すので、見た目と当たり判定がずれない。
// 行の右端はスクロールバーに掛けない。
Launcher::RowRects Launcher::RowLayout(int i) const
{
    const RECT row = m_list.RowRect(i);
    RowRects r{};
    LONG x = row.left;
    r.vis    = RECT{ x, row.top + 3, x + kVisW, row.bottom - 3 };  x += kVisW + kGap;
    r.icon   = RECT{ x, row.top, x + kIconW, row.bottom };         x += kIconW + kGap;
    r.name   = RECT{ x, row.top, x + kNameW, row.bottom };         x += kNameW + kGap;
    // 状態は起動／停止の直前に置く（操作とその状態を隣り合わせにする）
    r.status = RECT{ x, row.top, x + kStatusW, row.bottom };       x += kStatusW + kGap;
    r.run    = RECT{ x, row.top + 4, x + kBtnW, row.bottom - 4 };
    return r;
}

// アイコンを枠の中に、縦横比を保って収めて描く。
// 未設定（0）なら基盤の既定アイコンを使う。どちらも無ければ何も描かない。
void Launcher::DrawIcon(const DrawContext* dc, const RECT& box, int asset)
{
    const int a = asset ? asset : m_defaultIcon;
    if (!a || !dc->DrawImage) return;

    const int iw = m_assets->WidthOf(a);
    const int ih = m_assets->HeightOf(a);
    const RECT fit = UiFitRect(box, iw, ih);

    // DrawImage はサーフェス内 Placement で受けるので、左上基準で渡す
    dc->DrawImage(dc->impl,
        Placement{ Anchor::TopLeft, (int)fit.left, (int)fit.top,
                   (int)(fit.right - fit.left), (int)(fit.bottom - fit.top) },
        m_assets->GpuIdOf(a), 0);
}

// 説明欄の位置。詳細欄の中で、アイコンのすぐ下から。
// 「説明」の見出しは置かない（枠と位置で説明だと分かる）。その分、説明の行を多く見せる
RECT Launcher::DescRect() const
{
    const RECT d = DetailRect();
    const LONG top = d.top + 8 + kIconBig + 6;
    return RECT{ d.left + 8, top, d.right - 8, d.bottom - 8 };
}

int Launcher::DescRows() const
{
    const RECT d = DescRect();
    const int rows = m_descLineHeight > 0 ? (int)(d.bottom - d.top - 4) / m_descLineHeight : 1;
    return rows < 1 ? 1 : rows;
}

// はみ出していて下にまだ行がある時は、一覧の下端に「▼」の帯が重なる。
// 帯の下に隠れたボタンは押せないようにする（見えない物を押させない）。
LONG Launcher::ListHotBottom() const
{
    return UiListHotBottom(m_list);
}

// 行ボタンの矩形を、今のスクロール位置に合わせて入れ直す。
// 描画前にも必ず通す：一覧を作り直した直後は矩形が空なので、
// これを飛ばすとパネルの左上にラベルだけが一瞬現れてしまう。
void Launcher::ApplyRowRects()
{
    for (size_t i = 0; i < m_items.size(); ++i) {
        // 読み込めなかった行は操作できない。矩形を潰して当たらないようにする。
        if (!m_items[i].valid) {
            m_btnVis[i].rect = m_btnRun[i].rect = RECT{ 0, 0, 0, 0 };
            continue;
        }
        const RowRects r = RowLayout((int)i);
        // 帯の下に隠れたボタンは押せない
        const bool hidden = r.run.bottom > ListHotBottom();
        m_btnVis[i].rect = hidden ? RECT{ 0, 0, 0, 0 } : r.vis;
        m_btnRun[i].rect = hidden ? RECT{ 0, 0, 0, 0 } : r.run;
    }
}

// ホバーと押下を解除する。手前に別のサーフェスが来た時に呼ぶ。
// 触れないのに光ったままにしないための後始末。
bool Launcher::ClearHoverStates()
{
    bool changed = false;
    auto clear = [&](UiButton& b) {
        if (b.hovered || b.pressed) changed = true;
        b.hovered = false;
        b.pressed = false;
    };
    clear(m_btnReload);
    clear(m_btnOpenDir);
    clear(m_btnShowRejected);
    clear(m_btnSettings);
    clear(m_btnHotkeys);
    clear(m_btnClose);
    clear(m_btnUpdate);
    clear(m_btnCredit);
    for (auto& b : m_btnVis) clear(b);
    for (auto& b : m_btnRun) clear(b);

    if (m_list.hoveredRow != -1) { m_list.hoveredRow = -1; changed = true; }
    return changed;
}

void Launcher::Create(SurfaceManager& surfaces, PluginManager& plugins,
    AssetManager& assets, AudioManager& audio,
    InputState& input, const int& cursorX, const int& cursorY,
    const int& wheelNotches, const std::wstring& pluginDir)
{
    m_style    = HostUiStyle();
    m_surfaces = &surfaces;
    m_plugins  = &plugins;
    m_assets   = &assets;
    m_audio    = &audio;
    m_input    = &input;
    m_cursorX  = &cursorX;
    m_cursorY  = &cursorY;
    m_wheel    = &wheelNotches;
    m_pluginDir = pluginDir;

    m_list.rect      = ListRect();
    m_list.rowHeight = kRowH;
    m_btnReload.rect = ReloadRect();
    m_btnOpenDir.rect = OpenDirRect();
    m_btnShowRejected.rect = ShowRejectedRect();
    m_btnSettings.rect = SettingsRect();
    m_btnHotkeys.rect = HotkeysRect();
    m_btnClose.rect = CloseRect();

    // アイコン未設定のDLL用に、基盤側の既定アイコンを読んでおく。
    // plugins フォルダの親＝exe のある場所を基準にする（起動時の作業フォルダに依存させない）。
    {
        const size_t slash = m_pluginDir.find_last_of(L"\\/");
        const std::wstring exeDir = (slash != std::wstring::npos)
            ? m_pluginDir.substr(0, slash) : L".";
        m_defaultIcon = m_assets->LoadFromFileW(exeDir + L"\\assets\\default_icon.png");
    }

    RefreshList();

    m_surfaceId = m_surfaces->CreateHostDraw(
        Placement{ Anchor::TopLeft, 20, 20, kPanelW, kPanelH },
        [this](const DrawContext* dc) { Draw(dc); },
        [this](const HitTestContext* hc) { return HitTest(hc); });
}

void Launcher::SetVisible(bool v)
{
    m_visible = v;
    m_surfaces->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID); // 出す時は最前面へ。奥に隠れていると、キーが効いても操作できないため。
    m_dirty = true;
}

void Launcher::RefreshList()
{
    m_items = m_plugins->ListPlugins(m_showRejected);
    m_list.count = (int)m_items.size();
    if (m_list.selected >= m_list.count) m_list.selected = -1;

    // 行ボタンは項目数ぶん用意する。矩形はスクロールで動くので毎フレーム入れ直す。
    const size_t n = m_items.size();
    m_btnVis.assign(n, UiButton{});
    m_btnRun.assign(n, UiButton{});
    m_list.ScrollBy(0);   // 項目が減った時にスクロール位置を丸める
    ApplyRowRects();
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

    // 重なり順を尊重する。カーソルの下の最前面が自分でなければ操作を受けない。
    // 台帳の判定（矩形＋ヒットテスト）をそのまま使うので、プラグインと同じ規則になる。
    if (m_surfaces->TopmostIdAt(*m_cursorX, *m_cursorY) != m_surfaceId) {
        const bool cleared = ClearHoverStates();
        if (m_dirty) { m_dirty = false; return true; }
        return cleared;
    }

    const bool down     = m_input->IsDown(VK_LBUTTON);
    const bool pressed  = m_input->IsPressed(VK_LBUTTON);
    const bool released = m_input->IsReleased(VK_LBUTTON);

    bool changed = false;

    // ホイールでスクロール。カーソルが乗っている方（一覧／説明）を動かす。
    if (*m_wheel != 0) {
        if (UiHit(m_list.rect, mx, my)) {
            const int before = m_list.scroll;
            m_list.ScrollBy(-*m_wheel);   // 奥へ回すと下へ進む
            if (m_list.scroll != before) changed = true;
        }
        else if (UiHit(DescRect(), mx, my)) {
            const int before = m_descScroll;
            int maxScroll = m_descLines - DescRows();
            if (maxScroll < 0) maxScroll = 0;
            m_descScroll -= *m_wheel;
            if (m_descScroll > maxScroll) m_descScroll = maxScroll;
            if (m_descScroll < 0) m_descScroll = 0;
            if (m_descScroll != before) changed = true;
        }
    }

    // 名前の欄を押したら選択（ボタンの上では選択を変えない）
    const int prevSel = m_list.selected;
    const int prevHover = m_list.hoveredRow;
    m_list.hoveredRow = m_list.RowAt(mx, my);
    if (pressed && m_list.hoveredRow >= 0 && my < ListHotBottom()) {
        // 行のボタン以外（アイコン・名前・状態）を押したら選ぶ
        const RowRects r = RowLayout(m_list.hoveredRow);
        if (!UiHit(r.vis, mx, my) && !UiHit(r.run, mx, my)) m_list.selected = m_list.hoveredRow;
    }
    if (m_list.selected != prevSel) m_descScroll = 0;   // 別の項目を選んだら先頭から
    if (m_list.selected != prevSel || m_list.hoveredRow != prevHover) changed = true;

    // 行ごとのボタン。見えていない行は枠の外に出るので判定を飛ばす。
    ApplyRowRects();
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (!m_list.RowVisible((int)i)) continue;
        if (!m_items[i].valid) continue;   // 読み込めなかった行は押せない

        const int id = m_items[i].pluginId;
        const bool hv = m_btnVis[i].hovered, hr = m_btnRun[i].hovered;

        if (m_btnVis[i].Update(mx, my, down, pressed, released)) {
            if (m_items[i].visible) m_plugins->HidePlugin(id);
            else                    m_plugins->ShowPlugin(id);
            RefreshList();
            return true;   // 一覧を作り直したので、このフレームはここで終える
        }
        // 動いていれば停止、止まっていれば起動（今できる方だけをボタンにしている）
        if (m_btnRun[i].Update(mx, my, down, pressed, released)) {
            if (m_items[i].running) m_plugins->StopPlugin(id);
            else                    m_plugins->StartPlugin(id);
            RefreshList();
            return true;
        }
        if (m_btnVis[i].hovered != hv || m_btnRun[i].hovered != hr) changed = true;
    }

    // 読込失敗の表示切替。普段は正常なものだけを見せ、困った時だけ出す。
    const bool prevRejHover = m_btnShowRejected.hovered;
    if (m_btnShowRejected.Update(mx, my, down, pressed, released)) {
        m_showRejected = !m_showRejected;
        RefreshList();
        return true;   // 一覧を作り直したので、このフレームはここで終える
    }
    if (m_btnShowRejected.hovered != prevRejHover) changed = true;

    // ×：しまう（ホットキーでもランチャーの出し入れができる）
    const bool prevCloseHover = m_btnClose.hovered;
    if (m_btnClose.Update(mx, my, down, pressed, released)) {
        SetVisible(false);
        return true;
    }
    if (m_btnClose.hovered != prevCloseHover) changed = true;

    // 設定画面・キー設定画面を開く（ホットキーを覚えていなくても辿り着けるように）
    const bool prevSetHover = m_btnSettings.hovered;
    if (m_btnSettings.Update(mx, my, down, pressed, released)) {
        if (m_openSettings) m_openSettings();
        return true;
    }
    if (m_btnSettings.hovered != prevSetHover) changed = true;

    const bool prevKeysHover = m_btnHotkeys.hovered;
    if (m_btnHotkeys.Update(mx, my, down, pressed, released)) {
        if (m_openHotkeys) m_openHotkeys();
        return true;
    }
    if (m_btnHotkeys.hovered != prevKeysHover) changed = true;

    // plugins フォルダを開く（DLLを入れる場所をすぐ出せるように）
    const bool prevOpenHover = m_btnOpenDir.hovered;
    if (m_btnOpenDir.Update(mx, my, down, pressed, released)) {
        // 無ければ作ってから開く（初回や、まだ何も入れていない時のため）
        CreateDirectoryW(m_pluginDir.c_str(), nullptr);
        ShellExecuteW(nullptr, L"open", m_pluginDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        changed = true;
    }
    if (m_btnOpenDir.hovered != prevOpenHover) changed = true;

    // クレジット：選んだプラグインの credits.txt を開く（いつものテキストの窓で）
    const bool prevCreditHover = m_btnCredit.hovered;
    if (m_btnCredit.Update(mx, my, down, pressed, released)) {
        if (m_list.selected >= 0 && m_list.selected < (int)m_items.size() && !m_items[m_list.selected].creditsPath.empty())
            ShellExecuteW(nullptr, L"open", m_items[m_list.selected].creditsPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        changed = true;
    }
    if (m_btnCredit.hovered != prevCreditHover) changed = true;

    // 更新…：zip を選ぶのは main（ファイルの窓は基盤の窓を持ち主にして出すため）
    const bool prevUpdateHover = m_btnUpdate.hovered;
    if (m_btnUpdate.Update(mx, my, down, pressed, released)) {
        if (m_onUpdate) m_onUpdate();
        return true;
    }
    if (m_btnUpdate.hovered != prevUpdateHover) changed = true;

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

    const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
    m_lineHeight = lh;   // 説明欄・帯の位置の計算に使う（Update から参照）
    ApplyRowRects();     // 一覧を作り直した直後でも正しい位置に描く

    const RECT full{ 0, 0, dc->width, dc->height };
    UiDrawPanel(dc, full, m_style);

    char buf[192];

    // 1段目：画面の名前（見出しの大きさ）と、別の画面へのボタンと ×
    UiDrawTitle(dc, TitleRect(), "ランチャー", m_style);
    UiDrawButton(dc, m_btnSettings, "設定", m_style);
    UiDrawButton(dc, m_btnHotkeys, "キー設定", m_style);
    UiDrawButton(dc, m_btnClose, "×", m_style);
    dc->FillRect(dc->impl, RECT{ kPad, TitleLineY(), kPanelW - kPad, TitleLineY() + 1 },
        m_style.dim.r, m_style.dim.g, m_style.dim.b, 0.3f);

    // 2段目：一覧の数（動作中の数も）と、一覧への操作
    {
        int count = 0, running = 0;
        for (const auto& it : m_items) {
            if (!it.valid) continue;
            ++count;
            if (it.running) ++running;
        }
        // 数は列の見出しの「名前」の横に（動いている物は一覧の状態で見えるので、数だけ）
        const RECT col = ColumnRect();
        const RowRects rr = RowLayout(0);
        const int nameW = UiSmallWidth(dc, "名前", m_style);
        sprintf_s(buf, "%d", count);
        UiDrawSmall(dc, col, (int)rr.name.left + 4 + nameW + 8, buf, m_style.faint, m_style);
        (void)running;

        // 読込失敗も出す：チェック欄（今オンかオフかを見せる）
        const UiButton& b = m_btnShowRejected;
        if (b.hovered || b.pressed)
            dc->FillRect(dc->impl, b.rect, m_style.itemHover.r, m_style.itemHover.g, m_style.itemHover.b, 0.6f);
        const int bh = 12, by = (int)(b.rect.top + b.rect.bottom) / 2 - bh / 2;
        const RECT box{ b.rect.left + 4, by, b.rect.left + 4 + bh, by + bh };
        UiDrawFrame(dc, box, UiColor{ 1, 1, 1, 0.8f });
        if (m_showRejected)
            dc->FillRect(dc->impl, RECT{ box.left + 3, box.top + 3, box.right - 3, box.bottom - 3 },
                m_style.accent.r, m_style.accent.g, m_style.accent.b, 1.0f);
        UiDrawTextIn(dc, RECT{ box.right, b.rect.top, b.rect.right, b.rect.bottom }, "読込失敗も出す", 6);
        UiDrawButton(dc, m_btnReload, "Reload", m_style);
        UiDrawButton(dc, m_btnOpenDir, "フォルダを開く", m_style);
    }

    // 列の見出し
    {
        const RECT col = ColumnRect();
        const RowRects r = RowLayout(0);
        UiDrawSmall(dc, col, (int)r.vis.left, "表示", m_style.dim, m_style);
        UiDrawSmall(dc, col, (int)r.name.left + 4, "名前", m_style.dim, m_style);
        UiDrawSmall(dc, col, (int)r.status.left, "状態", m_style.dim, m_style);
    }

    // 一覧：[表示][アイコン] 名前 [状態][起動／停止]。見えている行だけ描く。
    dc->FillRect(dc->impl, m_list.rect, m_style.item.r, m_style.item.g, m_style.item.b, 0.25f);
    for (int i = 0; i < (int)m_items.size(); ++i) {
        if (!m_list.RowVisible(i)) continue;
        const auto& it = m_items[i];
        const RowRects r = RowLayout(i);

        // 行の背景（選択・ホバー）。行の右端はスクロールバーに掛けない
        RECT row = m_list.RowRect(i);
        row.right -= kScrollW + 1;
        if (i == m_list.selected)
            dc->FillRect(dc->impl, row, m_style.selected.r, m_style.selected.g,
                m_style.selected.b, m_style.selected.a);
        else if (i == m_list.hoveredRow)
            dc->FillRect(dc->impl, row, m_style.itemHover.r, m_style.itemHover.g,
                m_style.itemHover.b, m_style.itemHover.a);

        // 読み込めなかった行：操作できるものを何も描かず、行も薄くする。
        // 押せる物が無いこと自体で「これは動かない」と分かるようにする。
        if (!it.valid) {
            dc->FillRect(dc->impl, row, m_style.item.r, m_style.item.g,
                m_style.item.b, m_style.item.a * 0.35f);
            DrawIcon(dc, r.icon, it.iconAsset);
            UiDrawTextClipped(dc, r.name, it.displayName.c_str(), 4);
            UiDrawTextColored(dc, "読込失敗", (int)r.status.left, UiTextTop(dc, r.status), m_style.danger);
            continue;
        }

        // 押せない（帯の下に隠れた）行のボタンも、見た目は同じ所に描く
        auto drawAt = [&](const UiButton& b, const RECT& at, const char* label) {
            UiButton shown = b;
            shown.rect = at;
            UiDrawButton(dc, shown, label, m_style);
        };

        // 表示トグル（押せるので背景あり）
        drawAt(m_btnVis[i], r.vis, it.visible ? kMarkShown : kMarkHidden);

        // アイコン（未設定なら既定のもの）。縦横比を保って枠に収める。
        DrawIcon(dc, RECT{ r.icon.left, r.icon.top + 4, r.icon.right, r.icon.bottom - 4 }, it.iconAsset);

        // 名前（固定幅。長ければ見切る＝正式な名前は詳細欄で見せる）。開発版は右端に DEV
        if (it.devBuild) {
            const int dw = UiSmallWidth(dc, "DEV", m_style);
            UiDrawTextClipped(dc, RECT{ r.name.left, r.name.top, r.name.right - dw - 6, r.name.bottom }, it.displayName.c_str(), 4);
            UiDrawSmall(dc, r.name, (int)r.name.right - dw - 2, "DEV", m_style.warn, m_style);
        }
        else UiDrawTextClipped(dc, r.name, it.displayName.c_str(), 4);

        // 状態は文字で（押せる物ではないので背景を塗らない）。操作は今できる方だけ
        if (it.running) UiDrawTextColored(dc, "▶ 動作中", (int)r.status.left, UiTextTop(dc, r.status), m_style.ok);
        else {
            // 選んでいる・カーソルが乗っている行の上では、弱い文字が背景に沈むので本文の濃さで
            const bool lit = i == m_list.selected || i == m_list.hoveredRow;
            UiDrawTextColored(dc, "■ 停止", (int)r.status.left, UiTextTop(dc, r.status), lit ? UiColor{ 1, 1, 1, 1 } : m_style.faint);
        }
        drawAt(m_btnRun[i], r.run, it.running ? "停止" : "起動");
    }
    if (m_items.empty())
        UiDrawTextColored(dc, "plugins フォルダに DLL を入れて Reload", (int)m_list.rect.left + 10,
            UiTextTop(dc, m_list.RowRect(0)), m_style.dim);

    // 一覧のスクロール：はみ出している時だけ、つまみと目立つ枠と「▼」
    UiDrawScrollbar(dc, RECT{ m_list.rect.left, m_list.rect.top + 1, m_list.rect.right - 1, m_list.rect.bottom - 1 },
        kScrollW, m_list.scroll, m_list.VisibleRows(), m_list.count, m_style);
    UiDrawScrollFrame(dc, m_list.rect, kScrollW + 1, m_list.scroll, m_list.VisibleRows(), m_list.count, m_style);

    // 基盤と SDK の版（いつも。控えめに右寄せ）
    {
        const std::string v = AppVersionText();
        const RECT vr = VersionRect();
        const int vw = UiSmallWidth(dc, v.c_str(), m_style);
        UiDrawSmall(dc, vr, (int)vr.right - vw - 2, v.c_str(), m_style.faint, m_style);
        // 更新…：版の文字の左。位置は文字の幅で決まるので、ここで決めて次の Update の当たり判定に使う
        const LONG ur = vr.right - vw - 2 - 10;
        m_btnUpdate.rect = RECT{ ur - kUpdateW, vr.top + 5, ur, vr.bottom - 3 };
        UiFont(dc, m_style.fontText);
        UiDrawButton(dc, m_btnUpdate, "追加・更新…", m_style);
        UiFont(dc, 0);
    }

    // 詳細（選択中のもの）：枠の中に、左に大きいアイコン、右に名前・版・作者、下に説明
    const RECT det = DetailRect();
    dc->FillRect(dc->impl, det, m_style.item.r, m_style.item.g, m_style.item.b, 0.25f);
    UiDrawFrame(dc, det, UiColor{ m_style.dim.r, m_style.dim.g, m_style.dim.b, 0.35f });
    m_btnCredit.rect = RECT{ 0, 0, 0, 0 };   // 選んだ物に credits.txt がある時だけ、下で置く
    if (m_list.selected < 0 || m_list.selected >= (int)m_items.size()) {
        UiDrawTextColored(dc, "一覧の名前を押すと、ここに詳しく出ます", (int)det.left + 10,
            (int)det.top + 10, m_style.dim);
        return;
    }
    {
        const auto& it = m_items[m_list.selected];
        const LONG y = det.top + 8;

        DrawIcon(dc, RECT{ det.left + 8, y, det.left + 8 + kIconBig, y + kIconBig }, it.iconAsset);

        // アイコンの右に、名前・版・中身の注意の3行（行の高さはフォント依存なので、実測値から積み上げる）。
        // 2・3行目は補足の大きさなので、その高さで詰めてアイコンの高さに収める
        UiFont(dc, m_style.fontSmall);
        const LONG sh = dc->TextHeight ? dc->TextHeight(dc->impl) : 18;
        UiFont(dc, 0);
        const LONG tx = det.left + 8 + kIconBig + kGap * 2;
        const RECT line1{ tx, y, det.right - 8, y + lh };
        const RECT line2{ tx, line1.bottom, det.right - 8, line1.bottom + sh };
        const RECT line3{ tx, line2.bottom, det.right - 8, line2.bottom + sh };

        // 右上：クレジット（credits.txt がある時だけ）。名前はその手前で見切る
        RECT nameBox = line1;
        if (!it.creditsPath.empty()) {
            UiFont(dc, m_style.fontSmall);
            const int cw = (dc->TextWidth ? dc->TextWidth(dc->impl, "クレジット") : 70) + 20;
            m_btnCredit.rect = RECT{ det.right - 8 - cw, y, det.right - 8, y + 26 };
            UiDrawButton(dc, m_btnCredit, "クレジット", m_style);
            UiFont(dc, 0);
            nameBox.right = m_btnCredit.rect.left - kGap;
        }

        // 1行目：正式な名前（一覧では見切れるのでここで全部見せる）
        UiDrawTextClipped(dc, nameBox, it.displayName.c_str(), 0);

        // 2行目：版と作者と、DLLが作られた SDK の版（下の基盤の版と見比べられるように）。
        // 読めない組み合わせ（大きい版が違う・基盤より新しい）の時だけ赤くして × を付ける。
        // 小さい版が基盤より古いだけなら、そのまま動くので何も付けない。
        // 右端に作者の許可（利用者に関係する動画・改変だけ。書いた物だけ）。
        // 幅が足りない時は作者の名前を「..」で詰める（SDK の版と許可は削らない）
        const std::string perm = PluginMeta::PermissionsText(it.permissions);
        const int permW = perm.empty() ? 0 : UiSmallWidth(dc, perm.c_str(), m_style);
        if (permW > 0)
            UiDrawSmall(dc, line2, (int)(line2.right - permW), perm.c_str(), m_style.faint, m_style);

        std::string sdk;
        bool sdkOk = true;
        if (it.sdkChecked) {
            sdkOk = MsSdkIsCompatible(it.sdkVersion);
            sdk = "  /  SDK " + (it.sdkVersion ? SdkVersionText(it.sdkVersion) : std::string("?")) + (sdkOk ? "" : " ×");
        }
        const int leftMax = (int)(line2.right - line2.left) - (permW > 0 ? permW + 16 : 0)
            - (sdk.empty() ? 0 : UiSmallWidth(dc, sdk.c_str(), m_style));
        std::string head = "v" + (it.version.empty() ? std::string("-") : it.version) + (it.devBuild ? " DEV" : "");
        if (!it.author.empty()) head += "  /  " + it.author;
        UiFont(dc, m_style.fontSmall);
        head = UiEllipsize(dc, head.c_str(), leftMax);
        UiFont(dc, 0);
        const int vw = UiDrawSmall(dc, line2, (int)line2.left, head.c_str(), m_style.dim, m_style);
        if (!sdk.empty())
            UiDrawSmall(dc, line2, (int)line2.left + vw, sdk.c_str(), sdkOk ? m_style.dim : m_style.danger, m_style);

        // 3行目：中身の注意（橙。避けたい人が気づけるように）。入りきらない分は「ほか N」にまとめる
        if (!it.contentTags.empty()) {
            const int maxW = (int)(line3.right - line3.left);
            std::string tags = PluginMeta::JoinLabels(it.contentTags);
            if (UiSmallWidth(dc, tags.c_str(), m_style) > maxW) {
                std::string fit;
                for (size_t n = it.contentTags.size(); n-- > 0; ) {
                    const std::vector<std::string> part(it.contentTags.begin(), it.contentTags.begin() + n);
                    fit = PluginMeta::JoinLabels(part) + (n ? "　" : "") + "ほか" + std::to_string(it.contentTags.size() - n);
                    if (UiSmallWidth(dc, fit.c_str(), m_style) <= maxW) break;
                }
                tags = fit;
            }
            UiDrawSmall(dc, line3, (int)line3.left, tags.c_str(), m_style.warn, m_style);
        }

        // 説明：アイコンの下に、折り返した行をスクロール位置から枠に入るぶんだけ描く。
        // 読み込めなかったものは、その理由を先頭の1行として差し込む
        const RECT descBox = DescRect();
        const int maxW = (int)(descBox.right - descBox.left) - kScrollW - 18;
        // 説明は読ませる文の大きさ（本文より小さく、文の量を入れる）。折り返しもこの大きさで測る
        UiFont(dc, m_style.fontText);
        const int dlh = dc->TextHeight ? dc->TextHeight(dc->impl) : lh;
        m_descLineHeight = dlh;
        const int rows = DescRows();

        std::vector<std::string> lines;
        if (!it.valid) lines.push_back(it.reason);
        if (!it.description.empty()) {
            const auto wrapped = UiWrapText(dc, it.description.c_str(), maxW, 64);
            lines.insert(lines.end(), wrapped.begin(), wrapped.end());
        }
        m_descLines = (int)lines.size();

        // 読めなかった理由は先頭の1行。読まない設定に当たっただけなら橙、失敗なら赤
        const bool hasReason = !it.valid;
        for (int k = 0; k < rows; ++k) {
            const int idx = m_descScroll + k;
            if (idx < 0 || idx >= (int)lines.size()) break;
            const int lx = (int)descBox.left + 6, ly = (int)descBox.top + 2 + k * dlh;
            if (hasReason && idx == 0)
                UiDrawTextColored(dc, lines[idx].c_str(), lx, ly, it.blocked ? m_style.warn : m_style.danger);
            else
                dc->DrawText(dc->impl, lines[idx].c_str(), lx, ly);
        }
        UiFont(dc, 0);
        // 説明のスクロール（はみ出している時だけ目立つ）
        UiDrawScrollbar(dc, RECT{ descBox.left, descBox.top + 1, descBox.right - 1, descBox.bottom - 1 },
            kScrollW, m_descScroll, rows, m_descLines, m_style);
        UiDrawScrollFrame(dc, descBox, kScrollW + 1, m_descScroll, rows, m_descLines, m_style);
    }
}
