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

// 文字の縦位置を矩形の中央に合わせる。
// DrawText は y を文字の上端として扱うので、行の高さとの差を半分だけ下げる。
// 行の高さはフォント依存なので TextHeight で問い合わせる（決め打ちしない）。
inline int UiTextTop(const DrawContext* dc, const RECT& box) {
	const int th = dc->TextHeight ? dc->TextHeight(dc->impl) : 0;
	return (int)box.top + ((int)(box.bottom - box.top) - th) / 2;
}

// 文字を矩形の中に縦中央・左寄せで描く（はみ出しはそのまま）。
inline void UiDrawTextIn(const DrawContext* dc, const RECT& box, const char* text, int padX) {
	if (!dc->DrawText || !text) return;
	dc->DrawText(dc->impl, text, (int)box.left + padX, UiTextTop(dc, box));
}

// 枠に収まらない文字を後ろから削って ".." を付ける。
// 一覧では見切れてよい（正式な名前は詳細側で見せる）という方針のための関数。
inline std::string UiEllipsize(const DrawContext* dc, const char* text, int maxW) {
	std::string s = text ? text : "";
	if (!dc->TextWidth || s.empty()) return s;
	if (dc->TextWidth(dc->impl, s.c_str()) <= maxW) return s;

	// 末尾から1文字ずつ削る。UTF-8 は複数バイトなので、継続バイト(10xxxxxx)を
	// 落としてから先頭バイトも落とす（途中で切ると文字が壊れる）。
	while (!s.empty()) {
		while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
		if (!s.empty()) s.pop_back();
		std::string t = s + "..";
		if (dc->TextWidth(dc->impl, t.c_str()) <= maxW) return t;
	}
	return s;
}

// 枠に収めて描く（収まらなければ見切る）
inline void UiDrawTextClipped(const DrawContext* dc, const RECT& box, const char* text, int padX) {
	if (!dc->DrawText || !text) return;
	const int maxW = (int)(box.right - box.left) - padX * 2;
	const std::string s = UiEllipsize(dc, text, maxW);
	dc->DrawText(dc->impl, s.c_str(), (int)box.left + padX, UiTextTop(dc, box));
}

// 枠の中央に描く（ボタンのラベル用）
inline void UiDrawTextCentered(const DrawContext* dc, const RECT& box, const char* text) {
	if (!dc->DrawText || !text) return;
	const int tw = dc->TextWidth ? dc->TextWidth(dc->impl, text) : 0;
	const int x = (int)box.left + ((int)(box.right - box.left) - tw) / 2;
	dc->DrawText(dc->impl, text, x, UiTextTop(dc, box));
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
	UiDrawTextCentered(dc, b.rect, label);
}

// リストの1行（選択・ホバーで背景が変わる）。文字は呼ぶ側が用意する。
inline void UiDrawListRow(const DrawContext* dc, const UiList& l, int i,
	const char* label, const UiStyle& st) {
	const RECT row = l.RowRect(i);
	if (i == l.selected)         dc->FillRect(dc->impl, row, st.selected.r, st.selected.g, st.selected.b, st.selected.a);
	else if (i == l.hoveredRow)  dc->FillRect(dc->impl, row, st.itemHover.r, st.itemHover.g, st.itemHover.b, st.itemHover.a);
	UiDrawTextClipped(dc, row, label, st.padX);
}
