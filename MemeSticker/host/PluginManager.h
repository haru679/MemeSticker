#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vector>
#include <string>
#include "Plugin.h"

class SurfaceManager;
class AssetManager;

class PluginManager
{
public:
    // plugins フォルダを走査し、見つかった全 DLL をロードして OnInit まで行う。
    // surfaces は CreateSurface 要求の実体が使う（サーフェス台帳への橋渡し）。
    // assets は LoadImage 要求の実体が使う（画像ロード／GPU化への橋渡し）。
    void LoadAll(const std::wstring& pluginDir, SurfaceManager& surfaces, AssetManager& assets);

    // 全プラグインをロードの逆順でアンロード（所有サーフェス破棄→OnShutdown→FreeLibrary）。
    void UnloadAll();

private:
    // ロード済み1件。self を安定アドレスにするため vector<unique_ptr> ではなく
    // 要素アドレスを固定したいので、下の m_plugins は再確保しない運用にする。
    struct Loaded {
        HMODULE     dll = nullptr;
        IPlugin     plugin = {};
        HostApi     api = {};          // このプラグイン専用の窓口
        SurfaceManager* surfaces = nullptr; // CreateSurface 実体が使う
        AssetManager*   assets = nullptr;   // LoadImage 実体が使う
    };

    // 窓口の実体（C関数）。host トークンから Loaded を復元する。
    static int  ApiCreateSurface(void* host, int pluginSurfaceId, Placement placement);
    static void ApiDestroySurface(void* host, int surfaceId);
    static int  ApiLoadImage(void* host, const char* utf8Path);

    // plugins\ 以下を再帰的に潜り、見つかった *.dll をすべてロードする
    void LoadFolderRecursive(const std::wstring& dir, SurfaceManager& surfaces, AssetManager& assets);

    // 1個ロード
    void LoadOne(const std::wstring& path, SurfaceManager& surfaces, AssetManager& assets);

    std::vector<Loaded*> m_plugins;   // ポインタ保持＝アドレス安定（トークンに使うため）
};