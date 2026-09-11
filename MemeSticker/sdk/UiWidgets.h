//============================================================
// UiWidgets — UI部品の「状態」と「判定」だけを持つ共有ヘッダ
//
//   軽い状態管理は共有ヘッダに置き、ホストもDLLも同じものを使う
//   描画は行わない。呼ぶ側が DrawContext（FillRect/DrawText）で描く
//
//   ランチャー（ホスト）で使った部品を、そのままDLL側でも
//   使える。UIの見た目は呼ぶ側の自由で、ここは「触られたか」だけを答える。
//
//   座標はすべてサーフェス内のローカル座標。
//============================================================
#pragma once
#include <windows.h>
#include <vector>
#include <string>

// 点が矩形の中か（ローカル座標）。ヒットテストと状態更新の両方から使う。
inline bool UiHit(const RECT& r, int x, int y) {
	return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

//------------------------------------------------------------
// ボタン
//   毎フレームUpdateを呼び、戻り値がtrueならクリックされた。
//   「押した瞬間に反応」ではなく「押して離した瞬間に確定」にしている。
//   押している途中で外へ逃がせばキャンセルできる。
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
