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
#include <cstdint>
#include "Plugin.h"       // DrawContext（描画はこの窓口を通す）
#include "InputState.h"  // CharFromVk（vk→文字。キー入力の解釈はそちらの担当）
#include "Utf8.h"        // 文字単位の操作（テキスト欄のキャレット・字数）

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

// 受け付ける文字の判定（UiTextField::accept に差す）。
// 数値：半角の数字と小数点だけ。
inline bool UiAcceptNumber(uint32_t cp) {
	return (cp >= '0' && cp <= '9') || cp == '.';
}
// ファイル名・フォルダ名：Windows で使えない文字を弾く。
inline bool UiAcceptFileName(uint32_t cp) {
	switch (cp) {
	case '\\': case '/': case ':': case '*': case '?':
	case '"':  case '<': case '>': case '|':
		return false;
	default:
		return cp >= 0x20;
	}
}

//------------------------------------------------------------
// テキスト入力（1行）
//   文字はホストの文字入力（IME含む）から MsTextEvent で1つずつ届く。
//   欄が持つのは文字列と編集の状態だけ。ホストとのやり取りは UiTextInput が行う。
//
//   終わり方は2種類：
//     確定（Commit）  … Enter、欄の外をクリック
//     取り消し（Cancel）… Esc、ホストが入力を終わらせた（DLLの外で何かが起きた）
//   取り消しはフォーカスを取った時の内容に戻す。
//   結果は TakeResult で1回だけ受け取れる（確定した値を反映する等に使う）。
//
//   上限は文字数（コードポイント）で数える。日本語でも英数でも同じ字数。
//   基盤の文字描画が基本多言語面（U+FFFF まで）しか扱えないため、
//   それを超える文字（絵文字・一部の漢字）は受け付けない。
//------------------------------------------------------------
struct UiTextField {
	enum Result { kNone, kCommitted, kCanceled };

	RECT rect = {};
	std::string text;
	bool   hovered = false;
	bool   focused = false;
	size_t caret = 0;                      // 挿入位置（バイト。常に文字の切れ目）
	int    maxChars = 64;                  // 文字数の上限
	bool   allowIme = true;                // IMEを使うか（数値欄などは false）
	bool (*accept)(uint32_t cp) = nullptr; // 受け付ける文字（nullptr=全部）

	// 描画時に控えるキャレットの位置（ローカル座標）。IMEの窓の位置合わせに使う。
	// 描画は const で呼ばれるので mutable。未描画なら caretH=0。
	mutable int caretX = 0, caretY = 0, caretH = 0;

	void Focus() {
		focused = true;
		m_before = text;                   // 取り消した時に戻す内容
		caret = text.size();
	}
	void Commit() {
		if (!focused) return;
		focused = false;
		m_result = kCommitted;
	}
	void Cancel() {
		if (!focused) return;
		text = m_before;
		caret = text.size();
		focused = false;
		m_result = kCanceled;
	}
	// 直近の終わり方を1回だけ返す（読んだら kNone に戻る）
	Result TakeResult() { const Result r = m_result; m_result = kNone; return r; }

	// クリックでの出入り。欄を押したら入り、外を押したら確定して出る。
	// 戻り値は状態が変わったか（再描画の判断に使う）。
	bool Update(int mx, int my, bool down, bool pressed_, bool released) {
		(void)down; (void)released;
		const bool hov = UiHit(rect, mx, my);
		bool changed = (hov != hovered);
		hovered = hov;
		if (pressed_) {
			if (hov && !focused)      { Focus();  changed = true; }
			else if (!hov && focused) { Commit(); changed = true; }
		}
		return changed;
	}

	// ホストから届いた文字・キーを1件反映する。戻り値は内容かキャレットが変わったか。
	bool OnTextEvent(const MsTextEvent& e) {
		if (!focused) return false;
		if (e.type == MS_TEXT_CHAR) return InsertText(e.utf8);

		switch (e.key) {
		case MS_KEY_BACKSPACE: return Backspace();
		case MS_KEY_DELETE:    return DeleteForward();
		case MS_KEY_LEFT:      return MoveCaret(-1);
		case MS_KEY_RIGHT:     return MoveCaret(+1);
		case MS_KEY_HOME:      if (caret == 0) return false; caret = 0; return true;
		case MS_KEY_END:       if (caret == text.size()) return false; caret = text.size(); return true;
		case MS_KEY_ENTER:     Commit(); return true;
		case MS_KEY_ESCAPE:    Cancel(); return true;
		default:               return false;   // Ctrl+英字は選択・貼り付けの区切りで足す
		}
	}

