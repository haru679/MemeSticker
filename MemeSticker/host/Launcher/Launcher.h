//============================================================
// Launcher — プラグインを操作するホスト側のUI
//
//   ・ロード済みプラグインの一覧を表示する
//   ・選んだプラグインの詳細（作者・バージョン・説明）を見せる
//   ・plugins フォルダの再読み込み（DLLの抜き差しを反映）
//
//   サーフェスは用途ごとに分ける（1枚に詰め込まない）。台帳が持つ
//   移動・重なり順・表示切替をそのまま使えるようにするため。
//
//   描画は DrawContext 経由、当たり判定は onHitTestHost 経由で、
//   どちらもプラグインと同じ窓口を通る（ホストだけの特別扱いをしない）。
//============================================================
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "Placement.h"
#include "UiWidgets.h"
#include "PluginManager.h"

class SurfaceManager;
class InputState;
class AssetManager;
class AudioManager;

class Launcher
{
public:
    // ランチャーのサーフェスを生成する。起動時に1回だけ呼ぶ。
    // cursorX/Y は main が持つカーソル位置への参照（フックで更新される値を読む）。
    void Create(SurfaceManager& surfaces, PluginManager& plugins,
                AssetManager& assets, AudioManager& audio,
                InputState& input, const int& cursorX, const int& cursorY,
                const std::wstring& pluginDir);

    // 毎フレームの状態更新。戻り値は「再描画が必要か」。
    bool Update();

    // 表示/非表示の切り替え（ホットキーから呼ぶ）
    void SetVisible(bool v);
    bool IsVisible() const { return m_visible; }

private:
    void Draw(const DrawContext* dc);          // パネルの中身を描く
    int  HitTest(const HitTestContext* hc);    // 触れる場所だけ 1 を返す
    void RefreshList();                        // プラグイン一覧を取り直す

    SurfaceManager* m_surfaces = nullptr;
    PluginManager*  m_plugins = nullptr;
    AssetManager*   m_assets = nullptr;   // 再読み込みで新しいDLLへ渡す
    AudioManager*   m_audio = nullptr;
    InputState*     m_input = nullptr;
    const int*      m_cursorX = nullptr;
    const int*      m_cursorY = nullptr;
    std::wstring    m_pluginDir;

    int  m_surfaceId = 0;      // ランチャー本体のサーフェス
    bool m_visible = true;
    bool m_dirty = true;       // 表示内容が変わったか（再描画の判定）

    // UI部品（状態だけ持つ。描画は Draw が行う）
    UiStyle  m_style;          // 色の設定（描画ヘルパへ渡す）
    UiList   m_list;
    UiButton m_btnReload;
    UiButton m_btnToggle;      // 選択中プラグインの起動／停止

    std::vector<PluginManager::PluginInfo> m_items;   // 表示中の一覧
};
