#include "PluginManager.h"
#include "SurfaceManager.h"

// host トークン = Loaded* 。CreateSurface 実体はここから Loaded を復元し、
// 「どのプラグインが呼んだか」を owner として台帳に記録する。
int PluginManager::ApiCreateSurface(void* host, Placement placement)
{
    Loaded* ld = (Loaded*)host;
    // owner はこの Loaded のアドレス。plugin テーブルと surfaceId(=0 固定運用)も渡す。
    // ※ pluginSurfaceId は「プラグインから見た番号」。今は 1 プラグイン=少数なので
    //   生成順の連番等にしてもよいが、最小では 0 でも動く（OnDraw/OnHitTest で未使用のため）。
    return ld->surfaces->CreateOwned(placement, &ld->plugin, 0, ld);
}

void PluginManager::ApiDestroySurface(void* host, int surfaceId)
{
    Loaded* ld = (Loaded*)host;
    ld->surfaces->Destroy(surfaceId);
}

void PluginManager::LoadOne(const std::wstring& path, SurfaceManager& surfaces)
{
    HMODULE dll = LoadLibraryW(path.c_str());
    if (!dll) { OutputDebugStringW((L"[MemeSticker] LoadLibrary failed: " + path + L"\n").c_str()); return; }

    auto create = (CreatePluginFn)GetProcAddress(dll, MEMESTICKER_ENTRY_NAME);
    if (!create) { OutputDebugStringW(L"[MemeSticker] entry not found\n"); FreeLibrary(dll); return; }

    Loaded* ld = new Loaded();          // アドレス固定のため new（vector 再確保に影響されない）
    ld->dll = dll;
    ld->surfaces = &surfaces;
    if (create(&ld->plugin) != 0) {     // 住所録を埋めてもらう
        OutputDebugStringW(L"[MemeSticker] CreatePlugin failed\n");
        FreeLibrary(dll); delete ld; return;
    }

    // このプラグイン専用の HostApi を組む。host トークン = ld 自身。
    ld->api.host = ld;
    ld->api.CreateSurface = &PluginManager::ApiCreateSurface;
    ld->api.DestroySurface = &PluginManager::ApiDestroySurface;

    // OnInit で窓口を渡す。プラグインはこの中で CreateSurface を呼ぶ。
    if (ld->plugin.OnInit) ld->plugin.OnInit(ld->plugin.self, &ld->api);

    m_plugins.push_back(ld);
}

void PluginManager::LoadAll(const std::wstring& pluginDir, SurfaceManager& surfaces)
{
    std::wstring pattern = pluginDir + L"\\*.dll";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        OutputDebugStringW(L"[MemeSticker] no plugins found\n");
        return;
    }
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        LoadOne(pluginDir + L"\\" + fd.cFileName, surfaces);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

void PluginManager::UnloadAll()
{
    // ロードの逆順で片付ける
    for (auto it = m_plugins.rbegin(); it != m_plugins.rend(); ++it) {
        Loaded* ld = *it;
        // 1) このプラグイン所有のサーフェスを先に全削除（消えた関数を呼ばせない）
        ld->surfaces->DestroyByOwner(ld);
        // 2) OnShutdown
        if (ld->plugin.OnShutdown) ld->plugin.OnShutdown(ld->plugin.self);
        // 3) DLL 解放
        if (ld->dll) FreeLibrary(ld->dll);
        delete ld;
    }
    m_plugins.clear();
}