#include "PluginManager.h"
#include "Json.h"
#include <fstream>
#include <sstream>
#include "SurfaceManager.h"
#include "AssetManager.h"
#include "AudioManager.h"
#include "FontLibrary.h"
#include "HotkeyManager.h"
#include "Hotkey.h"     // HotkeyDisplayString（表示用の文字）
#include <cstring>     // 版の比較（strcmp）
#include "PlacementResolve.h"
#include "TextInput.h"
#include "ConfigPaths.h"
#include "AnchorSnap.h"
#include <cstdio>

// UTF-8パスを wstring 化し、相対パスなら baseDir 基準で絶対化する。
// baseDir はそのDLLのフォルダ（素材はDLLに同梱＝DLLフォルダ基準で解決）。
// LoadImage / LoadSprite で共通（カレントディレクトリに依存させない）。
static std::wstring ResolveAssetPath(const char* utf8Path, const std::wstring& baseDir)
{
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8Path, -1, nullptr, 0);
    if (len <= 0) return std::wstring();
    std::wstring wpath(len - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8Path, -1, &wpath[0], len);

    // ドライブレター ":" が無ければ相対 → DLLフォルダを前置
    if (wpath.find(L':') == std::wstring::npos) {
        wpath = baseDir + L"\\" + wpath;
    }
    return wpath;
}

// このプラグインが持つサーフェスか。
// 変更系（消す・動かす・掴めるかの切替）は、他人の物を触らせないため。
// 読み取り系（位置・カーソル・最前面か）も揃える。DLLは自分のサーフェスだけを
// 扱う、という線引きを窓口全体で一貫させる（ローカル座標しか見せないのと同じ考え方）。
bool PluginManager::OwnsSurface(const Loaded* ld, int surfaceId)
{
    const SurfaceManager* m = LedgerOf(ld, surfaceId);
    return m && m->PluginIdOf(surfaceId) == ld->pluginId;
}

// サーフェスIDがいる台帳。IDは全部の台帳で通し番号なので、どちらか一方にしか無い
SurfaceManager* PluginManager::LedgerOf(const Loaded* ld, int surfaceId)
{
    if (!ld) return nullptr;
    if (ld->surfaces && ld->surfaces->Contains(surfaceId)) return ld->surfaces;
    if (ld->desktop && ld->desktop->Contains(surfaceId)) return ld->desktop;
    if (ld->fullscreen && ld->fullscreen->Contains(surfaceId)) return ld->fullscreen;
    return nullptr;
}

// host トークン = Loaded* 。CreateSurface 実体はここから Loaded を復元し、
// 「どのプラグインが呼んだか」を owner として台帳に記録する。
int PluginManager::ApiCreateSurface(void* host, int pluginSurfaceId, Placement placement)
{
    Loaded* ld = (Loaded*)host;
    // 採番方式はプラグイン任せ（vector連番/オブジェクトプール等どれでも受ける）。
    // 将来 owner 単位のサーフェス数上限をここで課せる（プラグインの暴走対策）。
    return ld->surfaces->CreateOwned(placement, &ld->plugin, pluginSurfaceId, ld, ld->pluginId);
}

void PluginManager::ApiDestroySurface(void* host, int surfaceId)
{
    Loaded* ld = (Loaded*)host;
    if (!OwnsSurface(ld, surfaceId)) return;   // 他人の物（基盤のランチャー等）は消せない
    LedgerOf(ld, surfaceId)->Destroy(surfaceId);
}

void PluginManager::ApiMoveSurface(void* host, int surfaceId, Placement placement)
{
    Loaded* ld = (Loaded*)host;
    if (!OwnsSurface(ld, surfaceId)) return;
    LedgerOf(ld, surfaceId)->SetPlacement(surfaceId, placement);
}

int PluginManager::ApiGetSurfaceRect(void* host, int surfaceId, Placement* out)
{
    Loaded* ld = (Loaded*)host;
    if (!out || !OwnsSurface(ld, surfaceId)) return 0;
    return LedgerOf(ld, surfaceId)->GetPlacement(surfaceId, *out) ? 1 : 0;
}

// Placement→絶対RECT の変換はホストの責務（DLLに逆変換を書かせない）。
int PluginManager::ApiGetCursorLocal(void* host, int surfaceId, int* lx, int* ly)
{
    Loaded* ld = (Loaded*)host;
    if (!OwnsSurface(ld, surfaceId) || !ld->cursorX || !ld->cursorY) return 0;

    const SurfaceManager* m = LedgerOf(ld, surfaceId);
    Placement pl{};
    if (!m->GetPlacement(surfaceId, pl)) return 0;

    int x = 0, y = 0;
    const bool inside = cursorToLocal(pl, m->MonitorRect(),
                                      *ld->cursorX, *ld->cursorY, x, y);
    if (lx) *lx = x;
    if (ly) *ly = y;
    return inside ? 1 : 0;
}

// このフレームに溜まったホイール回転量。ホストが使い切るまでの間だけ有効。
int PluginManager::ApiGetWheel(void* host)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->wheel) return 0;
    return *ld->wheel;
}

// 台帳の判定をそのまま使うので、ランチャーとDLLが同じ規則で動く。
int PluginManager::ApiIsTopmostAt(void* host, int surfaceId)
{
    Loaded* ld = (Loaded*)host;
    if (!OwnsSurface(ld, surfaceId) || !ld->cursorX || !ld->cursorY) return 0;
    const int x = *ld->cursorX, y = *ld->cursorY;
    const SurfaceManager* ledger = LedgerOf(ld, surfaceId);
    if (ledger == ld->surfaces)
        return (ld->surfaces->TopmostIdAt(x, y) == surfaceId) ? 1 : 0;
    // 疑似フルスクリーン層：手前にオーバーレイ側の物がある所、他のアプリのウィンドウが手前にある所では違う
    if (ledger == ld->fullscreen) {
        if (ld->surfaces && ld->surfaces->TopmostPluginIdAt(x, y) != MEMESTICKER_NO_FOCUS) return 0;
        if (ld->fullscreen->TopmostIdAt(x, y) != surfaceId) return 0;
        const PluginManager* pm = ld->manager;
        if (pm && pm->m_fullVisibleAt && !pm->m_fullVisibleAt(x, y)) return 0;
        return 1;
    }
    // デスクトップ層：手前にオーバーレイ側の物（通常・システムの台帳）がある所、
    // 他のアプリのウィンドウに隠れている所では、自分は最前面ではない
    if (ld->surfaces && ld->surfaces->TopmostPluginIdAt(x, y) != MEMESTICKER_NO_FOCUS) return 0;
    if (ld->desktop->TopmostIdAt(x, y) != surfaceId) return 0;
    const PluginManager* pm = ld->manager;
    if (pm && pm->m_desktopVisibleAt && !pm->m_desktopVisibleAt(x, y)) return 0;
    return 1;
}

// オーバーレイが覆っている範囲。全画面サーフェスの大きさをDLLが決めるのに使う。
void PluginManager::ApiGetScreenSize(void* host, int* w, int* h)
{
    Loaded* ld = (Loaded*)host;
    if (w) *w = 0;
    if (h) *h = 0;
    if (!ld || !ld->surfaces) return;

    const RECT r = ld->surfaces->MonitorRect();
    if (w) *w = (int)(r.right - r.left);
    if (h) *h = (int)(r.bottom - r.top);
}

// 自分から停止を申し出る。単発で終わる種類のDLLが、仕事を終えたら常駐から
// 降りるための窓口。ここでは予約するだけで、実際に止めるのはフレームの切れ目
//（呼び出しの最中に OnShutdown と FreeLibrary を走らせないため）。
void PluginManager::ApiRequestStop(void* host)
{
    Loaded* ld = (Loaded*)host;
    if (!ld) return;

    if (!ld->manager) return;
    for (int id : ld->manager->m_pendingStops) if (id == ld->pluginId) return;
    ld->manager->m_pendingStops.push_back(ld->pluginId);
}

// 読み込んだ画像の元の大きさ。倍率の基準にするため、DLLからも引けるようにする。
int PluginManager::ApiGetImageSize(void* host, int texIndex, int* w, int* h)
{
    Loaded* ld = (Loaded*)host;
    if (w) *w = 0;
    if (h) *h = 0;
    if (!ld || !ld->assets || texIndex <= 0) return 0;

    int tw = 0, th = 0;
    if (!ld->assets->SizeOfGpuId(texIndex, tw, th)) return 0;
    if (tw <= 0 || th <= 0) return 0;

    if (w) *w = tw;
    if (h) *h = th;
    return 1;
}

// 画像のコマ情報。再生位置はDLLが持つので、ここは事実を答えるだけ。
int PluginManager::ApiGetImageFrames(void* host, int texIndex, int* frameCount,
                                     int* delaysMs, int maxDelays)
{
    Loaded* ld = (Loaded*)host;
    if (frameCount) *frameCount = 1;
    if (!ld || !ld->assets || texIndex <= 0) return 0;

    int n = 1;
    std::vector<int> delays;
    if (!ld->assets->FramesOfGpuId(texIndex, n, delays)) return 0;

    if (frameCount) *frameCount = n;
    if (delaysMs && maxDelays > 0) {
        const int count = (int)delays.size() < maxDelays ? (int)delays.size() : maxDelays;
        for (int i = 0; i < count; ++i) delaysMs[i] = delays[i];
    }
    return 1;
}

// 画像ファイルの大きさだけを調べる。ロードも台帳への登録も行わない。
int PluginManager::ApiGetImageFileInfo(void* host, const char* utf8Path, int* w, int* h)
{
    Loaded* ld = (Loaded*)host;
    if (w) *w = 0;
    if (h) *h = 0;
    if (!ld || !utf8Path) return 0;

    const std::wstring wpath = ResolveAssetPath(utf8Path, ld->dllDir);
    if (wpath.empty()) return 0;

    int tw = 0, th = 0;
    if (!AssetManager::QueryImageSize(wpath, tw, th)) return 0;

    if (w) *w = tw;
    if (h) *h = th;
    return 1;
}