	// UTF-8 の文字列をキャレット位置へ挿し込む（打鍵1文字でも貼り付けでも同じ経路）。
	// 上限・受け付けない文字・扱えない文字は、その文字だけ飛ばす。
	bool InsertText(const char* utf8) {
		if (!utf8) return false;
		int count = Utf8Count(text);
		bool changed = false;
		for (const char* p = utf8; *p; ) {
			int len = 1;
			const uint32_t cp = Utf8Decode(p, len);
			const bool ok = cp != 0 && cp <= 0xFFFF && (!accept || accept(cp));
			if (ok) {
				if (count >= maxChars) break;
				text.insert(caret, p, (size_t)len);
				caret += (size_t)len;
				++count;
				changed = true;
			}
			p += len;
		}
		return changed;
	}

	bool Backspace() {
		if (caret == 0) return false;
		const size_t from = Utf8Prev(text, caret);
		text.erase(from, caret - from);
		caret = from;
		return true;
	}
	bool DeleteForward() {
		if (caret >= text.size()) return false;
		const size_t to = Utf8Next(text, caret);
		text.erase(caret, to - caret);
		return true;
	}
	bool MoveCaret(int dir) {
		const size_t before = caret;
		caret = (dir < 0) ? Utf8Prev(text, caret) : Utf8Next(text, caret);
		return caret != before;
	}

private:
	std::string m_before;          // フォーカスを取った時の内容
	Result      m_result = kNone;
};

//------------------------------------------------------------
// テキスト欄とホストの文字入力をつなぐ（DLLの OnUpdate で毎フレーム呼ぶ）
//   同じサーフェス上の欄をまとめて面倒を見る。フォーカスを持てる欄は1つだけ。
//     ・欄にフォーカスがあればホストに文字入力を頼み、届いた分を流し込む
//     ・欄が確定・取り消しで抜けたら、ホストの文字入力も終える
//     ・ホストが先に終わらせていたら（DLLの外で何か起きた）、欄を取り消しにする
//   欄を1つずつ扱うと、欄Aの「終える」が欄Bの「始める」を消してしまうので、
//   まとめて扱う形にしている。
//   戻り値は再描画が要るか。確定・取り消しの結果は各欄の TakeResult で受け取る。
//------------------------------------------------------------
struct UiTextInput {
	bool active = false;   // ホストに文字入力を頼んでいるか

	bool Pump(const HostApi* api, int surfaceId, UiTextField* const* fields, int count) {
		if (!api || !api->BeginTextInput || !fields) return false;
		bool changed = false;

		// 1) フォーカスは1つだけ。新しく取った欄を優先し、他は確定して外す
		UiTextField* f = nullptr;
		for (int i = 0; i < count; ++i)
			if (fields[i]->focused && fields[i] != m_current) { f = fields[i]; break; }
		if (!f && m_current && m_current->focused) f = m_current;
		for (int i = 0; i < count; ++i)
			if (fields[i] != f && fields[i]->focused) { fields[i]->Commit(); changed = true; }

		// 2) フォーカスのある欄が無ければ、頼んでいた入力を終える
		if (!f) {
			if (active) { api->EndTextInput(api->host); active = false; }
			m_current = nullptr;
			return changed;
		}

		// 3) ホストが先に終わらせていたら取り消し（DLLの外で起きたことは一律で取り消す）
		if (active && f == m_current && !api->IsTextInputActive(api->host, surfaceId)) {
			f->Cancel();
			active = false;
			m_current = nullptr;
			return true;
		}

		// 4) 入力を頼む。キャレットが動けばホストがIMEの窓の位置を合わせ直す
		const int h = f->caretH > 0 ? f->caretH : (int)(f->rect.bottom - f->rect.top);
		const int x = f->caretH > 0 ? f->caretX : (int)f->rect.left;
		const int y = f->caretH > 0 ? f->caretY : (int)f->rect.top;
		api->BeginTextInput(api->host, surfaceId, x, y, h, f->allowIme ? 1 : 0);
		active = true;
		m_current = f;

		// 5) 届いた文字・キーを流し込む。欄が抜けたら残りは捨てる
		MsTextEvent e;
		while (api->PollTextEvent(api->host, &e)) {
			if (f->OnTextEvent(e)) changed = true;
			if (!f->focused) break;
		}
		if (!f->focused) {
			api->EndTextInput(api->host);
			active = false;
			m_current = nullptr;
			changed = true;
		}
		return changed;
	}

private:
	UiTextField* m_current = nullptr;   // 入力を頼んでいる欄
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
		int x = (int)f.rect.left + st.padX + dc->TextWidth(dc->impl, head.c_str());
		if (x > (int)f.rect.right - 1) x = (int)f.rect.right - 1;   // はみ出した分は欄の右端に寄せる
		const int top = UiTextTop(dc, f.rect);
		const int h = dc->TextHeight ? dc->TextHeight(dc->impl) : 16;
		dc->FillRect(dc->impl, RECT{ x, top, x + 1, top + h }, 1, 1, 1, 0.9f);

		// IMEの変換窓をここへ寄せるために控える（UiTextInput が読む）
		f.caretX = x; f.caretY = top; f.caretH = h;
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
