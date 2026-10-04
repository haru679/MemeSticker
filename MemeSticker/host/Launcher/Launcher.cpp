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
    const int kIconW   = 26;    // 一覧のアイコン
    const int kNameW   = 330;   // 名前（固定幅・見切る）
    const int kIconBig = 64;    // 詳細のアイコン
    const int kScrollW = 8;     // スクロールバーの幅（枠の右端に重ねる）
    const int kBtnW    = 68;    // 起動／終了
    const int kReloadW = 90;
    const int kOpenDirW = 90;   // plugins フォルダを開く
    const int kRejectW  = 130;  // 読込失敗の表示切替
    const int kKeysW    = 64;   // キー設定画面を開く
    const int kSettingsW = 84;  // 設定画面を開く

    // パネル幅は行の中身から決める（余りが出ないように）
    const int kPanelW = kPad + kVisW + kGap + kIconW + kGap + kNameW + kGap
                      + kStatusW + kGap + kBtnW + kGap + kBtnW + kGap + kScrollW + kPad;

    // 状態を表す記号（画像を使わず文字で示す）
    const char* kMarkRunning = "\xE2\x96\xB6";   // ▶ 動作中
    const char* kMarkStopped = "\xE2\x96\xA0";   // ■ 停止中
    const char* kMarkShown   = "\xE2\x97\x8F";   // ● 表示中
    const char* kMarkHidden  = "\xE2\x97\x8B";   // ○ 非表示

    const int kDetailH = 210;   // 詳細欄（アイコン＋名前/版＋説明3行ぶん）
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
    RECT ShowRejectedRect() {
        RECT r = OpenDirRect();
        return RECT{ r.left - kGap - kRejectW, r.top, r.left - kGap, r.bottom };
    }
    RECT HotkeysRect() {
        RECT r = ShowRejectedRect();
        return RECT{ r.left - kGap - kKeysW, r.top, r.left - kGap, r.bottom };
    }
    RECT SettingsRect() {
        RECT r = HotkeysRect();
        return RECT{ r.left - kGap - kSettingsW, r.top, r.left - kGap, r.bottom };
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
    r.icon   = RECT{ x, row.top, x + kIconW, row.bottom };   x = r.icon.right + kGap;
    r.name   = RECT{ x, row.top, x + kNameW, row.bottom };   x = r.name.right + kGap;
    // 起動状態は Start/Stop の直前に置く（操作とその状態を隣り合わせにする）
    r.status = RECT{ x, row.top, x + kStatusW, row.bottom }; x = r.status.right + kGap;
    r.start  = RECT{ x, row.top, x + kBtnW, row.bottom };    x = r.start.right + kGap;
    r.stop   = RECT{ x, row.top, x + kBtnW, row.bottom };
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

// 説明欄の位置。アイコンの下端と「名前＋版」の2行のうち、低い方から始める。
// 行の高さはフォント依存なので、直近に描いた時の実測値を使う。
RECT Launcher::DescRect() const
{
    const LONG y = DetailTop();
    const int  lh = m_lineHeight;
    const LONG headBottom = y + (kIconBig > lh * 2 ? kIconBig : lh * 2);
    return RECT{ kPad, headBottom + 4, kPanelW - kPad, y + kDetailH };
}

// 行ボタンの矩形を、今のスクロール位置に合わせて入れ直す。
// 描画前にも必ず通す：一覧を作り直した直後は矩形が空なので、
// これを飛ばすとパネルの左上にラベルだけが一瞬現れてしまう。
void Launcher::ApplyRowRects()
{
    for (size_t i = 0; i < m_items.size(); ++i) {
        // 読み込めなかった行は操作できない。矩形を潰して当たらないようにする。
        if (!m_items[i].valid) {
            m_btnVis[i].rect = m_btnStart[i].rect = m_btnStop[i].rect = RECT{ 0, 0, 0, 0 };
            continue;
        }
        const RowRects r = RowLayout((int)i);
        m_btnVis[i].rect   = r.vis;
        m_btnStart[i].rect = r.start;
        m_btnStop[i].rect  = r.stop;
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
    for (auto& b : m_btnVis)   clear(b);
    for (auto& b : m_btnStart) clear(b);
    for (auto& b : m_btnStop)  clear(b);

    if (m_list.hoveredRow != -1) { m_list.hoveredRow = -1; changed = true; }
    return changed;
}

void Launcher::Create(SurfaceManager& surfaces, PluginManager& plugins,
    AssetManager& assets, AudioManager& audio,
    InputState& input, const int& cursorX, const int& cursorY,
    const int& wheelNotches, const std::wstring& pluginDir)
{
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
    m_btnStart.assign(n, UiButton{});
    m_btnStop.assign(n, UiButton{});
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
            const RECT d = DescRect();
            const int rows = m_lineHeight > 0 ? (int)(d.bottom - d.top) / m_lineHeight : 1;
            int maxScroll = m_descLines - rows;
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
    if (pressed && m_list.hoveredRow >= 0) {
        RowRects r = RowLayout(m_list.hoveredRow);
        if (UiHit(r.name, mx, my)) m_list.selected = m_list.hoveredRow;
    }
    if (m_list.selected != prevSel) m_descScroll = 0;   // 別の項目を選んだら先頭から
    if (m_list.selected != prevSel || m_list.hoveredRow != prevHover) changed = true;

    // 行ごとのボタン。見えていない行は枠の外に出るので判定を飛ばす。
    ApplyRowRects();
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (!m_list.RowVisible((int)i)) continue;
        if (!m_items[i].valid) continue;   // 読み込めなかった行は押せない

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

    // 読込失敗の表示切替。普段は正常なものだけを見せ、困った時だけ出す。
    const bool prevRejHover = m_btnShowRejected.hovered;
    if (m_btnShowRejected.Update(mx, my, down, pressed, released)) {
        m_showRejected = !m_showRejected;
        RefreshList();
        return true;   // 一覧を作り直したので、このフレームはここで終える
    }
    if (m_btnShowRejected.hovered != prevRejHover) changed = true;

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

    ApplyRowRects();   // 一覧を作り直した直後でも正しい位置に描く

    const RECT full{ 0, 0, dc->width, dc->height };
    UiDrawPanel(dc, full, m_style);

    char buf[192];

    // 上段：左に件数、右にリロード
    sprintf_s(buf, "Plugins (%d)", (int)m_items.size());
    UiDrawTextIn(dc, HeaderRect(), buf, m_style.padX);
    UiDrawButton(dc, m_btnOpenDir, "Folder", m_style);
    UiDrawButton(dc, m_btnReload, "Reload", m_style);
    UiDrawButton(dc, m_btnShowRejected,
        m_showRejected ? "読込失敗を隠す" : "読込失敗も表示", m_style);
    UiDrawButton(dc, m_btnSettings, "Settings", m_style);
    UiDrawButton(dc, m_btnHotkeys, "Keys", m_style);

    // 一覧：[表示][アイコン] 名前 [状態][起動][終了]。見えている行だけ描く。
    for (int i = 0; i < (int)m_items.size(); ++i) {
        if (!m_list.RowVisible(i)) continue;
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

        // 読み込めなかった行：操作できるものを何も描かず、行も薄くする。
        // 押せる物が無いこと自体で「これは動かない」と分かるようにする。
        if (!it.valid) {
            dc->FillRect(dc->impl, row, m_style.item.r, m_style.item.g,
                m_style.item.b, m_style.item.a * 0.35f);
            UiDrawTextClipped(dc, r.name, it.displayName.c_str(), 4);
            UiDrawTextCentered(dc, r.status, "!");
            continue;
        }

        // 表示トグル（押せるので背景あり）
        UiDrawButton(dc, m_btnVis[i], it.visible ? kMarkShown : kMarkHidden, m_style);

        // アイコン（未設定なら既定のもの）。縦横比を保って枠に収める。
        DrawIcon(dc, r.icon, it.iconAsset);

        // 名前（固定幅。長ければ見切る＝正式な名前は詳細欄で見せる）
        UiDrawTextClipped(dc, r.name, it.displayName.c_str(), 4);

        // 起動状態の印。背景を塗らないことで「押せない表示」と分かるようにする
        UiDrawTextCentered(dc, r.status, it.running ? kMarkRunning : kMarkStopped);

        // 起動／終了。今の状態でできない方は押しても何も起きない
        UiDrawButton(dc, m_btnStart[i], "Start", m_style);
        UiDrawButton(dc, m_btnStop[i], "Stop", m_style);
    }

    // 一覧のスクロールバー（全部見えている時は出ない）
    UiDrawScrollbar(dc, m_list.rect, kScrollW,
        m_list.scroll, m_list.VisibleRows(), m_list.count, m_style);

    // 詳細（選択中のもの）：左に大きいアイコン、右に名前・版・作者・説明
    if (m_list.selected >= 0 && m_list.selected < (int)m_items.size()) {
        const auto& it = m_items[m_list.selected];
        const LONG y  = DetailTop();
        const int  lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
        m_lineHeight = lh;   // 説明欄の位置計算に使う（Update から参照）

        DrawIcon(dc, RECT{ kPad, y, kPad + kIconBig, y + kIconBig }, it.iconAsset);

        // アイコンの右に名前と版。説明はその下に全幅で置く
        //（行の高さはフォント依存なので、実測値から積み上げる）
        const LONG tx = kPad + kIconBig + kGap * 2;
        const RECT line1{ tx, y, kPanelW - kPad, y + lh };
        const RECT line2{ tx, y + lh, kPanelW - kPad, y + lh * 2 };

        const RECT descBox = DescRect();

        // 1行目：正式な名前（一覧では見切れるのでここで全部見せる）
        UiDrawTextClipped(dc, line1, it.displayName.c_str(), 0);

        // 2行目：版と作者
        if (!it.author.empty())
            sprintf_s(buf, "v%s  /  %s",
                it.version.empty() ? "-" : it.version.c_str(), it.author.c_str());
        else
            sprintf_s(buf, "v%s", it.version.empty() ? "-" : it.version.c_str());
        UiDrawTextClipped(dc, line2, buf, 0);

        // 説明：折り返した行を、スクロール位置から枠に入るぶんだけ描く。
        // 読み込めなかったものは、その理由を先頭の1行として差し込む
        {
            const int maxW = (int)(descBox.right - descBox.left);
            const int rows = lh > 0 ? (int)(descBox.bottom - descBox.top) / lh : 1;

            std::vector<std::string> lines;
            if (!it.valid) lines.push_back(it.reason);
            if (!it.description.empty()) {
                const auto wrapped = UiWrapText(dc, it.description.c_str(), maxW, 64);
                lines.insert(lines.end(), wrapped.begin(), wrapped.end());
            }
            m_descLines = (int)lines.size();

            for (int k = 0; k < rows; ++k) {
                const int idx = m_descScroll + k;
                if (idx < 0 || idx >= (int)lines.size()) break;
                dc->DrawText(dc->impl, lines[idx].c_str(),
                    (int)descBox.left, (int)descBox.top + k * lh);
            }
            // 説明のスクロールバー
            UiDrawScrollbar(dc, descBox, kScrollW, m_descScroll, rows, m_descLines, m_style);
        }
    }
}