// このプラグインのフォルダ。DLLが自前のデータを読み書きするのに要る。
// 相対パスのままだとプロセスのカレントディレクトリ基準になってしまうため。
int PluginManager::ApiGetPluginDir(void* host, char* out, int outSize)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !out || outSize <= 0) return 0;

    const int n = WideCharToMultiByte(CP_UTF8, 0, ld->dllDir.c_str(), -1,
                                      nullptr, 0, nullptr, nullptr);
    if (n <= 0 || n > outSize) return 0;
    WideCharToMultiByte(CP_UTF8, 0, ld->dllDir.c_str(), -1, out, n, nullptr, nullptr);
    return 1;
}

// このプラグインの保存データの置き場所（user\data\<name>）。無ければ作る。
// 配布物（プラグインのフォルダ）と分けておくと、更新・配る・引き継ぐ時に「user を含めるか」だけで済む
int PluginManager::ApiGetDataDir(void* host, char* out, int outSize)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !out || outSize <= 0) return 0;
    const std::wstring& root = ld->manager->m_dataRoot;
    if (root.empty() || ld->name.empty()) return 0;
    // name はフォルダ名になる。区切りや親フォルダを含む物は、置き場所の外へ出られるので断る
    const std::wstring name = ConfigWide(ld->name);
    if (name.empty() || name == L"." || name == L".." || name.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) return 0;

    const size_t cut = root.find_last_of(L"\\/");
    if (cut != std::wstring::npos) CreateDirectoryW(root.substr(0, cut).c_str(), nullptr);   // user
    CreateDirectoryW(root.c_str(), nullptr);                                                   // user\data
    const std::wstring dir = root + L"\\" + name;
    CreateDirectoryW(dir.c_str(), nullptr);
    const DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) return 0;

    const int n = WideCharToMultiByte(CP_UTF8, 0, dir.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0 || n > outSize) return 0;
    WideCharToMultiByte(CP_UTF8, 0, dir.c_str(), -1, out, n, nullptr, nullptr);
    return 1;
}

// ファイル選択の申請。実際にダイアログを出すのはホストのウィンドウ側。
// DLLに出させると、最前面のオーバーレイの裏に隠れる／フックがクリックを
// 横取りする、の2つで操作できなくなる。
int PluginManager::ApiOpenFileDialog(void* host, const char* filter,
                                     char* out, int outSize)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !out || outSize <= 0) return 0;
    if (!ld->manager->m_openFileDialog) return 0;

    std::string path;
    if (!ld->manager->m_openFileDialog(filter ? filter : "", path)) return 0;
    if ((int)path.size() + 1 > outSize) return 0;   // 入らないなら渡さない

    memcpy(out, path.c_str(), path.size() + 1);
    return 1;
}

// カーソルの表示／非表示の申請。実際に消すのはホストのウィンドウ側。
void PluginManager::ApiSetCursorVisible(void* host, int visible)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager) return;
    PluginManager* m = ld->manager;
    if (!m->m_setCursorVisible) return;

    if (visible) {
        if (m->m_cursorHiddenBy != ld->pluginId) return;   // 消した本人だけが戻せる
        m->m_cursorHiddenBy = 0;
        m->m_setCursorVisible(true);
    }
    else {
        m->m_cursorHiddenBy = ld->pluginId;
        m->m_setCursorVisible(false);
    }
}

// マウスボタンの専有。実際に横取りするのはホストのフック（ButtonClaimOwner を見る）
int PluginManager::ApiClaimMouseButton(void* host, int vk, int claim)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager) return 0;
    const int slot = ButtonSlot(vk);
    if (slot < 0) return 0;   // 左ボタンは専有させない（クリックの逃げ道）
    int& owner = ld->manager->m_buttonClaim[slot];
    if (claim) owner = ld->pluginId;
    else if (owner == ld->pluginId) owner = 0;   // 他人の専有は外せない
    return 1;
}

// キーボードの受け取り。自分のサーフェスでだけ頼める。
// キーの宛先（フォーカス）を持ち主に移してから、オーバーレイを前面にする。
int PluginManager::ApiTakeKeyboardFocus(void* host, int surfaceId)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !OwnsSurface(ld, surfaceId)) return 0;
    PluginManager* m = ld->manager;
    if (ld->surfaces) ld->surfaces->SetFocus(ld->pluginId);
    if (!m->m_takeKeyboard) return 0;
    const bool fullscreen = LedgerOf(ld, surfaceId) == ld->fullscreen;
    return m->m_takeKeyboard(fullscreen) ? 1 : 0;
}

int PluginManager::ApiIsKeyboardFocused(void* host)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !ld->manager->m_isKeyboardFocused) return 0;
    return ld->manager->m_isKeyboardFocused() ? 1 : 0;
}

// ゲームパッド。キーと同じく、キーの宛先を持っていて、オーバーレイが前面の時だけ渡す
int PluginManager::ApiGetPad(void* host, int index, MsPadState* out)
{
    if (!out) return 0;
    const unsigned int size = out->size;   // DLL が知っている大きさ。これより後ろは書かない
    MsPadState s{};
    s.size = size;
    int result = 0;
    Loaded* ld = (Loaded*)host;
    if (ld && ld->manager && ld->manager->m_padSource && ld->manager->m_padSource(index, s)) {
        PluginManager* m = ld->manager;
        const bool mine = ld->running && ld->visible && ld->surfaces &&
            ld->surfaces->FocusedPluginId() == ld->pluginId &&
            m->m_isKeyboardFocused && m->m_isKeyboardFocused();
        if (mine) result = 1;
        else { s = MsPadState{}; result = -1; }
    }
    s.size = size;
    const size_t n = size < sizeof(MsPadState) ? size : sizeof(MsPadState);
    memcpy(out, &s, n);
    return result;
}

int PluginManager::ButtonClaimOwner(int vk) const
{
    const int slot = ButtonSlot(vk);
    if (slot < 0 || m_buttonClaim[slot] == 0) return 0;
    for (const Loaded* ld : m_plugins)
        if (ld->pluginId == m_buttonClaim[slot]) return (ld->running && ld->visible) ? ld->pluginId : 0;
    return 0;
}

// 止まったプラグインの専有を外す（外し忘れで右クリックが効かなくなるのを防ぐ）
void PluginManager::ReleaseButtonClaimsOf(int pluginId)
{
    for (int& owner : m_buttonClaim) if (owner == pluginId) owner = 0;
}

// 消した本人が止まったら戻す。消し忘れやクラッシュでカーソルを失わないため。
void PluginManager::RestoreCursorIfOwnedBy(int pluginId)
{
    if (m_cursorHiddenBy != pluginId) return;
    m_cursorHiddenBy = 0;
    if (m_setCursorVisible) m_setCursorVisible(true);
}

//------------------------------------------------------------
// 文字入力の窓口。実際に受けるのはホストのウィンドウ側（TextInput）。
//   持ち主の確認はここで行う。DLLは自分の分しか始められず、読めない。
//------------------------------------------------------------
void PluginManager::ApiBeginTextInput(void* host, int surfaceId, int caretX, int caretY,
                                      int caretH, int allowIme)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !ld->manager->m_textInput) return;

    // 他人のサーフェスでは始めない。キー入力の宛先が自分でない時も始めない
    // （裏で動いているDLLが、ユーザーの打鍵を横取りしないように）。
    if (!OwnsSurface(ld, surfaceId)) return;
    if (ld->surfaces->FocusedPluginId() != ld->pluginId) return;

    ld->manager->m_textInput->Begin(ld->pluginId, surfaceId, caretX, caretY, caretH, allowIme != 0);
}

void PluginManager::ApiEndTextInput(void* host)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !ld->manager->m_textInput) return;
    ld->manager->m_textInput->End(ld->pluginId);
}

int PluginManager::ApiIsTextInputActive(void* host, int surfaceId)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !ld->manager->m_textInput) return 0;
    return ld->manager->m_textInput->IsActive(ld->pluginId, surfaceId) ? 1 : 0;
}

int PluginManager::ApiPollTextEvent(void* host, MsTextEvent* out)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !out || !ld->manager || !ld->manager->m_textInput) return 0;
    return ld->manager->m_textInput->Poll(ld->pluginId, *out) ? 1 : 0;
}

// クリップボードは文字入力の持ち主だけが触れる。
// 常駐しているDLLが、ユーザーの知らない間に中身を覗けないようにするため。
int PluginManager::ApiGetClipboardText(void* host, char* out, int outSize)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !out || outSize <= 0) return 0;
    out[0] = '\0';
    if (!ld->manager || !ld->manager->m_textInput) return 0;
    if (ld->manager->m_textInput->Owner() != ld->pluginId) return 0;
    return ld->manager->m_textInput->GetClipboardUtf8(out, outSize);
}

void PluginManager::ApiSetClipboardText(void* host, const char* utf8)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !utf8 || !ld->manager || !ld->manager->m_textInput) return;
    if (ld->manager->m_textInput->Owner() != ld->pluginId) return;
    ld->manager->m_textInput->SetClipboardUtf8(utf8);
}

int PluginManager::ApiGetCaretBlinkMs(void*)
{
    return TextInput::CaretBlinkMs();
}

//------------------------------------------------------------
// 更新と描画の申請（ダーティ制御への参加。すべて任意）
//------------------------------------------------------------
void PluginManager::ApiRequestUpdateAfter(void* host, int ms)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager) return;
    ld->wake.RequestAfter(ld->manager->NowMs(), ms);
}

void PluginManager::ApiRequestRedraw(void* host)
{
    Loaded* ld = (Loaded*)host;
    if (!ld) return;
    ld->redrawRequested = true;
}

