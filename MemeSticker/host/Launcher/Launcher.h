//============================================================
// Launcher — プラグインを操作するホスト側のUI
//
//   ・ロード済みプラグインの一覧を表示する
//   ・選んだプラグインの詳細（作者・バージョン・説明）を見せる
//   ・plugins フォルダの再読み込み（DLLの抜き差しを反映）
//
//   画面の作りは基盤の画面（ランチャー・キー設定・設定）でそろえる：
//     1段目 … 画面の名前と、別の画面へのボタン（設定・キー設定）と ×
//     2段目 … 一覧への操作（読込失敗も出す・Reload・フォルダを開く）。数は列の見出しの「名前」の横
//     列の見出し・一覧（はみ出したら枠を目立たせ、下にまだあれば「▼」）・枠で囲んだ詳細欄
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
#include <functional>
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
                const int& wheelNotches, const std::wstring& pluginDir);

    // 毎フレームの状態更新。戻り値は「再描画が必要か」。
    bool Update();

    // 一覧を取り直す。ショートカット等、ランチャー以外から状態を変えた後に呼ぶ。
    void Refresh() { RefreshList(); }

    // 設定画面・キー設定画面を開く手段を差す（ヘッダのボタンから呼ぶ）。
    // ランチャーは他の画面を知らない。開き方は main が決める。
    void SetOpenSettings(std::function<void()> fn) { m_openSettings = std::move(fn); }
    void SetOpenHotkeys(std::function<void()> fn)  { m_openHotkeys = std::move(fn); }
    // 「更新…」（版の表示の左）を押した時の処理。zip を選ばせるのは main
    void SetOnUpdate(std::function<void()> fn)     { m_onUpdate = std::move(fn); }

    // 表示/非表示の切り替え（ホットキーから呼ぶ）
    void SetVisible(bool v);
    bool IsVisible() const { return m_visible; }

private:
    void Draw(const DrawContext* dc);          // パネルの中身を描く
    // アイコンを枠に収めて描く（未設定なら既定アイコンで代替）
    void DrawIcon(const DrawContext* dc, const RECT& box, int asset);
    int  HitTest(const HitTestContext* hc);    // 触れる場所だけ 1 を返す
    void RefreshList();                        // プラグイン一覧を取り直す

    SurfaceManager* m_surfaces = nullptr;
    PluginManager*  m_plugins = nullptr;
    AssetManager*   m_assets = nullptr;   // 再読み込みで新しいDLLへ渡す
    AudioManager*   m_audio = nullptr;
    InputState*     m_input = nullptr;
    const int*      m_cursorX = nullptr;
    const int*      m_cursorY = nullptr;
    const int*      m_wheel = nullptr;   // フレーム中に回ったホイール量
    std::wstring    m_pluginDir;
    int             m_defaultIcon = 0;   // アイコン未設定のDLL用（exe隣から読む）

    int  m_surfaceId = 0;      // ランチャー本体のサーフェス
    // 読み込めなかったものも一覧に出すか。既定は出さない
    // （操作できないものが普段の一覧に混ざらないようにする）。
    bool m_showRejected = false;
    bool m_visible = true;
    bool m_dirty = true;       // 表示内容が変わったか（再描画の判定）

    // UI部品（状態だけ持つ。描画は Draw が行う）
    // 行の中のボタン矩形（描画と判定で同じものを使う）
    // 状態は文字で出し（▶ 動作中／■ 停止）、操作は今できる方だけのボタン1つ（停止／起動）
    struct RowRects { RECT vis, icon, name, status, run; };
    RowRects RowLayout(int i) const;
    RECT DescRect() const;     // 詳細の説明欄
    int  DescRows() const;     // 説明欄に入る行数（行の高さは直近に描いた時の実測値）
    LONG ListHotBottom() const;   // 一覧のボタンを押せる下端（「▼」の帯の上）
    void ApplyRowRects();      // 行ボタンの矩形を今のスクロール位置に合わせる
    bool ClearHoverStates();   // ホバー・押下を解除（手前に隠れた時。変化があれば true）

    int      m_lineHeight = 20;   // 直近に描いた時の行の高さ（説明欄の計算に使う）
    int      m_descLineHeight = 18;   // 説明の文字（読ませる文の大きさ）の行の高さ。説明欄の行数に使う
    int      m_descScroll = 0;    // 説明のスクロール位置（行単位）
    int      m_descLines = 0;     // 説明の総行数（スクロールの上限に使う）

    UiStyle  m_style;          // 色の設定（描画ヘルパへ渡す）
    UiList   m_list;
    UiButton m_btnOpenDir;     // plugins フォルダをエクスプローラーで開く
    UiButton m_btnReload;      // ヘッダ右のリロード
    UiButton m_btnShowRejected; // 読み込めなかったものを一覧に出すかの切替
    UiButton m_btnSettings;     // 設定画面を開く
    UiButton m_btnHotkeys;      // キー設定画面を開く
    UiButton m_btnClose;        // ×：ランチャーをしまう（ホットキーと同じ）
    UiButton m_btnUpdate;       // 更新…：新しい版の zip を選ぶ（友達が迷わないよう、版の表示の横に置く）
    UiButton m_btnCredit;       // クレジット：選んだプラグインの credits.txt を開く（ある時だけ）
    std::function<void()> m_openSettings;
    std::function<void()> m_openHotkeys;
    std::function<void()> m_onUpdate;

    // 行ごとのボタン。項目数に合わせて作り直す（押下状態を行ごとに持つため）
    std::vector<UiButton> m_btnVis;     // 表示／非表示のトグル
    std::vector<UiButton> m_btnRun;     // 起動／停止（今できる方）

    std::vector<PluginManager::PluginInfo> m_items;   // 表示中の一覧
};
