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
#include <vector>

class SurfaceManager;

// 状態表示に出す1秒ごとの集計（毎秒の回数）。
//   入力 … 低レベルフックが受けたマウス・キーの数。マウスを動かすと大きく増える
//   全体 … Loop はループが回った回数（入力で起こされた周回を除く。何も起きていなければ0）。
//           Update・Draw は実際に更新・描画した回数（入力がきっかけでも、仕事をしたら数える）
//   フォーカス中 … フォーカス中のプラグインの OnUpdate の回数と、そのプラグインの都合で
//           描いた回数（-1 = プラグインではない）
struct StatusStats
{
	int inputEvents = 0;
	int loops = 0, updates = 0, draws = 0;
	int focusUpdates = -1, focusDraws = -1;
	// ループを回し続けている理由。1件＝名前と理由（「固定60/s」など）
	struct Awake {
		std::string name, why;
		bool operator==(const Awake& o) const { return name == o.name && why == o.why; }
	};
	std::vector<Awake> awake;
	bool continuousMode = false;
	std::string sleep;

	bool operator==(const StatusStats& o) const {
		return inputEvents == o.inputEvents
			&& loops == o.loops && updates == o.updates && draws == o.draws
			&& focusUpdates == o.focusUpdates && focusDraws == o.focusDraws && awake == o.awake
			&& continuousMode == o.continuousMode && sleep == o.sleep;
	}
};

class StatusPanel
{
public:
    // サーフェスを生成する。起動時に1回だけ呼ぶ。置く台帳はシステム台帳（層4）。
    // 状態表示は「基盤が集めた事実を並べる表示板」で、どの台帳に何があるかは知らない。
    // 出す中身（回数・フォーカス等）は、すべて main が集めて渡す。
    void Create(SurfaceManager& ledger);

    // フォーカス中のプラグイン（キー入力の宛先）。main が毎フレーム渡す。
    // 変わった時だけ描き直す。name は DLL の時だけ使う（基盤・なしは自分で書く）
    void SetFocus(int pluginId, const std::string& name);

    int SurfaceId() const { return m_surfaceId; }

    // 毎フレーム。戻り値は再描画が要るか。
    bool Update();

    // 表示の切り替え。出す時は最前面へ（奥に隠れると見えないため）。
    void SetVisible(bool v);
    bool IsVisible() const { return m_visible; }

    // 移動モード（クリックを拾ってドラッグで動かせる）の切り替え。
    // 非表示中にONにしたら表示もONにする（見えない物は動かせない）。
    void SetInteractive(bool v);
    bool IsInteractive() const { return m_interactive; }

    // 1秒ごとの集計を受け取る。変わった時だけ描き直す
    void SetStats(const StatusStats& stats);

    // スリープに入った・出た。眠る直前に1回だけ描いて「スリープ中」を見せる
    // （眠っている間は描画が止まるので、入る前の数値のまま残らないように）。
    void SetSleeping(bool sleeping);

    // 描画の上限の表示（例：「描画 48fps（上限60）」）。変わった時だけ描き直す
    void SetLimit(const std::string& limit);

    // ホイールで Awake の一覧をスクロールするための入力（main が持つ値を読む）。
    // 普段はクリックを素通しにしているので、移動モードの間だけ受け付ける
    void SetInput(const int& cursorX, const int& cursorY, const int& wheelNotches) {
        m_cursorX = &cursorX; m_cursorY = &cursorY; m_wheel = &wheelNotches;
    }

private:
    void Draw(const DrawContext* dc);
    int  HitTest(const HitTestContext* hc) const;
    std::string FocusText() const;   // "WordShot (id=3)" / "基盤" / "(なし)"

    SurfaceManager* m_surfaces = nullptr;
    int             m_focusId = MEMESTICKER_NO_FOCUS;
    std::string     m_focusName;

    int  m_surfaceId   = 0;
    bool m_visible     = false;   // 既定では出さない（ホットキーで開く）
    bool m_interactive = false;   // 既定ではクリックを拾わない
    bool m_dirty       = true;


    int  m_lineHeight  = 0;       // 直近に描いた時の行の高さ（枠の高さ合わせに使う）

    // 集計（SetStats で受け取る）
    StatusStats m_stats;
    bool m_sleeping = false;
    std::string m_limit;

    // Awake の一覧（3行ぶん見せ、それ以上はスクロール）
    int m_awakeScroll = 0;
    const int* m_cursorX = nullptr;
    const int* m_cursorY = nullptr;
    const int* m_wheel = nullptr;

    UiStyle m_style;
};