// 今の割り当てを表示用の文字で答える。持ち主は "_host" か name（読込順のIDは見せない）。
int PluginManager::ApiGetHotkeyText(void* host, const char* owner, const char* id, char* out, int outSize)
{
    if (!out || outSize <= 0) return 0;
    out[0] = '\0';
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !owner || !id) return 0;
    const PluginManager* pm = ld->manager;
    if (!pm->m_hotkeys) return 0;

    int ownerId = 0;
    if (std::strcmp(owner, "_host") == 0) ownerId = MEMESTICKER_HOST_PLUGINID;
    else for (const Loaded* p : pm->m_plugins) if (p->name == owner) { ownerId = p->pluginId; break; }
    if (ownerId == 0) return 0;

    for (const HotkeyEntry& e : pm->m_hotkeys->Entries()) {
        if (e.owner != ownerId || e.id != id) continue;
        const std::string s = HotkeyDisplayString(e.combo);
        if (s.empty() || (int)s.size() >= outSize) return 0;   // 割り当て無し・入りきらない
        memcpy(out, s.c_str(), s.size() + 1);
        return 1;
    }
    return 0;
}

// 実行中に足すホットキー。キー設定の一覧へすぐ並べる（NotifyChanged で組み直す）
int PluginManager::ApiAddHotkey(void* host, const char* id, const char* utf8Name, const char* utf8Desc,
    const char* defaultKey, unsigned int flags)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !ld->manager->m_hotkeys || !id || !id[0]) return 0;
    HotkeyEntry e;
    e.owner = ld->pluginId;
    e.id = id;
    e.name = (utf8Name && utf8Name[0]) ? utf8Name : id;
    e.desc = utf8Desc ? utf8Desc : "";
    e.defaultCombo = HotkeyParse(defaultKey ? defaultKey : "");
    e.whileStopped = (flags & MS_HOTKEY_WHILE_STOPPED) != 0;
    e.exclusive = (flags & MS_HOTKEY_EXCLUSIVE) != 0;
    e.deliverOnStart = (flags & MS_HOTKEY_DELIVER_ON_START) != 0;
    e.hideUnassigned = (flags & MS_HOTKEY_HIDE_UNASSIGNED) != 0;
    if (!ld->manager->m_hotkeys->AddDynamic(e)) return 0;
    ld->manager->NotifyChanged();
    return 1;
}

int PluginManager::ApiRemoveHotkey(void* host, const char* id)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !ld->manager->m_hotkeys || !id) return 0;
    if (!ld->manager->m_hotkeys->RemoveDynamic(ld->pluginId, id)) return 0;
    ld->manager->NotifyChanged();
    return 1;
}

int PluginManager::ApiOpenHotkeySettings(void* host, const char* id)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !id || !ld->manager->m_openHotkeySettings) return 0;
    return ld->manager->m_openHotkeySettings(ld->pluginId, id) ? 1 : 0;
}

int PluginManager::ApiOpenSettings(void* host, const char* key)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->manager || !key || !ld->manager->m_openSettings) return 0;
    return ld->manager->m_openSettings(ld->pluginId, key) ? 1 : 0;
}

// 描画の補間に使う割合。固定型で interpolate を立てたものだけ、刻みの途中の位置を返す
float PluginManager::ApiGetUpdateAlpha(void* host)
{
    const Loaded* ld = (const Loaded*)host;
    if (!ld || ld->updateRate <= 0 || !ld->interpolate) return 1.0f;
    return (float)ld->clock.Alpha();
}

// 置き場所の基準を、近い方向に付け替えて返す（画面座標への変換は基盤の仕事）
int PluginManager::ApiSnapPlacement(void* host, Placement in, Placement* out)
{
    const Loaded* ld = (const Loaded*)host;
    if (!ld || !ld->surfaces || !out) return 0;
    *out = ReanchorPlacement(in, ld->surfaces->MonitorRect());
    return 1;
}

// 層の移動。台帳の間で移すだけなので、IDも位置もそのまま（DLLが覚えているIDが使い続けられる）
int PluginManager::ApiSetSurfaceLayer(void* host, int surfaceId, int layer)
{
    Loaded* ld = (Loaded*)host;
    if (!OwnsSurface(ld, surfaceId)) return 0;
    SurfaceManager* to = nullptr;
    if (layer == MS_LAYER_OVERLAY)         to = ld->surfaces;
    else if (layer == MS_LAYER_DESKTOP)    to = ld->desktop;
    else if (layer == MS_LAYER_FULLSCREEN) to = ld->fullscreen;
    if (!to) return 0;                       // 知らない層・その層が無い基盤
    SurfaceManager* from = LedgerOf(ld, surfaceId);
    if (from == to) return 1;                // 既にその層
    return SurfaceManager::Transfer(*from, *to, surfaceId) ? 1 : 0;
}

int PluginManager::ApiGetSurfaceLayer(void* host, int surfaceId)
{
    const Loaded* ld = (const Loaded*)host;
    if (!OwnsSurface(ld, surfaceId)) return -1;
    const SurfaceManager* m = LedgerOf(ld, surfaceId);
    if (m == ld->desktop)    return MS_LAYER_DESKTOP;
    if (m == ld->fullscreen) return MS_LAYER_FULLSCREEN;
    return MS_LAYER_OVERLAY;
}

void PluginManager::ApiSetContinuous(void* host, int on)
{
    Loaded* ld = (Loaded*)host;
    if (!ld) return;
    ld->continuous = (on != 0);
    ld->woken = true;   // 切り替えたフレームで反映する
}

// 自分のサーフェスだけを前に出せる。持ち主の照合は台帳がやる。
void PluginManager::ApiBringToFront(void* host, int surfaceId)
{
    Loaded* ld = (Loaded*)host;
    SurfaceManager* m = LedgerOf(ld, surfaceId);
    if (!m) return;
    m->BringToFront(surfaceId, ld->pluginId);   // 前に出すのは、その層の中で
}

void PluginManager::ApiSetDraggable(void* host, int surfaceId, int draggable)
{
    Loaded* ld = (Loaded*)host;
    if (!OwnsSurface(ld, surfaceId)) return;
    LedgerOf(ld, surfaceId)->SetDraggable(surfaceId, draggable != 0);
}

// 画像ロード窓口の実体。UTF-8パスを受け、AssetManagerでロード→texIndexを返す。
// 相対パスは exe のフォルダ基準で解決する（カレントディレクトリに依存しない）。
int PluginManager::ApiLoadImage(void* host, const char* utf8Path)
{
    Loaded* ld = (Loaded*)host;
    if (!utf8Path || !ld->assets) return 0;
    std::wstring wpath = ResolveAssetPath(utf8Path, ld->dllDir);
    if (wpath.empty()) return 0;
    return ld->assets->LoadTexture(wpath);   // 二重ロード防止も効く
}

// 別の作業で読む版。番号はすぐ返し、読み終わったら頼んだDLLを起こす（OnImagesFinished）
int PluginManager::ApiLoadImageAsync(void* host, const char* utf8Path)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !utf8Path || !ld->assets || !ld->manager) return 0;
    std::wstring wpath = ResolveAssetPath(utf8Path, ld->dllDir);
    if (wpath.empty()) return 0;
    const int gpuId = ld->assets->LoadTextureAsync(wpath);
    if (gpuId > 0 && ld->assets->StateOfGpuId(gpuId) == kAssetLoading) {
        std::vector<ImageWaiter>& ws = ld->manager->m_imageWaiters;
        bool known = false;
        for (const ImageWaiter& w : ws) if (w.gpuId == gpuId && w.pluginId == ld->pluginId) known = true;
        if (!known) ws.push_back(ImageWaiter{ gpuId, ld->pluginId });
    }
    return gpuId;
}

int PluginManager::ApiGetImageState(void* host, int texIndex)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->assets) return kAssetFailed;
    return ld->assets->StateOfGpuId(texIndex);
}

// スプライト版。パス解決は共通ヘルパ（DLLフォルダ基準）、分割して読む。
int PluginManager::ApiLoadSprite(void* host, const char* utf8Path, int cols, int rows)
{
    Loaded* ld = (Loaded*)host;
    if (!utf8Path || !ld->assets) return 0;
    std::wstring wpath = ResolveAssetPath(utf8Path, ld->dllDir);
    if (wpath.empty()) return 0;
    return ld->assets->LoadSpriteTexture(wpath, cols, rows);
}

// フォントのロード窓口。パス解決はDLLフォルダ基準（画像と同じ規則）。空なら基盤の文字のファイル。
int PluginManager::ApiLoadFont(void* host, const char* utf8Path, int px)
{
    Loaded* ld = (Loaded*)host;
    if (!ld || !ld->fonts) return 0;
    std::wstring wpath;
    if (utf8Path && utf8Path[0]) {
        wpath = ResolveAssetPath(utf8Path, ld->dllDir);
        if (wpath.empty()) return 0;
    }
    return ld->fonts->Load(wpath, px);
}

// 音のロード窓口。パス解決はDLLフォルダ基準（画像と同じ規則）。
int PluginManager::ApiLoadSound(void* host, const char* utf8Path)
{
    Loaded* ld = (Loaded*)host;
    if (!utf8Path || !ld->audio) return 0;
    std::wstring wpath = ResolveAssetPath(utf8Path, ld->dllDir);
    if (wpath.empty()) return 0;
    return ld->audio->LoadFromFileW(wpath);
}

void PluginManager::ApiPlayBGM(void* host, int soundHandle)
{
    Loaded* ld = (Loaded*)host;
    if (ld->audio) ld->audio->PlayBGM(soundHandle);
}

void PluginManager::ApiStopBGM(void* host)
{
    Loaded* ld = (Loaded*)host;
    if (ld->audio) ld->audio->StopBGM();
}

void PluginManager::ApiPlaySE(void* host, int soundHandle)
{
    Loaded* ld = (Loaded*)host;
    if (ld->audio) ld->audio->PlaySE(soundHandle, ld->pluginId);   // 持ち主ごとの上限に使う
}

