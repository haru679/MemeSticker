//============================================================
// UiWidgets — UI部品の「状態」と「判定」だけを持つ共有ヘッダ
//
//   AnimationPlayer.h / InputState.h と同じ思想：
//     ・軽い状態管理は共有ヘッダに置き、ホストもDLLも同じものを使う
//     ・描画は行わない。呼ぶ側が DrawContext（FillRect/DrawText）で描く
//
//   これにより、ランチャー（ホスト）で使った部品を、そのままDLL側でも
//   使える。UIの見た目は呼ぶ側の自由で、ここは「触られたか」だけを答える。
//
//   座標はすべてサーフェス内のローカル座標。
//============================================================
#pragma once
#include <windows.h>
#include <vector>
#include <string>
#include "Plugin.h"   // DrawContext（描画はこの窓口を通す）

// 点が矩形の中か（ローカル座標）。ヒットテストと状態更新の両方から使う。
inline bool UiHit(const RECT& r, int x, int y) {
	return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

//------------------------------------------------------------
// ボタン
//   毎フレーム Update を呼び、戻り値が true ならクリックされた。
//   「押した瞬間に反応」ではなく「押して離した瞬間に確定」にしている。
//   押している途中で外へ逃がせばキャンセルできる（一般的なボタンの挙動）。
//------------------------------------------------------------
struct UiButton {
	RECT rect = {};
	bool hovered = false;   // カーソルが上にある
	bool pressed = false;   // 自分の上で押し下げられ、まだ離されていない

	// mx,my    … カーソルのローカル座標
	// down     … ボタンが押されている最中か（IsDown）
	// pressed_ … 押した瞬間か（IsPressed）
	// released … 離した瞬間か（IsReleased）
	// 戻り値   … このフレームでクリックが確定したか
	bool Update(int mx, int my, bool down, bool pressed_, bool released) {
		hovered = UiHit(rect, mx, my);

		if (pressed_ && hovered) pressed = true;      // 自分の上で押し始めた
		if (!down && !released)  pressed = false;     // 押していないなら解除

		if (released) {
			bool fire = pressed && hovered;           // 上で押し、上で離した
			pressed = false;
			return fire;
		}
		return false;
	}
};

//------------------------------------------------------------
// 縦リスト
//   等間隔に並んだ項目から1つを選ぶ。項目数と行の高さから矩形を計算する。
//   スクロールは持たない（入り切らない数は今のところ想定しない）。
//------------------------------------------------------------
struct UiList {
	RECT rect = {};            // リスト全体の枠
	int  rowHeight = 28;       // 1行の高さ
	int  count = 0;            // 項目数（呼ぶ側が毎フレーム入れる）
	int  selected = -1;        // 選択中の行（-1=未選択）
	int  hoveredRow = -1;      // カーソルが乗っている行

	// i 行目の矩形（描画にも判定にも使う）
	RECT RowRect(int i) const {
		LONG top = rect.top + (LONG)i * rowHeight;
		return RECT{ rect.left, top, rect.right, top + rowHeight };
	}

	// カーソル位置がどの行か（外なら -1）
	int RowAt(int mx, int my) const {
		if (!UiHit(rect, mx, my)) return -1;
		int i = (my - rect.top) / rowHeight;
		return (i >= 0 && i < count) ? i : -1;
	}

	// 毎フレーム呼ぶ。戻り値は「このフレームで選択が確定した行」（-1=なし）。
	int Update(int mx, int my, bool pressed_) {
		hoveredRow = RowAt(mx, my);
		if (pressed_ && hoveredRow >= 0) {
			selected = hoveredRow;
			return selected;
		}
		return -1;
	}
};

//============================================================
// 描画ヘルパ
//   状態と判定だけでなく、「よくある見た目」もここに置いておく。
//   描画は DrawContext 経由なので、ホストのランチャーでも DLL でも同じ
//   ものが使える（凝ったUIを作りたいDLLは、状態だけ使って自分で描けばよい）。
//
//   色は呼ぶ側が決められるよう UiStyle にまとめてある。
//============================================================

struct UiColor { float r, g, b, a; };

struct UiStyle {
	UiColor panel      { 0.10f, 0.11f, 0.13f, 0.92f };   // パネルの背景
	UiColor item       { 0.22f, 0.24f, 0.28f, 0.95f };   // 通常の項目・ボタン
	UiColor itemHover  { 0.30f, 0.32f, 0.38f, 0.95f };   // カーソルが上にある
	UiColor itemActive { 0.20f, 0.35f, 0.65f, 0.95f };   // 押している最中
	UiColor selected   { 0.25f, 0.45f, 0.85f, 0.90f };   // 選択中の行
	int     padX = 8;                                     // 文字の左余白
};

// 文字を矩形の中に縦中央で描く。
// DrawText は y を文字の上端として扱うので、行の高さとの差を半分だけ下げる。
// 行の高さはフォント依存なので TextHeight で問い合わせる（決め打ちしない）。
inline void UiDrawTextIn(const DrawContext* dc, const RECT& box, const char* text, int padX) {
	if (!dc->DrawText || !text) return;
	const int th = dc->TextHeight ? dc->TextHeight(dc->impl) : 0;
	const int h = (int)(box.bottom - box.top);
	const int y = (int)box.top + (h - th) / 2;
	dc->DrawText(dc->impl, text, (int)box.left + padX, y);
}

// パネル（UIを載せる箱）の背景を塗る
inline void UiDrawPanel(const DrawContext* dc, const RECT& box, const UiStyle& st) {
	dc->FillRect(dc->impl, box, st.panel.r, st.panel.g, st.panel.b, st.panel.a);
}

// ボタン（状態に応じて色が変わる＋文字を中央寄せ）
inline void UiDrawButton(const DrawContext* dc, const UiButton& b, const char* label,
	const UiStyle& st) {
	const UiColor& c = b.pressed ? st.itemActive : (b.hovered ? st.itemHover : st.item);
	dc->FillRect(dc->impl, b.rect, c.r, c.g, c.b, c.a);
	UiDrawTextIn(dc, b.rect, label, st.padX);
}

// リストの1行（選択・ホバーで背景が変わる）。文字は呼ぶ側が用意する。
inline void UiDrawListRow(const DrawContext* dc, const UiList& l, int i,
	const char* label, const UiStyle& st) {
	const RECT row = l.RowRect(i);
	if (i == l.selected)         dc->FillRect(dc->impl, row, st.selected.r, st.selected.g, st.selected.b, st.selected.a);
	else if (i == l.hoveredRow)  dc->FillRect(dc->impl, row, st.itemHover.r, st.itemHover.g, st.itemHover.b, st.itemHover.a);
	UiDrawTextIn(dc, row, label, st.padX);
}
