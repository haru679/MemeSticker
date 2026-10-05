//============================================================
// StatusPanel — 状態表示（フォーカス・更新と描画の回数・誰が起こしているか）
//
//   既定は非表示。ホットキーで出し入れする。
//   普段はクリックを一切拾わない（見るだけの表示が操作の邪魔をしない）。
//   移動モードの間だけクリックを拾い、基盤のドラッグで動かせる。
//
//   ランチャー・キー設定画面と同じく、ホストが中身を描くサーフェス1枚。
//   描画は DrawContext、判定は onHitTestHost を通す（DLLと同じ窓口）。
//
//   表示内容が変わった時だけ再描画を頼む（Update の戻り値）。
//   今は常時描画なので無くても見た目は変わらないが、ダーティ制御に
//   入った時に「変わったのに描かれない」を起こさないため最初から持つ。
//============================================================
#pragma once
#include <windows.h>
#include <string>
#include <functional>
#include "Plugin.h"
#include "UiWidgets.h"

class SurfaceManager;

class StatusPanel
{
public:
    // プラグインID → 表示名。基盤と「なし」は自分で答えるので、
    // 問い合わせるのは DLL の分だけ。
    using NameLookup = std::function<std::string(int pluginId)>;

    // サーフェスを生成する。起動時に1回だけ呼ぶ。
    void Create(SurfaceManager& surfaces, NameLookup lookup);

    // 毎フレーム。戻り値は再描画が要るか。
    bool Update();

    // 表示の切り替え。出す時は最前面へ（奥に隠れると見えないため）。
    void SetVisible(bool v);
    bool IsVisible() const { return m_visible; }

    // 移動モード（クリックを拾ってドラッグで動かせる）の切り替え。
    // 非表示中にONにしたら表示もONにする（見えない物は動かせない）。
    void SetInteractive(bool v);
    bool IsInteractive() const { return m_interactive; }

    // 1秒ごとの集計を受け取る（毎秒の回数）。変わった時だけ描き直す。
    //   loops   … ループが回った回数（入力で起きた分も含む）
    //   updates … プラグインを1つ以上更新したフレーム数
    //   draws   … 描画（Present）した回数
    //   awake   … ループを回し続けている理由のDLL（無ければ空）
    //   continuousMode … 検証用の常時描画中か
    //   sleep   … 放置でのスリープの設定（"30分" など）
    void SetStats(int loops, int updates, int draws, const std::string& awake, bool continuousMode,
                  const std::string& sleep);

    // スリープに入った・出た。眠る直前に1回だけ描いて「スリープ中」を見せる
    // （眠っている間は描画が止まるので、入る前の数値のまま残らないように）。
    void SetSleeping(bool sleeping);

private:
    void Draw(const DrawContext* dc);
    int  HitTest(const HitTestContext* hc) const;
    std::string FocusText() const;   // "WordShot (id=3)" / "基盤" / "(なし)"

    SurfaceManager* m_surfaces = nullptr;
    NameLookup      m_lookup;

    int  m_surfaceId   = 0;
    bool m_visible     = false;   // 既定では出さない（ホットキーで開く）
    bool m_interactive = false;   // 既定ではクリックを拾わない
    bool m_dirty       = true;

    int  m_lastFocusId = -1;      // 前回見たフォーカス（変化で再描画するため）
    int  m_lineHeight  = 0;       // 直近に描いた時の行の高さ（枠の高さ合わせに使う）

    // 集計（SetStats で受け取る）
    int  m_loops = 0, m_updates = 0, m_draws = 0;
    std::string m_awake;
    bool m_continuousMode = false;
    std::string m_sleep;
    bool m_sleeping = false;

    UiStyle m_style;
};