// ワイド文字列を UTF-8 に変換する（ファイル名を name の代替にする時などに使う）。
// 直接 assign すると wchar_t→char のナロー変換になるため、正しく変換する。
static std::string ToUtf8(const std::wstring& w)
{
    if (w.empty()) return std::string();
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &out[0], len, nullptr, nullptr);
    return out;
}

// このDLLの隣にある plugin.json を読む。
// 「plugin.json があるDLLだけをプラグインとして扱う」という判定に使う。
// 依存ライブラリDLLを同梱しても誤ってロードしない、という区分のため。
// plugin.json を読む。戻り値はファイルがあったか（無い＝ただのDLL）。
// parseOk には中身が読めたかを書く（あるのに壊れている、を区別するため）。
static bool ReadPluginJson(const std::wstring& dllPath, Json& out, bool* parseOk = nullptr)
{
    size_t slash = dllPath.find_last_of(L"\\/");
    std::wstring dir = (slash != std::wstring::npos) ? dllPath.substr(0, slash) : L".";
    std::wstring jsonPath = dir + L"\\plugin.json";

    std::ifstream f(jsonPath, std::ios::binary);
    if (!f) return false;                       // 無い＝ただのDLL
    std::stringstream ss;
    ss << f.rdbuf();
    const bool ok = out.Parse(ss.str());        // 壊れていても読めた分は使う
    if (parseOk) *parseOk = ok;
    return true;
}

// 読み込めなかったものを控える。理由はそのまま一覧の詳細に出す。
void PluginManager::AddRejected(const std::wstring& path, const Json& meta, const char* reason,
    bool sdkChecked, unsigned int sdkVersion, bool blocked)
{
    Rejected r;
    r.contentTags = PluginMeta::ReadTags(meta);
    r.blocked = blocked;
    r.path = path;
    r.name = meta.GetString("name");
    r.displayName = meta.GetString("displayName");
    r.author = meta.GetString("author");
    r.version = meta.GetString("version");
    r.sdkChecked = sdkChecked;
    r.sdkVersion = sdkVersion;

    if (r.name.empty()) {
        size_t slash = path.find_last_of(L"\\/");
        std::wstring file = (slash != std::wstring::npos) ? path.substr(slash + 1) : path;
        size_t dot = file.find_last_of(L'.');
        if (dot != std::wstring::npos) file = file.substr(0, dot);
        r.name = ToUtf8(file);
    }
    if (r.displayName.empty()) r.displayName = r.name;
    r.reason = reason ? reason : "";
    m_rejected.push_back(std::move(r));
}

