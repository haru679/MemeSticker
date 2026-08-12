#include "PluginManager.h"
#include "SurfaceManager.h"

// host トークン = Loaded* 。CreateSurface 実体はここから Loaded を復元し、
// 「どのプラグインが呼んだか」を owner として台帳に記録する。
int PluginManager::ApiCreateSurface(void* host, int pluginSurfaceId, Placement placement)
{
    Loaded* ld = (Loaded*)host;
    // 採番方式はプラグイン任せ（vector連番/オブジェクトプール等どれでも受ける）。
    // 将来 owner 単位のサーフェス数上限をここで課せる（プラグインの暴走対策）。
    return ld->surfaces->CreateOwned(placement, &ld->plugin, pluginSurfaceId, ld);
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

// 1フォルダを走査：中の *.dll をロードし、サブフォルダがあれば潜る（何階層でも）。
// plugins\ 内で好きにフォルダを小分けしても全部拾う。
void PluginManager::LoadFolderRecursive(const std::wstring& dir, SurfaceManager& surfaces)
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
            LoadFolderRecursive(full, surfaces);
        }
        else {
            // ファイル → 拡張子が .dll のものだけロード（大文字小文字問わず）
            const wchar_t* dot = wcsrchr(fd.cFileName, L'.');
            if (dot && _wcsicmp(dot, L".dll") == 0)
                LoadOne(full, surfaces);
        }
    } while (FindNextFileW(h, &fd));

    FindClose(h);
}

void PluginManager::LoadAll(const std::wstring& pluginDir, SurfaceManager& surfaces)
{
    // plugins\ 以下を丸ごと再帰探索。深さ無制限。
    LoadFolderRecursive(pluginDir, surfaces);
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