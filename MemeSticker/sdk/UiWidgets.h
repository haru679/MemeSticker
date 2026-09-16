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
#include "Plugin.h"       // DrawContext（描画はこの窓口を通す）
#include "InputState.h"  // CharFromVk（vk→文字。キー入力の解釈はそちらの担当）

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
	int  scroll = 0;           // 先頭に表示する行（スクロール位置）

	// 枠に収まる行数
	int VisibleRows() const {
		return rowHeight > 0 ? (int)(rect.bottom - rect.top) / rowHeight : 0;
	}
	// これ以上スクロールできない位置
	int MaxScroll() const {
		const int m = count - VisibleRows();
		return m > 0 ? m : 0;
	}
	// スクロール量を足す（枠の外へ行き過ぎないよう丸める）
	void ScrollBy(int rows) {
		scroll += rows;
		if (scroll > MaxScroll()) scroll = MaxScroll();
		if (scroll < 0) scroll = 0;
	}
	// i 行目が今見えているか
	bool RowVisible(int i) const {
		return i >= scroll && i < scroll + VisibleRows();
	}
	// i 行目の矩形（スクロール位置を考慮する。描画にも判定にも使う）
	RECT RowRect(int i) const {
		const LONG top = rect.top + (LONG)(i - scroll) * rowHeight;
		return RECT{ rect.left, top, rect.right, top + rowHeight };
	}
	// カーソル位置がどの行か（外なら -1）
	int RowAt(int mx, int my) const {
		if (!UiHit(rect, mx, my)) return -1;
		const int i = scroll + (my - rect.top) / rowHeight;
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

//------------------------------------------------------------
// テキスト入力
//   クリックで焦点が入り、外を押すと外れる。文字はキーから起こして挿入する。
//   キャレットは点滅させない（点滅は再描画を呼び続けるので「変化が無ければ
//   描かない」という作品の方針と合わない。位置が見えれば用は足りる）。
//
//   キャレットは「バイト位置」で持つ。UTF-8は1文字が複数バイトなので、
//   移動と削除は文字単位に丸める（途中で切ると文字が壊れる）。
//   今受けられるのは英数のみ（CharFromVk の範囲）。日本語はIME対応を
//   入れる時に、文字を流し込む窓口を足せばこの構造のまま使える。
//------------------------------------------------------------
struct UiTextField {
	RECT rect = {};
	std::string text;
	bool   hovered = false;
	bool   focused = false;
	size_t caret = 0;          // 挿入位置（バイト）
	int    maxBytes = 64;      // 際限なく伸びないための上限

	// 焦点の出入りだけを扱う。戻り値は状態が変わったか（再描画の判断に使う）。
	bool Update(int mx, int my, bool down, bool pressed_, bool released) {
		const bool hov = UiHit(rect, mx, my);
		const bool changed = (hov != hovered);
		hovered = hov;

		if (pressed_ && hov != focused) {
			focused = hov;
			caret = text.size();
			return true;
		}
		return changed;
	}

	// 継続バイト(10xxxxxx)を跨いで1文字ぶん動かす
	void MoveCaret(int dir) {
		if (dir < 0 && caret > 0) {
			--caret;
			while (caret > 0 && ((unsigned char)text[caret] & 0xC0) == 0x80) --caret;
		}
		else if (dir > 0 && caret < text.size()) {
			++caret;
			while (caret < text.size() && ((unsigned char)text[caret] & 0xC0) == 0x80) ++caret;
		}
	}

	// 文字を挿し込む（IME対応時はここへ流し込めば同じ形で使える）
	void Insert(char c) {
		if ((int)text.size() >= maxBytes) return;
		text.insert(caret, 1, c);
		++caret;
	}

	void Backspace() {
		const size_t end = caret;
		MoveCaret(-1);
		if (caret != end) text.erase(caret, end - caret);
	}

	// 戻り値 true = Enterで確定された。文字以外のキーはここで吸う。
	bool HandleKey(int vk, bool shift) {
		if (!focused) return false;
		switch (vk) {
		case VK_BACK:   Backspace();          return false;
		case VK_LEFT:   MoveCaret(-1);        return false;
		case VK_RIGHT:  MoveCaret(+1);        return false;
		case VK_HOME:   caret = 0;            return false;
		case VK_END:    caret = text.size();  return false;
		case VK_RETURN: focused = false;      return true;
		case VK_ESCAPE: focused = false;      return false;
		default: break;
		}
		const char c = CharFromVk(vk, shift);
		if (c) Insert(c);
		return false;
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

// テキスト入力（焦点で枠色が変わる＋キャレットを細い縦線で描く）
inline void UiDrawTextField(const DrawContext* dc, const UiTextField& f, const UiStyle& st) {
	const UiColor& c = f.focused ? st.itemActive : (f.hovered ? st.itemHover : st.item);
	dc->FillRect(dc->impl, f.rect, c.r, c.g, c.b, c.a);
	UiDrawTextClipped(dc, f.rect, f.text.c_str(), st.padX);

	if (f.focused && dc->TextWidth) {
		const std::string head = f.text.substr(0, f.caret);
		const int x = (int)f.rect.left + st.padX + dc->TextWidth(dc->impl, head.c_str());
		const int top = UiTextTop(dc, f.rect);
		const int h = dc->TextHeight ? dc->TextHeight(dc->impl) : 16;
		dc->FillRect(dc->impl, RECT{ x, top, x + 1, top + h }, 1, 1, 1, 0.9f);
	}
}

// リストの1行（選択・ホバーで背景が変わる）。文字は呼ぶ側が用意する。
inline void UiDrawListRow(const DrawContext* dc, const UiList& l, int i,
	const char* label, const UiStyle& st) {
	const RECT row = l.RowRect(i);
	if (i == l.selected)         dc->FillRect(dc->impl, row, st.selected.r, st.selected.g, st.selected.b, st.selected.a);
	else if (i == l.hoveredRow)  dc->FillRect(dc->impl, row, st.itemHover.r, st.itemHover.g, st.itemHover.b, st.itemHover.a);
	UiDrawTextClipped(dc, row, label, st.padX);
}

// 画像を枠の中に、縦横比を保ったまま最大の大きさで収める。
// 1:1 の画像なら枠にぴったり収まり、それ以外は余った側に均等な余白ができる。
// 「アイコンは正方形推奨。それ以外でも崩れない」を成り立たせるための計算。
inline RECT UiFitRect(const RECT& box, int imgW, int imgH) {
	const int bw = (int)(box.right - box.left);
	const int bh = (int)(box.bottom - box.top);
	if (imgW <= 0 || imgH <= 0 || bw <= 0 || bh <= 0) return box;

	// 枠より画像が横長なら幅を基準に、縦長なら高さを基準にする
	int w = bw, h = (int)((long long)bw * imgH / imgW);
	if (h > bh) { h = bh; w = (int)((long long)bh * imgW / imgH); }

	const int x = (int)box.left + (bw - w) / 2;   // 余りは中央に寄せる
	const int y = (int)box.top + (bh - h) / 2;
	return RECT{ x, y, x + w, y + h };
}

// 文字列を幅に収まるよう複数行へ折り返す。
//   ・日本語は単語の区切りが無いので1文字ずつ送って幅で折る
//   ・英数は語の途中で切ると読みにくいので、直前の空白まで戻して折る
//   ・maxLines を超えた分は最終行に ".." を付けて打ち切る
inline std::vector<std::string> UiWrapText(const DrawContext* dc, const char* text,
	int maxW, int maxLines) {
	std::vector<std::string> lines;
	if (!text || !dc->TextWidth) return lines;

	std::string line;
	size_t lastBreak = std::string::npos;   // 行内で最後に見つけた空白の位置

	for (const char* p = text; *p; ) {
		// UTF-8 の1文字ぶんを取り出す
		const unsigned char c = (unsigned char)*p;
		int len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
		std::string ch(p, p + len);
		p += len;

		if (ch == "\n") {                       // 明示的な改行
			lines.push_back(line);
			line.clear(); lastBreak = std::string::npos;
			if ((int)lines.size() >= maxLines) return lines;
			continue;
		}

		const std::string next = line + ch;
		if (dc->TextWidth(dc->impl, next.c_str()) <= maxW) {
			line = next;
			if (ch == " ") lastBreak = line.size();   // 折り返せる位置を控える
			continue;
		}

		// 収まらない：英数の途中なら直前の空白まで戻す
		if (lastBreak != std::string::npos && lastBreak < line.size()) {
			lines.push_back(line.substr(0, lastBreak - 1));
			line = line.substr(lastBreak) + ch;
		} else {
			lines.push_back(line);
			line = ch;
		}
		lastBreak = std::string::npos;

		if ((int)lines.size() >= maxLines) {
			// 打ち切り：最終行の末尾に ".." を付ける
			std::string& last = lines.back();
			last = UiEllipsize(dc, (last + "..").c_str(), maxW);
			return lines;
		}
	}
	if (!line.empty()) lines.push_back(line);
	return lines;
}

// 折り返して描く。行の高さは TextHeight に合わせる。
inline void UiDrawTextWrapped(const DrawContext* dc, const RECT& box, const char* text,
	int padX) {
	if (!dc->DrawText || !text) return;
	const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
	const int maxW = (int)(box.right - box.left) - padX * 2;
	const int maxLines = lh > 0 ? (int)(box.bottom - box.top) / lh : 1;
	if (maxLines <= 0) return;

	const auto lines = UiWrapText(dc, text, maxW, maxLines);
	for (size_t i = 0; i < lines.size(); ++i)
		dc->DrawText(dc->impl, lines[i].c_str(),
			(int)box.left + padX, (int)box.top + (int)i * lh);
}

// スクロールできることを示す細いバー。枠の右端に重ねて描く。
// total   … 全体の行数
// visible … 枠に入る行数
// scroll  … 今の先頭行
// 全部見えている時は何も描かない（出しっぱなしにしない）。
inline void UiDrawScrollbar(const DrawContext* dc, const RECT& box, int width,
	int scroll, int visible, int total, const UiStyle& st) {
	if (total <= visible || visible <= 0 || width <= 0) return;

	const RECT track{ box.right - width, box.top, box.right, box.bottom };
	dc->FillRect(dc->impl, track, st.item.r, st.item.g, st.item.b, 0.5f);

	// つまみの長さと位置を、見えている割合から出す
	const int h = (int)(track.bottom - track.top);
	int th = h * visible / total;
	if (th < 16) th = 16;                       // 短くなりすぎないようにする
	const int room = h - th;                    // つまみが動ける範囲
	const int maxScroll = total - visible;
	const int ty = (int)track.top + (maxScroll > 0 ? room * scroll / maxScroll : 0);

	const RECT thumb{ track.left, ty, track.right, ty + th };
	dc->FillRect(dc->impl, thumb, st.itemHover.r, st.itemHover.g, st.itemHover.b, 0.95f);
}