void PluginManager::LoadOne(const std::wstring& path, SurfaceManager& surfaces, AssetManager& assets, AudioManager& audio)
{
    // plugin.json が無いDLLはプラグインとして扱わない（基盤は素通り）。
    // 依存ライブラリを同梱できるようにするための規則なので、一覧にも出さない。
    Json meta;
    bool parseOk = true;
    if (!ReadPluginJson(path, meta, &parseOk)) return;

    // plugin.json はあるのに読めない＝プラグインのつもりで置かれている。
    // 直せば動くので、理由を添えて一覧に出す。
    if (!parseOk) { AddRejected(path, meta, "plugin.json が読めません"); return; }

    // 中身の注意で読み込まない設定なら、DLL を開かずに見送る（中のコードを一度も動かさない）
    {
        const std::string hit = PluginMeta::FirstBlocked(PluginMeta::ReadTags(meta), m_blockedTags);
        if (!hit.empty()) {
            const std::string why = "「" + PluginMeta::Label(hit) + "」を読み込まない設定です（設定の「中身の注意」で変えられます）";
            AddRejected(path, meta, why.c_str(), false, 0, true);
            return;
        }
    }

    HMODULE dll = LoadLibraryW(path.c_str());
    if (!dll) {
        OutputDebugStringW((L"[MemeSticker] LoadLibrary failed: " + path + L"\n").c_str());
        AddRejected(path, meta, "DLLを読み込めません");
        return;
    }

    // 入口を引く前に SDK の版を確かめる。並びがずれたDLLを呼ぶと、別の関数を
    // 実行して落ちる（原因が追いにくい壊れ方をする）ので、読まずに見送る。
    // 読むのは「大きい版が同じで、小さい版が基盤以下」のDLLだけ（MsSdkIsCompatible）。
    auto sdkVersion = (GetSdkVersionFn)GetProcAddress(dll, MEMESTICKER_SDK_NAME);
    const unsigned int dllSdk = sdkVersion ? sdkVersion() : 0;
    if (!sdkVersion || !MsSdkIsCompatible(dllSdk)) {
        OutputDebugStringW((L"[MemeSticker] SDK version mismatch, skipped: " + path + L"\n").c_str());
        FreeLibrary(dll);
        const char* why = !sdkVersion ? "SDK 1.0 より前の作りです（作り直しが要ります）"
            : MsSdkMajor(dllSdk) != MEMESTICKER_SDK_MAJOR ? "SDK の大きい版が違います（作り直しが要ります）"
            : "基盤より新しい SDK で作られています（基盤の更新が要ります）";
        AddRejected(path, meta, why, true, dllSdk);
        return;
    }

    auto create = (CreatePluginFn)GetProcAddress(dll, MEMESTICKER_ENTRY_NAME);
    // 入口が無い＝プラグインとして成立していない。直しようがないので一覧には出さない。
    if (!create) { OutputDebugStringW(L"[MemeSticker] entry not found\n"); FreeLibrary(dll); return; }

    Loaded* ld = new Loaded();          // アドレス固定のため new（vector 再確保に影響されない）
    ld->dll = dll;
    // 開発版の印。これがあるDLLだけ、そのDLLの開発用のキーを読む（無い古いDLLは普通の版）
    ld->devBuild = GetProcAddress(dll, MEMESTICKER_DEV_NAME) != nullptr;
    ld->surfaces = &surfaces;
    ld->desktop = m_desktop;
    ld->fullscreen = m_full;
    ld->assets = &assets;
    ld->audio = &audio;
    ld->manager = this;                 // RequestStop でここへ戻ってくる
    ld->wheel = m_wheel;                // 供給元は SetWheelSource で差す
    ld->fonts = m_fonts;                // 供給元は SetFonts で差す
    ld->cursorX = m_cursorX;            // 供給元は SetCursorSource で差す
    ld->cursorY = m_cursorY;
    // 識別IDを読込順で採番（基盤=1 の次、2から連番）。永続的な指定には name を使う。
    ld->pluginId = m_nextPluginId++;

    // plugin.json のメタ情報を取り込む。name が無ければDLLのファイル名で代用する。
    ld->name        = meta.GetString("name");
    ld->displayName = meta.GetString("displayName");
    ld->author      = meta.GetString("author");
    ld->version     = meta.GetString("version");
    ld->description = meta.GetString("description");
    ld->contentTags = PluginMeta::ReadTags(meta);
    ld->permissions = PluginMeta::ReadPermissions(meta);
    ld->sdkVersion  = dllSdk;
    // defaults。設定画面から変更できるのはこの配下だけ（作者が固定したものを除く）。
    //   autoStart    … 起動時に自動で開始するか
    //   focusOnStart … 起動と同時に操作させたいDLL（ホットキーで呼ぶ単発ものなど）は立てる。
    //                  立てないと、最初の1クリックがフォーカスを取るだけで消費される
    //   keepUpdating … 退避・非表示の間も更新を続けるか（3DSを閉じた時に止まるか動き続けるか）
    {
        int keyCount = 0;
        const DefaultSettingKey* keys = DefaultSettingKeys(keyCount);
        for (int i = 0; i < Loaded::kSettingCount && i < keyCount; ++i)
            ld->settings[i].ReadDefault(meta, keys[i].key, keys[i].fallback);
    }
    // ダーティ制御への参加の段階。作者の申告なので defaults の外に書く
    // （ユーザーが変えると、描き直しを申請しないDLLが描かれなくなるため）。
    ld->policy = ParseUpdatePolicy(meta.GetString("updatePolicy"));
    // 実行FPS。書かなければ時間型（描画の枠ごとに、実際の経過で呼ぶ）。
    // 数値なら固定型（実時間の 1/N 秒ごとに呼び、経過は常に 1000/N ms）
    ld->updateRate = meta.GetInt("updateRate", 0);
    if (ld->updateRate < 0) ld->updateRate = 0;
    if (ld->updateRate > 1000) ld->updateRate = 1000;
    ld->clock.SetRate(ld->updateRate);
    // 描画の補間への参加（任意）。固定型の時だけ意味を持つ
    ld->interpolate = ld->updateRate > 0 && meta.GetBool("interpolate", false);
    if (ld->name.empty()) {
        size_t slash = path.find_last_of(L"\\/");
        std::wstring file = (slash != std::wstring::npos) ? path.substr(slash + 1) : path;
        size_t dot = file.find_last_of(L'.');
        if (dot != std::wstring::npos) file = file.substr(0, dot);
        ld->name = ToUtf8(file);                     // name 未記載時はファイル名で代用
    }
    if (ld->displayName.empty()) ld->displayName = ld->name;

    // ユーザーの差分を当てる。name が確定した後でないとフォルダ名が決まらないのでここで
    LoadSettingOverrides(ld);
    ApplySettings(ld);

    // 同じ name が既にいるなら弾く（後から来た方を採用しない）。
    // name は永続的な識別子なので、重複は作者側の設定ミスとして扱う。
    if (IsLoadedName(ld->name)) {
        OutputDebugStringW((L"[MemeSticker] duplicate plugin name: " + path + L"\n").c_str());
        AddRejected(path, meta, "同じ名前のプラグインが既にあります");
        FreeLibrary(dll); delete ld; return;
    }
    // DLLのフォルダを記録（素材の相対パスはこのフォルダ基準で解決する）
    {
        size_t slash = path.find_last_of(L"\\/");
        ld->dllDir = (slash != std::wstring::npos) ? path.substr(0, slash) : L".";
    }
    // 素材のクレジット（作者が data\credits.txt に書いた物。ランチャーから開く）
    {
        const std::wstring credits = ld->dllDir + L"\\credits.txt";
        const DWORD a = GetFileAttributesW(credits.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) ld->creditsPath = credits;
    }
    // アイコンを読む。DLLフォルダ基準なので、フォルダを記録した後で読む。
    // 無ければ 0 のままで、描く側が基盤の既定アイコンで代替する。
    {
        const std::string icon = meta.GetString("icon");
        if (!icon.empty()) ld->iconPath = ResolveAssetPath(icon.c_str(), ld->dllDir);
        if (!icon.empty() && ld->assets)
            ld->iconAsset = ld->assets->LoadFromFileW(ld->iconPath);
    }
    if (create(&ld->plugin) != 0) {     // 住所録を埋めてもらう
        OutputDebugStringW(L"[MemeSticker] CreatePlugin failed\n");
        FreeLibrary(dll); delete ld; return;
    }

    // このプラグイン専用の HostApi（根っこ）を組む。host トークン = ld 自身。
    // 表は全プラグインで共通なので1つずつ。並びは Plugin.h と同じ順で書く
    //（名前付きで書くので、順番を間違えるとビルドが止まる）。
    static const MsSurfaceApi kSurfaceApi = {
        .size = sizeof(MsSurfaceApi),
        .CreateSurface = &PluginManager::ApiCreateSurface,
        .MoveSurface = &PluginManager::ApiMoveSurface,
        .GetSurfaceRect = &PluginManager::ApiGetSurfaceRect,
        .SetDraggable = &PluginManager::ApiSetDraggable,
        .BringToFront = &PluginManager::ApiBringToFront,
        .DestroySurface = &PluginManager::ApiDestroySurface,
        .GetScreenSize = &PluginManager::ApiGetScreenSize,
        .IsTopmostAt = &PluginManager::ApiIsTopmostAt,
        .SnapPlacement = &PluginManager::ApiSnapPlacement,
        .SetSurfaceLayer = &PluginManager::ApiSetSurfaceLayer,
        .GetSurfaceLayer = &PluginManager::ApiGetSurfaceLayer,
    };
    static const MsInputApi kInputApi = {
        .size = sizeof(MsInputApi),
        .GetCursorLocal = &PluginManager::ApiGetCursorLocal,
        .GetWheel = &PluginManager::ApiGetWheel,
        .SetCursorVisible = &PluginManager::ApiSetCursorVisible,
        .ClaimMouseButton = &PluginManager::ApiClaimMouseButton,
        .TakeKeyboardFocus = &PluginManager::ApiTakeKeyboardFocus,
        .IsKeyboardFocused = &PluginManager::ApiIsKeyboardFocused,
        .GetPad = &PluginManager::ApiGetPad,
    };
    static const MsTextApi kTextApi = {
        .size = sizeof(MsTextApi),
        .BeginTextInput = &PluginManager::ApiBeginTextInput,
        .EndTextInput = &PluginManager::ApiEndTextInput,
        .IsTextInputActive = &PluginManager::ApiIsTextInputActive,
        .PollTextEvent = &PluginManager::ApiPollTextEvent,
        .GetClipboardText = &PluginManager::ApiGetClipboardText,
        .SetClipboardText = &PluginManager::ApiSetClipboardText,
        .GetCaretBlinkMs = &PluginManager::ApiGetCaretBlinkMs,
    };
    static const MsAssetApi kAssetApi = {
        .size = sizeof(MsAssetApi),
        .GetImageSize = &PluginManager::ApiGetImageSize,
        .GetImageFrames = &PluginManager::ApiGetImageFrames,
        .GetImageFileInfo = &PluginManager::ApiGetImageFileInfo,
        .LoadImage = &PluginManager::ApiLoadImage,
        .LoadSprite = &PluginManager::ApiLoadSprite,
        .LoadFont = &PluginManager::ApiLoadFont,
        .LoadImageAsync = &PluginManager::ApiLoadImageAsync,
        .GetImageState = &PluginManager::ApiGetImageState,
    };
    static const MsAudioApi kAudioApi = {
        .size = sizeof(MsAudioApi),
        .LoadSound = &PluginManager::ApiLoadSound,
        .PlayBGM = &PluginManager::ApiPlayBGM,
        .StopBGM = &PluginManager::ApiStopBGM,
        .PlaySE = &PluginManager::ApiPlaySE,
    };
    static const MsTimeApi kTimeApi = {
        .size = sizeof(MsTimeApi),
        .RequestUpdateAfter = &PluginManager::ApiRequestUpdateAfter,
        .RequestRedraw = &PluginManager::ApiRequestRedraw,
        .SetContinuous = &PluginManager::ApiSetContinuous,
        .GetUpdateAlpha = &PluginManager::ApiGetUpdateAlpha,
    };
    static const MsSystemApi kSystemApi = {
        .size = sizeof(MsSystemApi),
        .RequestStop = &PluginManager::ApiRequestStop,
        .OpenFileDialog = &PluginManager::ApiOpenFileDialog,
        .GetPluginDir = &PluginManager::ApiGetPluginDir,
        .GetHotkeyText = &PluginManager::ApiGetHotkeyText,
        .AddHotkey = &PluginManager::ApiAddHotkey,
        .RemoveHotkey = &PluginManager::ApiRemoveHotkey,
        .OpenHotkeySettings = &PluginManager::ApiOpenHotkeySettings,
        .GetDataDir = &PluginManager::ApiGetDataDir,
        .OpenSettings = &PluginManager::ApiOpenSettings,
    };
    ld->api = HostApi{};
    ld->api.size = sizeof(HostApi);
    ld->api.host = ld;
    ld->api.surface = &kSurfaceApi;
    ld->api.input = &kInputApi;
    ld->api.text = &kTextApi;
    ld->api.asset = &kAssetApi;
    ld->api.audio = &kAudioApi;
    ld->api.time = &kTimeApi;
    ld->api.system = &kSystemApi;

    // ホットキーを申告しているプラグインだけ hotkey.json を読む。
    // plugin.json と同じフォルダに置き、ファイルが無ければ何もしない
    // （ファイルの有無でホットキーの有無が分かる＝中身を開かずに済む）。
    // name が確定した後でないと config のファイル名が決まらないのでここで読む。
    // 差分は hotkey.json が無くても読む（実行中に足すホットキーだけを持つDLLもあるため。
    // 読んだ差分は覚えておき、OnInit で足された時に当てる）。
    if (m_hotkeys) {
        m_hotkeys->LoadFromFile(ld->dllDir + L"\\hotkey.json", ld->pluginId, ld->devBuild);
        LoadHotkeyOverrides(ld);
    }

    // OnInit で窓口を渡す。プラグインはこの中で CreateSurface を呼ぶ。
    // autoStart が false なら認識だけして動かさない（ランチャーから起動できる）。
    if (ld->autoStart) {
        if (ld->plugin.OnInit) ld->plugin.OnInit(ld->plugin.self, &ld->api);
        ld->running = true;
        // 最初のフレームで必ず更新・描画する（StartPlugin と同じ）。段階1以上のDLLは
        // 起こされない限り OnUpdate が呼ばれないので、これが無いと、起動時に出した物の
        // GIF の再生（OnUpdate で次のコマの時刻を頼む）が、触るまで始まらない
        ld->woken = true;
        ld->redrawRequested = true;
    }

    m_plugins.push_back(ld);
}

// 1フォルダを走査：中の *.dll をロードし、サブフォルダがあれば潜る（何階層でも）。
// plugins\ 内で好きにフォルダを小分けしても全部拾う。
void PluginManager::LoadFolderRecursive(const std::wstring& dir, SurfaceManager& surfaces, AssetManager& assets, AudioManager& audio)
{
    std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        // "." ".." は自分自身と親なので飛ばす（潜ると無限ループになる）
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;

        std::wstring full = dir + L"\\" + fd.cFileName;

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            // フォルダ → その中へ潜る（再帰）
            LoadFolderRecursive(full, surfaces, assets, audio);
        }
        else {
            // ファイル → 拡張子が .dll のものだけロード（大文字小文字問わず）
            const wchar_t* dot = wcsrchr(fd.cFileName, L'.');
            if (dot && _wcsicmp(dot, L".dll") == 0)
                LoadOne(full, surfaces, assets, audio);
        }
    } while (FindNextFileW(h, &fd));

    FindClose(h);
}

void PluginManager::LoadAll(const std::wstring& pluginDir, SurfaceManager& surfaces, AssetManager& assets, AudioManager& audio)
{
    // plugins\ 以下を丸ごと再帰探索。深さ無制限。
    // 読み込めなかったものの記録は、走査のたびに作り直す
    //（直して置き直せば一覧から消える）。
    m_rejected.clear();

    LoadFolderRecursive(pluginDir, surfaces, assets, audio);
}

PluginFrameState PluginManager::FrameStateOf(const Loaded* ld, bool overlayPaused, long long nowMs) const
{
    PluginFrameState st;
    // 設定画面で「常時描画にする」が選ばれていれば、段階0として扱う
    st.policy = ld->forceContinuous ? UpdatePolicy::Always : ld->policy;
    st.visible = ld->visible && !overlayPaused;
    st.keepUpdating = ld->keepUpdating;
    st.continuous = ld->continuous;
    st.woken = ld->woken;
    st.timerDue = ld->wake.Due(nowMs);
    st.redrawRequested = ld->redrawRequested;
    st.asleep = m_asleep;
    st.fixedRate = ld->updateRate > 0;
    st.interpolate = ld->interpolate;
    return st;
}

PluginManager::FrameResult PluginManager::UpdateAll(long long nowMs, bool overlayPaused, bool forceContinuous)
{
    FrameResult r;
    for (Loaded* ld : m_plugins) {
        if (!ld->running) continue;        // 停止中は動かさない

        const PluginFrameState st = FrameStateOf(ld, overlayPaused, nowMs);
        const PluginFrameDecision d = DecidePluginFrame(st, forceContinuous);

        // 申請はこのフレームで消費する。OnUpdate の中で申請し直せるよう、呼ぶ前に消す。
        // 時刻の申請は、実際に更新した時だけ消す（見えない間の申請は、戻った時に効く）
        ld->woken = false;
        ld->redrawRequested = false;
        if (d.update && st.timerDue) ld->wake.Clear();

        bool stepped = false;   // 固定型が刻みで1回以上進んだか
        if (d.update) {
            // 経過はこのプラグインの前回の更新からの差分。
            // 止まっていた後（退避から戻った・起動直後）は0から始める
            //（止まっている間の時間を、戻った瞬間にまとめて進めない）。
            const bool fresh = ld->lastUpdateMs < 0;
            const double deltaMs = fresh ? 0.0 : (double)(nowMs - ld->lastUpdateMs);
            ld->lastUpdateMs = nowMs;

            if (ld->updateRate > 0 && d.continuous) {
                if (fresh) ld->clock.Reset();   // 止まっていた後は刻みも0から
                // 固定型：実時間を貯めて、刻みの数だけ呼ぶ（0回のことも、2回のこともある）。
                // 経過は常に 1000/N ms。旧来の「1回＝1フレーム」の書き方のまま正しい速さになる
                const int steps = ld->clock.Advance(deltaMs);
                for (int i = 0; i < steps; ++i) {
                    if (ld->plugin.OnUpdate) ld->plugin.OnUpdate(ld->plugin.self, ld->clock.stepMs);
                    ++ld->updateCalls;
                }
                stepped = steps > 0;
                if (stepped) ++r.updated;
            }
            else {
                // 時間型（と、段階1の固定型が入力で起こされた時）：実際の経過で1回
                if (ld->plugin.OnUpdate) ld->plugin.OnUpdate(ld->plugin.self, deltaMs);
                ++ld->updateCalls;
                ++r.updated;
            }
        }
        else if (!st.visible) {
            ld->lastUpdateMs = -1;         // 止まっている。戻った時は0から
        }

        // OnUpdate の中で RequestRedraw された分も拾う。
        // 固定型（補間なし）は、刻みで進んだ時だけ描く
        const bool fixedNoInterp = ld->updateRate > 0 && d.continuous && !ld->interpolate;
        if (d.redraw || (fixedNoInterp && stepped) || (st.visible && ld->redrawRequested)) {
            // そのDLLのサーフェスがいる層だけを描き直す
            if (ld->surfaces && ld->surfaces->HasOwner(ld)) r.redraw = true;
            if (ld->desktop && ld->desktop->HasOwner(ld))   r.redrawDesktop = true;
            if (ld->fullscreen && ld->fullscreen->HasOwner(ld)) r.redrawFull = true;
            ++ld->redrawCalls;
        }
        ld->redrawRequested = false;
    }
    return r;
}

void PluginManager::SetAsleep(bool asleep)
{
    if (asleep == m_asleep) return;
    m_asleep = asleep;
    if (asleep) {
        // 止まるもの：経過を0から始め直す（眠っていた時間をまとめて進めない）
        for (Loaded* ld : m_plugins)
            if (!ld->keepUpdating) ld->lastUpdateMs = -1;
    }
    else {
        // 起きたフレームで、表示中のものを更新・描画する
        for (Loaded* ld : m_plugins)
            if (ld->running) ld->woken = true;
    }
}

long long PluginManager::UpdateCountOf(int pluginId) const
{
    const Loaded* ld = Find(pluginId);
    return ld ? ld->updateCalls : -1;
}

long long PluginManager::RedrawCountOf(int pluginId) const
{
    const Loaded* ld = Find(pluginId);
    return ld ? ld->redrawCalls : -1;
}

void PluginManager::Wake(int pluginId)
{
    for (Loaded* ld : m_plugins)
        if (ld->pluginId == pluginId) { ld->woken = true; return; }
}

void PluginManager::OnImagesFinished(const std::vector<int>& gpuIds)
{
    for (size_t i = 0; i < m_imageWaiters.size();) {
        const ImageWaiter w = m_imageWaiters[i];
        bool done = false;
        for (int id : gpuIds) if (id == w.gpuId) done = true;
        if (!done) { ++i; continue; }
        Wake(w.pluginId);
        m_imageWaiters[i] = m_imageWaiters.back();
        m_imageWaiters.pop_back();
    }
}

bool PluginManager::NeedsEveryFrame(bool overlayPaused, bool forceContinuous) const
{
    for (const Loaded* ld : m_plugins) {
        if (!ld->running) continue;
        if (::NeedsEveryFrame(FrameStateOf(ld, overlayPaused, NowMs()), forceContinuous)) return true;
    }
    return false;
}

bool PluginManager::NeedsPacedUpdate(bool overlayPaused) const
{
    for (const Loaded* ld : m_plugins) {
        if (!ld->running) continue;
        if (::NeedsPacedUpdate(FrameStateOf(ld, overlayPaused, NowMs()))) return true;
    }
    return false;
}

long long PluginManager::NextWakeAt(bool overlayPaused) const
{
    long long at = WakeTimer::kNone;
    for (const Loaded* ld : m_plugins) {
        if (!ld->running || !ld->wake.IsSet()) continue;
        // 見えない間・スリープ中の申請は、動き続けるDLLのものだけ数える
        if ((!ld->visible || overlayPaused || m_asleep) && !ld->keepUpdating) continue;
        if (at == WakeTimer::kNone || ld->wake.at < at) at = ld->wake.at;
    }
    // 固定型で動き続けているものは、次の刻みの時刻に起きる
    for (const Loaded* ld : m_plugins) {
        if (!ld->running || ld->updateRate <= 0) continue;
        if (!::RunsContinuously(FrameStateOf(ld, overlayPaused, NowMs()), false)) continue;
        const long long tick = (ld->lastUpdateMs < 0) ? NowMs() : ld->clock.NextTickAt(ld->lastUpdateMs);
        if (at == WakeTimer::kNone || tick < at) at = tick;
    }
    // 起こされている・描き直しを頼まれているものがあれば、すぐ回す（スリープ中は除く）
    if (!m_asleep)
        for (const Loaded* ld : m_plugins)
            if (ld->running && (ld->woken || ld->redrawRequested)) return NowMs();
    return at;
}

std::vector<PluginManager::AwakeEntry> PluginManager::AwakeList(bool overlayPaused, bool forceContinuous) const
{
    std::vector<AwakeEntry> out;
    if (forceContinuous) { out.push_back({ "全体", "常時描画（検証用）" }); return out; }
    for (const Loaded* ld : m_plugins) {
        if (!ld->running) continue;
        const PluginFrameState st = FrameStateOf(ld, overlayPaused, NowMs());
        std::string why;
        if (ld->updateRate > 0 && ::RunsContinuously(st, false)) {
            char rateBuf[48];
            sprintf_s(rateBuf, ld->interpolate ? "固定%d/s・補間" : "固定%d/s", ld->updateRate);
            why = rateBuf;
        }
        else if (::NeedsEveryFrame(st, false))
            why = ld->continuous ? "常時中" : (ld->forceContinuous ? "常時描画の設定" : "毎フレーム");
        else if (::NeedsPacedUpdate(st)) why = "退避中も更新";
        if (why.empty()) continue;
        out.push_back({ ld->displayName, why });
    }
    return out;
}

// pluginId のDLLにキーを配る。基盤ID/無しは呼ぶ側で処理済みの前提（ここはDLLのみ）。
void PluginManager::DispatchKey(int pluginId, int vk, bool down)
{
    for (Loaded* ld : m_plugins) {
        if (ld->pluginId == pluginId) {
            if (ld->plugin.OnKey) ld->plugin.OnKey(ld->plugin.self, vk, down ? 1 : 0);
            ld->woken = true;   // 受け取った入力を OnUpdate で処理できるように起こす
            return;
        }
    }
}

// 停止：所有サーフェスを片付けて OnShutdown まで。DLL は解放しないので
// 一覧に残り、いつでも起動し直せる（＝認識と動作は別の軸）。
bool PluginManager::StopPlugin(int pluginId)
{
    for (Loaded* ld : m_plugins) {
        if (ld->pluginId != pluginId) continue;
        if (!ld->running) return false;
        RestoreCursorIfOwnedBy(pluginId);
        ReleaseButtonClaimsOf(pluginId);
        ForEachLedger(ld, [ld](SurfaceManager& m) { m.DestroyByOwner(ld); });
        if (ld->surfaces && ld->surfaces->FocusedPluginId() == ld->pluginId)
            ld->surfaces->ClearFocus();
        if (ld->plugin.OnShutdown) ld->plugin.OnShutdown(ld->plugin.self);
        ld->running = false;
        ForgetStashed(pluginId);
        NotifyChanged();
        return true;
    }
    return false;
}

bool PluginManager::StartPlugin(int pluginId)
{
    for (Loaded* ld : m_plugins) {
        if (ld->pluginId != pluginId) continue;
        if (ld->running) return false;
        if (ld->plugin.OnInit) ld->plugin.OnInit(ld->plugin.self, &ld->api);
        ld->running = true;
        ld->visible = true;   // 起動したら見える状態から始める
        // 更新の状態を初めからにする。最初のフレームで必ず更新・描画する
        ld->continuous = false;
        ld->wake.Clear();
        ld->woken = true;
        ld->redrawRequested = true;
        ld->lastUpdateMs = -1;
        // 申告があればフォーカスも渡す。OnInit でサーフェスを作った後に呼ぶ。
        if (ld->focusOnStart && ld->surfaces) ld->surfaces->SetFocus(ld->pluginId);
        NotifyChanged();
        return true;
    }
    return false;
}

bool PluginManager::IsRunning(int pluginId) const
{
    for (const Loaded* ld : m_plugins)
        if (ld->pluginId == pluginId) return ld->running;
    return false;
}

int PluginManager::FindRunningWithFeature(const char* featureName) const
{
    if (!featureName) return 0;
    for (const Loaded* ld : m_plugins) {
        if (!ld->running || !ld->plugin.QueryInterface) continue;   // 古いDLL・口を空にしたDLLは受け持たない
        if (ld->plugin.QueryInterface(ld->plugin.self, featureName)) return ld->pluginId;
    }
    return 0;
}

void PluginManager::BringPluginToFront(int pluginId)
{
    Loaded* ld = Find(pluginId);
    if (!ld) return;
    ForEachLedger(ld, [pluginId](SurfaceManager& m) { m.BringPluginToFront(pluginId); });
}

// 表示／非表示。停止と違って OnShutdown は呼ばず、サーフェスも残す。
// 見えない間は描かない。更新は keepUpdating のDLLだけ続く（3DSを閉じた時と同じ。
// 止まるものは、戻した時に止めた所から続く）。
bool PluginManager::HidePlugin(int pluginId)
{
    for (Loaded* ld : m_plugins) {
        if (ld->pluginId != pluginId) continue;
        if (!ld->visible) return false;
        ForEachLedger(ld, [ld](SurfaceManager& m) { m.SetVisibleByOwner(ld, false); });
        // 見えないものへ入力を送らない
        if (ld->surfaces && ld->surfaces->FocusedPluginId() == ld->pluginId)
            ld->surfaces->ClearFocus();
        ld->visible = false;
        return true;
    }
    return false;
}

bool PluginManager::ShowPlugin(int pluginId)
{
    for (Loaded* ld : m_plugins) {
        if (ld->pluginId != pluginId) continue;
        if (ld->visible) return false;
        ForEachLedger(ld, [ld](SurfaceManager& m) { m.SetVisibleByOwner(ld, true); });
        ld->visible = true;
        ld->woken = true;          // 戻ったフレームで更新・描画する
        ForgetStashed(pluginId);   // 別経路で戻したので退避の記録は捨てる
        return true;
    }
    return false;
}

bool PluginManager::IsPluginVisible(int pluginId) const
{
    for (const Loaded* ld : m_plugins)
        if (ld->pluginId == pluginId) return ld->visible;
    return false;
}

void PluginManager::ForgetStashed(int pluginId)
{
    for (size_t i = 0; i < m_stashed.size(); ++i) {
        if (m_stashed[i] == pluginId) { m_stashed.erase(m_stashed.begin() + i); return; }
    }
}

// 一時退避：非表示にしてフォーカスを外し、履歴に積む。
bool PluginManager::StashPlugin(int pluginId)
{
    if (!HidePlugin(pluginId)) return false;   // 既に非表示なら何もしない
    ForgetStashed(pluginId);                   // 二重に積まない
    m_stashed.push_back(pluginId);
    return true;
}

// 復帰：履歴の最後から順に、まだ戻せるものを探して表示＋フォーカスを返す。
// 途中で停止・アンロードされていたものは捨てながら進む。
bool PluginManager::RestoreLastStashed()
{
    while (!m_stashed.empty()) {
        const int id = m_stashed.back();
        m_stashed.pop_back();

        for (Loaded* ld : m_plugins) {
            if (ld->pluginId != id) continue;
            if (!ld->running) break;           // 停止済み＝復帰対象にしない
            if (ld->visible) break;            // 既に表示されている
            ForEachLedger(ld, [ld](SurfaceManager& m) { m.SetVisibleByOwner(ld, true); });
            if (ld->surfaces) ld->surfaces->SetFocus(id);   // また触る前提なのでフォーカスも返す
            ld->visible = true;
            ld->woken = true;                  // 戻ったフレームで更新・描画する
            return true;
        }
    }
    return false;
}

// 一括退避：表示中で動いている全部をしまう。戻す順は退避の順（最後にしまった物から1つずつ戻せる）
int PluginManager::StashAll()
{
    std::vector<int> ids;
    for (const Loaded* ld : m_plugins)
        if (ld->running && ld->visible) ids.push_back(ld->pluginId);
    int stashed = 0;
    for (int id : ids) if (StashPlugin(id)) ++stashed;
    return stashed;
}

// 一括復帰：退避した全部を表示に戻す。どれを触るかは決まらないので
// フォーカスは触らない（1つだけ出して触るのは RestoreLastStashed の役目）。
int PluginManager::RestoreAllStashed()
{
    int restored = 0;
    for (int id : m_stashed) {
        for (Loaded* ld : m_plugins) {
            if (ld->pluginId != id) continue;
            if (!ld->running || ld->visible) break;   // 停止済み・既に表示は対象外
            ForEachLedger(ld, [ld](SurfaceManager& m) { m.SetVisibleByOwner(ld, true); });
            ld->visible = true;
            ld->woken = true;
            ++restored;
            break;
        }
    }
    m_stashed.clear();
    return restored;
}

std::string PluginManager::DisplayNameOf(int pluginId) const
{
    for (const Loaded* ld : m_plugins)
        if (ld->pluginId == pluginId) return ld->displayName;
    return std::string();
}

std::wstring PluginManager::IconPathOf(int pluginId) const
{
    for (const Loaded* ld : m_plugins)
        if (ld->pluginId == pluginId) return ld->iconPath;
    return std::wstring();
}

std::vector<PluginManager::PluginInfo> PluginManager::ListPlugins(bool includeRejected) const
{
    std::vector<PluginInfo> out;
    out.reserve(m_plugins.size() + (includeRejected ? m_rejected.size() : 0));
    for (const Loaded* ld : m_plugins) {
        PluginInfo info{ ld->pluginId, ld->name, ld->displayName,
            ld->author, ld->version, ld->description, ld->iconAsset,
            ld->running, ld->visible };
        info.sdkChecked = true;
        info.sdkVersion = ld->sdkVersion;
        info.dir = ld->dllDir;
        info.contentTags = ld->contentTags;
        info.permissions = ld->permissions;
        info.creditsPath = ld->creditsPath;
        info.devBuild = ld->devBuild;
        out.push_back(std::move(info));
    }

    // 読み込めなかったものは後ろに続ける。pluginId は 0 で、操作の宛先にならない。
    if (includeRejected) {
        for (const Rejected& r : m_rejected) {
            PluginInfo info{};
            info.pluginId = 0;
            info.name = r.name;
            info.displayName = r.displayName;
            info.author = r.author;
            info.version = r.version;
            info.sdkChecked = r.sdkChecked;
            info.sdkVersion = r.sdkVersion;
            info.iconAsset = 0;
            info.running = false;
            info.visible = false;
            info.valid = false;
            info.reason = r.reason;
            info.contentTags = r.contentTags;
            info.blocked = r.blocked;
            const size_t cut = r.path.find_last_of(L"\\/");
            if (cut != std::wstring::npos) info.dir = r.path.substr(0, cut);
            out.push_back(std::move(info));
        }
    }
    return out;
}

// 1個を安全に片付ける。順序を崩すと「消えた関数を呼ぶ」事故が起きる。
void PluginManager::UnloadOne(Loaded* ld)
{
    if (!ld) return;
    ForgetStashed(ld->pluginId);
    // 0) ホットキーを真っ先に解除する。片付けの途中で発動すると、OnShutdown 済みの
    //    相手や FreeLibrary 後の関数を叩きに行くため、外すのは何よりも先。
    if (m_hotkeys) m_hotkeys->RemoveByOwner(ld->pluginId);
    RestoreCursorIfOwnedBy(ld->pluginId);
    ReleaseButtonClaimsOf(ld->pluginId);
    NotifyChanged();
    // 1) このプラグイン所有のサーフェスを先に全削除（描画・判定の呼び出しを止める）
    ForEachLedger(ld, [ld](SurfaceManager& m) { m.DestroyByOwner(ld); });
    // 2) フォーカスが自分なら外す（消えたDLLへキーを配らない）
    if (ld->surfaces && ld->surfaces->FocusedPluginId() == ld->pluginId)
        ld->surfaces->ClearFocus();
    // 3) OnShutdown（まだDLLは生きているので呼べる）。停止済みなら二重に呼ばない。
    if (ld->running && ld->plugin.OnShutdown) ld->plugin.OnShutdown(ld->plugin.self);
    ld->running = false;
    // 4) DLL 解放
    if (ld->dll) FreeLibrary(ld->dll);
    delete ld;
}

// 発動したホットキーを持ち主のDLLへ渡す。id は hotkey.json のものをそのまま渡し、
// DLL 側が自分で分岐する（境界を渡るのは文字列だけ）。
void PluginManager::DispatchHotkey(int pluginId, const char* id, bool deliverOnStart)
{
    if (!id) return;
    for (Loaded* ld : m_plugins) {
        if (ld->pluginId != pluginId) continue;

        // 停止中なら起動するだけ。単発で終わる種類のDLLは常駐せず、
        // 使う時だけ立ち上げて、終わったら自分で RequestStop する運用になる。
        if (!ld->running) {
            if (!StartPlugin(pluginId)) return;
            if (!deliverOnStart) return;   // 既定は起動だけ（OnInit と二重に効かせない）
        }

        if (ld->plugin.OnHotkey) ld->plugin.OnHotkey(ld->plugin.self, id);
        ld->woken = true;
        return;
    }
}

// 予約された停止をまとめて実行する。フレームの切れ目で呼ぶ。
// 一覧への通知は StopPlugin の中から出るので、ここでは何もしない。
void PluginManager::ProcessPendingStops()
{
    if (m_pendingStops.empty()) return;

    std::vector<int> ids;
    ids.swap(m_pendingStops);       // 停止中にまた積まれても取りこぼさない
    for (int id : ids) StopPlugin(id);
}

void PluginManager::UnloadAll()
{
    // ロードの逆順で、配列から外してから片付ける。
    // 先に全部片付けてから clear すると、2個目以降の片付けで出る通知が
    // 既に delete した要素を指したまま読まれる（解放済みの文字列を読んで落ちる）。
    while (!m_plugins.empty()) {
        Loaded* ld = m_plugins.back();
        m_plugins.pop_back();
        UnloadOne(ld);
    }
}

void PluginManager::ApplyBlockedTags(const std::vector<std::string>& tags, const std::wstring& pluginDir,
    SurfaceManager& surfaces, AssetManager& assets, AudioManager& audio)
{
    m_blockedTags = tags;
    // 新しく当てはまる物を外す（止める時に保存させる）
    for (size_t i = 0; i < m_plugins.size(); ) {
        Loaded* ld = m_plugins[i];
        if (PluginMeta::FirstBlocked(ld->contentTags, m_blockedTags).empty()) { ++i; continue; }
        m_plugins.erase(m_plugins.begin() + i);
        UnloadOne(ld);
    }
    // 走査し直す：当てはまらなくなった物はここで読み込まれ、当てはまる物は理由を添えて並ぶ
    Reload(pluginDir, surfaces, assets, audio);
    NotifyChanged();   // 読み込みも外しも無く、理由だけ変わった時も一覧を取り直させる
}

bool PluginManager::UnloadPlugin(int pluginId)
{
    for (size_t i = 0; i < m_plugins.size(); ++i) {
        if (m_plugins[i]->pluginId != pluginId) continue;
        Loaded* ld = m_plugins[i];
        m_plugins.erase(m_plugins.begin() + i);   // 外してから片付ける（UnloadAll と同じ理由）
        UnloadOne(ld);
        return true;
    }
    return false;
}

bool PluginManager::IsLoadedName(const std::string& name) const
{
    for (const Loaded* ld : m_plugins)
        if (ld->name == name) return true;
    return false;
}

// フォルダを走査して「plugin.json を持つDLL」を列挙する（ロードはしない）。
void PluginManager::ScanFolderRecursive(const std::wstring& dir,
    std::vector<std::pair<std::string, std::wstring>>& out)
{
    std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring full = dir + L"\\" + fd.cFileName;

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            ScanFolderRecursive(full, out);
        }
        else {
            const wchar_t* dot = wcsrchr(fd.cFileName, L'.');
            if (dot && _wcsicmp(dot, L".dll") == 0) {
                Json meta;
                if (!ReadPluginJson(full, meta)) continue;   // plugin.json 無し＝対象外
                std::string name = meta.GetString("name");
                if (name.empty()) {                          // 無ければファイル名で代用
                    std::wstring file = fd.cFileName;
                    size_t d = file.find_last_of(L'.');
                    if (d != std::wstring::npos) file = file.substr(0, d);
                    name = ToUtf8(file);
                }
                out.push_back({ name, full });
            }
        }
    } while (FindNextFileW(h, &fd));

    FindClose(h);
}

// 再走査して増減分だけを反映する。既にロード済みのものには触らない。
void PluginManager::Reload(const std::wstring& pluginDir, SurfaceManager& surfaces,
    AssetManager& assets, AudioManager& audio)
{
    // 読み込めなかったものの記録は、走査のたびに作り直す
    m_rejected.clear();

    // 今フォルダにあるもの（name → パス）
    std::vector<std::pair<std::string, std::wstring>> found;
    ScanFolderRecursive(pluginDir, found);

    // 1) フォルダから消えたものを外す
    for (size_t i = 0; i < m_plugins.size(); ) {
        Loaded* ld = m_plugins[i];
        bool stillThere = false;
        for (const auto& f : found)
            if (f.first == ld->name) { stillThere = true; break; }

        if (stillThere) { ++i; continue; }
        // 配列から外してから片付ける（片付けの途中で出る通知に、
        // これから消すものを見せない）。IDは振り直さない。
        m_plugins.erase(m_plugins.begin() + i);
        UnloadOne(ld);
    }

    // 2) 残っているものは、hotkey.json だけ読み直す（作者がキーの申告を変えた時に、
    //    基盤を再起動しなくても反映する）。実行中に足したキーは残し、ユーザーの変更は保存した分を当て直す
    if (m_hotkeys) {
        for (Loaded* ld : m_plugins) {
            m_hotkeys->RemoveStaticByOwner(ld->pluginId);
            m_hotkeys->LoadFromFile(ld->dllDir + L"\\hotkey.json", ld->pluginId, ld->devBuild);
            LoadHotkeyOverrides(ld);
        }
        NotifyChanged();
    }

    // 3) 新しく増えたものを読む
    for (const auto& f : found) {
        if (IsLoadedName(f.first)) continue;      // 既にいる＝触らない
        LoadOne(f.second, surfaces, assets, audio);
    }
}

// ユーザーのキーの変更差分を当てる（2枚持ちは基盤と同じ）。
// 置き場所は config/<name>/hotkey.json（以前の置き場所も読む）
void PluginManager::LoadHotkeyOverrides(Loaded* ld)
{
    if (!m_hotkeys || m_hotkeyConfigDir.empty()) return;
    m_hotkeys->ApplyOverrides(ConfigHotkeyReadPath(m_hotkeyConfigDir, ConfigWide(ld->name)), ld->pluginId);
}

//------------------------------------------------------------
// 既定値の設定（plugin.json の defaults と、ユーザーの差分）
//------------------------------------------------------------
PluginManager::Loaded* PluginManager::Find(int pluginId)
{
    for (Loaded* ld : m_plugins) if (ld->pluginId == pluginId) return ld;
    return nullptr;
}

const PluginManager::Loaded* PluginManager::Find(int pluginId) const
{
    for (const Loaded* ld : m_plugins) if (ld->pluginId == pluginId) return ld;
    return nullptr;
}

int PluginManager::SettingIndex(const std::string& key)
{
    int n = 0;
    const DefaultSettingKey* keys = DefaultSettingKeys(n);
    for (int i = 0; i < n && i < Loaded::kSettingCount; ++i)
        if (key == keys[i].key) return i;
    return -1;
}

void PluginManager::LoadSettingOverrides(Loaded* ld)
{
    Json config;
    std::string text;
    if (!m_hotkeyConfigDir.empty()
        && ConfigReadText(ConfigFilePath(m_hotkeyConfigDir, ConfigWide(ld->name), L"config.json"), text))
        config.Parse(text);   // 壊れていても読めた分だけ使う

    int n = 0;
    const DefaultSettingKey* keys = DefaultSettingKeys(n);
    for (int i = 0; i < Loaded::kSettingCount && i < n; ++i)
        ld->settings[i].ReadOverride(config, keys[i].key);
}

void PluginManager::ApplySettings(Loaded* ld)
{
    // DefaultSettingKeys の順：autoStart / focusOnStart / keepUpdating / forceContinuous
    ld->autoStart       = ld->settings[0].Effective();
    ld->focusOnStart    = ld->settings[1].Effective();
    ld->keepUpdating    = ld->settings[2].Effective();
    ld->forceContinuous = ld->settings[3].Effective();
}

std::vector<PluginManager::SettingInfo> PluginManager::Settings(int pluginId) const
{
    std::vector<SettingInfo> out;
    const Loaded* ld = Find(pluginId);
    if (!ld) return out;

    int n = 0;
    const DefaultSettingKey* keys = DefaultSettingKeys(n);
    for (int i = 0; i < Loaded::kSettingCount && i < n; ++i) {
        SettingInfo si;
        si.key = keys[i].key;
        si.label = keys[i].label;
        si.note = keys[i].note;
        si.value = ld->settings[i].Effective();
        si.defValue = ld->settings[i].def;
        si.locked = ld->settings[i].locked;
        if (si.locked) si.note = "作者が固定した項目です（変更できません）";

        // 段階0（updatePolicy を書いていない）のプラグインは、元から毎フレーム描く。
        // 「常時描画にする」は意味が無いので、ONのまま触れない表示にする。
        if (si.key == "forceContinuous" && ld->policy == UpdatePolicy::Always) {
            si.value = true;
            si.defValue = true;
            si.locked = true;
            si.note = "このプラグインは描画の最適化に参加していないので、元から毎フレーム描きます";
        }
        out.push_back(si);
    }
    return out;
}

bool PluginManager::SetSetting(int pluginId, const std::string& key, bool value)
{
    Loaded* ld = Find(pluginId);
    const int i = SettingIndex(key);
    if (!ld || i < 0) return false;
    if (!ld->settings[i].Set(value)) return false;   // 作者が固定
    ApplySettings(ld);                               // keepUpdating はこの場で効く
    return true;
}

bool PluginManager::ResetSetting(int pluginId, const std::string& key)
{
    Loaded* ld = Find(pluginId);
    const int i = SettingIndex(key);
    if (!ld || i < 0) return false;
    if (!ld->settings[i].Reset()) return false;
    ApplySettings(ld);
    return true;
}

bool PluginManager::SaveSettings(int pluginId)
{
    Loaded* ld = Find(pluginId);
    if (!ld || m_hotkeyConfigDir.empty()) return false;

    const std::wstring owner = ConfigWide(ld->name);
    const std::wstring path = ConfigFilePath(m_hotkeyConfigDir, owner, L"config.json");
    const std::string text = WriteDefaultOverrides(ld->settings, Loaded::kSettingCount);
    if (text.empty()) {                       // 差分が無い＝既定のまま。ファイルを消す
        DeleteFileW(path.c_str());
        return true;
    }
    ConfigEnsureOwnerDir(m_hotkeyConfigDir, owner);
    return ConfigWriteText(path, text);
}

void PluginManager::ReloadSettings(int pluginId)
{
    Loaded* ld = Find(pluginId);
    if (!ld) return;
    LoadSettingOverrides(ld);
    ApplySettings(ld);
}
