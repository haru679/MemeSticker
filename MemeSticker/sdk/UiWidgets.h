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
#include <utility>
#include <cstdio>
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
//   入り切らない時は scroll（先頭に出す行）をずらして見せる。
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
// 長押しで並べ替え（UiList に足して使う）
//   行を holdMs 押し続けると掴み、上下に動かして離すと from 行 → to 行へ移す。
//   待つ間に slopPx 以上動いたら取りやめ（クリック・ホイールと区別する）。
//   掴んだまま枠の上下へ出ると少しずつスクロールする。
//   押したまま止まっていると更新が来ないので、呼ぶ側は WakeAfterMs() 後に起こしてもらう。
//------------------------------------------------------------
struct UiListReorder {
	int  holdMs = 400;
	int  slopPx = 6;
	bool dragging = false;
	int  from = -1;          // 掴んだ行
	int  target = -1;        // 今離したら入る行

	static const int kScrollStepMs = 120;   // 枠の外で1行スクロールする間隔

	// 戻り値：並べ替えが確定したか（outFrom 行 → outTo 行）
	bool Update(UiList& l, int mx, int my, bool down, bool pressed_, bool released,
	            double deltaMs, int& outFrom, int& outTo) {
		if (pressed_) {
			Reset();
			m_row = l.RowAt(mx, my);
			m_px = mx; m_py = my;
			return false;
		}
		if (m_row >= 0 && down && !dragging) {
			const int dx = mx - m_px, dy = my - m_py;
			if (dx > slopPx || -dx > slopPx || dy > slopPx || -dy > slopPx) { m_row = -1; return false; }
			m_heldMs += deltaMs;
			if (m_heldMs >= (double)holdMs) { dragging = true; from = target = m_row; }
		}
		if (dragging && down) {
			m_outside = (my < l.rect.top) ? -1 : (my >= l.rect.bottom ? 1 : 0);
			if (m_outside != 0) {
				m_scrollMs += deltaMs;
				if (m_scrollMs >= (double)kScrollStepMs) { l.ScrollBy(m_outside); m_scrollMs = 0.0; }
			}
			else m_scrollMs = 0.0;
			target = TargetAt(l, my);
			return false;
		}
		if (released || !down) {
			const bool fire = dragging && from >= 0 && target >= 0 && target != from;
			if (fire) { outFrom = from; outTo = target; }
			Reset();
			return fire;
		}
		return false;
	}

	// カーソルの高さ → 入る行（枠の外なら端の見えている行）
	int TargetAt(const UiList& l, int my) const {
		if (l.count <= 0 || l.rowHeight <= 0) return -1;
		int rel = my - (int)l.rect.top;
		const int visibleBottom = l.VisibleRows() * l.rowHeight - 1;
		if (rel < 0) rel = 0;
		if (rel > visibleBottom) rel = visibleBottom;
		int i = l.scroll + rel / l.rowHeight;
		if (i >= l.count) i = l.count - 1;
		if (i < 0) i = 0;
		return i;
	}

	// 次に起こしてほしいまでの時間(ms)。要らなければ -1
	int WakeAfterMs() const {
		if (m_row >= 0 && !dragging) {
			const int rest = holdMs - (int)m_heldMs;
			return rest > 1 ? rest : 1;
		}
		if (dragging && m_outside != 0) {
			const int rest = kScrollStepMs - (int)m_scrollMs;
			return rest > 1 ? rest : 1;
		}
		return -1;
	}

	void Reset() {
		dragging = false; from = target = -1;
		m_row = -1; m_heldMs = 0.0; m_scrollMs = 0.0; m_outside = 0;
	}

private:
	int    m_row = -1;       // 押した行（長押しを待っている）
	int    m_px = 0, m_py = 0;
	double m_heldMs = 0.0;
	double m_scrollMs = 0.0;
	int    m_outside = 0;    // 掴んだまま枠の上(-1)・下(+1)に出ている
};

// 並べ替えの結果を配列に当てる（from の要素を取り出して to に入れ直す）
template <class T>
inline void UiMoveItem(std::vector<T>& v, int from, int to) {
	const int n = (int)v.size();
	if (from < 0 || to < 0 || from >= n || to >= n || from == to) return;
	T x = std::move(v[(size_t)from]);
	v.erase(v.begin() + from);
	v.insert(v.begin() + to, std::move(x));
}

//------------------------------------------------------------
// プルダウン
//   押すと一覧が開き、項目を押すと選んで閉じる。外を押すと選ばずに閉じる。
//   一覧は一時的な物なので、押した瞬間に反応する。
//   開いた一覧は下の部品に重なるため：
//     ・Update は他の部品より先に呼び、consumed ならその押下を他へ渡さない
//     ・UiDrawDropdown はパネルの中で最後に描く
//   limitBottom を入れると、下にはみ出す時は上に開く。
//------------------------------------------------------------
struct UiDropdown {
	RECT rect = {};          // 閉じている時の箱（選んでいる項目を出す）
	int  count = 0;
	int  selected = 0;
	int  rowHeight = 26;
	int  limitBottom = 0;    // 0=見ない
	bool open = false;
	bool hovered = false;
	int  hoveredRow = -1;
	bool consumed = false;   // このフレームの押下を受け取った

	RECT ListRect() const {
		const LONG h = (LONG)count * rowHeight;
		if (limitBottom > 0 && rect.bottom + h > limitBottom && rect.top - h >= 0)
			return RECT{ rect.left, rect.top - h, rect.right, rect.top };
		return RECT{ rect.left, rect.bottom, rect.right, rect.bottom + h };
	}
	RECT RowRect(int i) const {
		const RECT l = ListRect();
		const LONG top = l.top + (LONG)i * rowHeight;
		return RECT{ l.left, top, l.right, top + rowHeight };
	}
	int RowAt(int mx, int my) const {
		const RECT l = ListRect();
		if (!UiHit(l, mx, my) || rowHeight <= 0) return -1;
		const int i = (my - (int)l.top) / rowHeight;
		return (i >= 0 && i < count) ? i : -1;
	}

	// 戻り値：選び直した項目（-1=なし。同じ項目を選んだ時も -1）
	int Update(int mx, int my, bool pressed_) {
		hovered = UiHit(rect, mx, my);
		hoveredRow = open ? RowAt(mx, my) : -1;
		consumed = false;
		if (!pressed_) return -1;
		if (!open) {
			if (hovered && count > 0) { open = true; consumed = true; }
			return -1;
		}
		// 開いている時の押下は、どこを押しても一覧が受け取って閉じる
		consumed = true;
		open = false;
		const int row = hoveredRow;
		hoveredRow = -1;
		if (row < 0 || row == selected) return -1;
		selected = row;
		return row;
	}
	void Close() { open = false; hoveredRow = -1; }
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
// 部分一致の検索（一覧の絞り込み用）
//   大文字小文字・全角半角の英数記号・カタカナとひらがなは同じ文字として扱う。
//   空の検索語はすべてに一致する。
//------------------------------------------------------------
namespace UiSearchDetail
{
	inline uint32_t Fold(uint32_t cp) {
		if (cp >= 0xFF01 && cp <= 0xFF5E) cp -= 0xFEE0;   // 全角 → 半角
		if (cp == 0x3000) cp = ' ';
		if (cp >= 'A' && cp <= 'Z') cp += 'a' - 'A';
		if (cp >= 0x30A1 && cp <= 0x30F6) cp -= 0x60;       // カタカナ → ひらがな
		return cp;
	}
	inline void Decode(const char* s, std::vector<uint32_t>& out) {
		out.clear();
		if (!s) return;
		for (const char* p = s; *p; ) {
			int len = 1;
			const uint32_t cp = Utf8Decode(p, len);
			p += len;
			if (cp != 0) out.push_back(Fold(cp));
		}
	}
}

inline bool UiTextContains(const char* text, const char* query) {
	std::vector<uint32_t> t, q;
	UiSearchDetail::Decode(query, q);
	if (q.empty()) return true;
	UiSearchDetail::Decode(text, t);
	if (q.size() > t.size()) return false;
	for (size_t i = 0; i + q.size() <= t.size(); ++i) {
		size_t k = 0;
		while (k < q.size() && t[i + k] == q[k]) ++k;
		if (k == q.size()) return true;
	}
	return false;
}

//------------------------------------------------------------
// 検索の書き方（一覧の絞り込み用。JEI・Controlling の書き方に寄せた）
//   語        … 名前に含む
//   @語       … 持ち主（プラグインの名前）に含む
//   #語       … キーに含む（"Ctrl+Alt+M" なら #m・#alt+m など）
//   空白で区切ると「かつ」、| で区切ると「または」。語の頭に - を付けると「除く」
//   例：「@data #f」… DataDiver の、キーに F を含む物 ／「端末 | お店」… どちらか（画面では and・or・not と書く）
//   全角の記号・空白も同じに扱う。記号だけの語（打ちかけの "@" など）は無視する。
//   語の一致は UiTextContains（大文字小文字・全角半角・かなカナを区別しない）。
//------------------------------------------------------------
struct UiQueryTerm {
	char        field = 'n';     // 'n' = 名前 / 'g' = 持ち主 / 'k' = キー
	bool        exclude = false;
	std::string word;
};

struct UiQuery {
	std::vector<std::vector<UiQueryTerm>> anyOf;   // 「または」で並べた、「かつ」の組

	bool Empty() const { return anyOf.empty(); }

	static UiQuery Parse(const char* s) {
		UiQuery q;
		std::vector<UiQueryTerm> group;
		std::string word;
		auto flushWord = [&]() {
			UiQueryTerm t;
			size_t i = 0;
			// 頭の記号（- と @・# は、どちらの順でも付けられる）
			for (int k = 0; k < 2 && i < word.size(); ++k) {
				int len = 1;
				const uint32_t cp = UiSearchDetail::Fold(Utf8Decode(word.c_str() + i, len));
				if (cp == '-' && !t.exclude) { t.exclude = true; i += (size_t)len; }
				else if (cp == '@' && t.field == 'n') { t.field = 'g'; i += (size_t)len; }
				else if (cp == '#' && t.field == 'n') { t.field = 'k'; i += (size_t)len; }
				else break;
			}
			t.word = word.substr(i);
			if (!t.word.empty()) group.push_back(t);
			word.clear();
		};
		auto flushGroup = [&]() {
			flushWord();
			if (!group.empty()) q.anyOf.push_back(group);
			group.clear();
		};
		for (const char* p = s ? s : ""; *p; ) {
			int len = 1;
			const uint32_t cp = UiSearchDetail::Fold(Utf8Decode(p, len));
			if (cp == ' ' || cp == '\t') flushWord();
			else if (cp == '|') flushGroup();
			else word.append(p, (size_t)len);
			p += len;
		}
		flushGroup();
		return q;
	}

	bool Match(const char* name, const char* group, const char* key) const {
		if (anyOf.empty()) return true;
		for (const auto& g : anyOf) {
			bool all = true;
			for (const UiQueryTerm& t : g) {
				const char* text = t.field == 'g' ? group : (t.field == 'k' ? key : name);
				const bool hit = UiTextContains(text ? text : "", t.word.c_str());
				if (hit == t.exclude) { all = false; break; }
			}
			if (all) return true;
		}
		return false;
	}
};

//------------------------------------------------------------
// テキスト入力（1行）
//   文字はホストの文字入力（IME含む）から MsTextEvent で1つずつ届く。
//   欄が持つのは文字列と編集の状態だけ。ホストとのやり取り（クリップボード・
//   入力の開始と終了）は UiTextInput が行う。
//
//   終わり方：取り消しは Esc だけ。それ以外（Enter・欄の外を押す・ホストが
//   入力を終えた）はすべて確定。打った内容は、明示的に消さない限り失わない。
//   結果は TakeResult で1回だけ受け取れる（確定した値を反映する等に使う）。
//
//   選択は「起点(anchor)」と「キャレット」の2点で持つ。起点が無い(kNoAnchor)か
//   2点が同じなら選択なし。caret を直接書き換えても選択は生まれない。
//
//   上限は文字数（コードポイント）で数える。1行の欄なので改行・タブは空白に、
//   他の制御文字は捨てる。基盤の文字描画が基本多言語面（U+FFFF まで）しか
//   扱えないため、それを超える文字（絵文字・一部の漢字）は受け付けない。
//
//   時刻は Tick で整数msの差分として受け取る（点滅とダブルクリックの判定用）。
//------------------------------------------------------------
struct UiTextField {
	enum Result { kNone, kCommitted, kCanceled };
	static const size_t kNoAnchor = (size_t)-1;

	RECT rect = {};
	std::string text;
	bool   hovered = false;
	bool   focused = false;
	size_t caret = 0;                      // 挿入位置（バイト。常に文字の切れ目）
	size_t anchor = kNoAnchor;             // 選択の起点（kNoAnchor=選択なし）
	int    maxChars = 64;                  // 文字数の上限
	bool   allowIme = true;                // IMEを使うか（数値欄などは false）
	bool (*accept)(uint32_t cp) = nullptr; // 受け付ける文字（nullptr=全部）

	// 点滅の今の見え方（UiTextInput が更新し、描画が読む）
	bool caretVisible = true;

	// 描画時に控えるキャレットの位置（ローカル座標）。IMEの窓の位置合わせに使う。
	// 描画は const で呼ばれるので mutable。未描画なら caretH=0。
	mutable int caretX = 0, caretY = 0, caretH = 0;

	//--- 状態の出入り -------------------------------------------------
	void Focus() {
		focused = true;
		m_before = text;                   // 取り消した時に戻す内容
		caret = text.size();
		anchor = kNoAnchor;
		m_historyCount = 0;                // 元に戻す履歴はフォーカスごと
		Record(kEditNone);
		Touch();
	}
	void Commit() {
		if (!focused) return;
		focused = false;
		anchor = kNoAnchor;
		m_dragging = false;
		m_result = kCommitted;
	}
	void Cancel() {
		if (!focused) return;
		text = m_before;
		caret = text.size();
		anchor = kNoAnchor;
		focused = false;
		m_dragging = false;
		m_result = kCanceled;
	}
	// 直近の終わり方を1回だけ返す（読んだら kNone に戻る）
	Result TakeResult() { const Result r = m_result; m_result = kNone; return r; }

	//--- 選択 ---------------------------------------------------------
	bool   HasSelection() const { return anchor != kNoAnchor && anchor != caret; }
	size_t SelectionBegin() const { return HasSelection() ? (anchor < caret ? anchor : caret) : caret; }
	size_t SelectionEnd() const { return HasSelection() ? (anchor < caret ? caret : anchor) : caret; }
	std::string SelectedText() const {
		return HasSelection() ? text.substr(SelectionBegin(), SelectionEnd() - SelectionBegin()) : std::string();
	}
	void SelectAll() {
		if (text.empty()) return;
		anchor = 0; caret = text.size();
		Touch();
	}

	//--- 時刻 ---------------------------------------------------------
	// 経過時間を足す。整数μsで累積する（浮動小数点で累積すると長時間で精度が落ちる）。
	void Tick(double deltaMs) {
		if (deltaMs > 0.0) m_clockUs += (long long)(deltaMs * 1000.0);
	}
	long long ClockMs() const { return m_clockUs / 1000; }
	long long LastActivityMs() const { return m_activityUs / 1000; }

	//--- マウス -------------------------------------------------------
	// 押したら入り、押した位置へキャレット。ドラッグで選択、ダブルクリックで全選択。
	// 欄の外を押したら確定して出る。戻り値は状態が変わったか。
	bool Update(int mx, int my, bool down, bool pressed_, bool released) {
		const bool hov = UiHit(rect, mx, my);
		bool changed = (hov != hovered);
		hovered = hov;

		if (pressed_) {
			if (hov) {
				if (!focused) Focus();
				const long long now = ClockMs();
				const bool dbl = m_lastPressMs >= 0 && now - m_lastPressMs <= kDoubleClickMs;
				m_lastPressMs = dbl ? -1 : now;   // 3回目は新しい1回目として数える
				if (dbl) {
					SelectAll();
					m_dragging = false;
				}
				else {
					caret = CaretFromX(mx);
					anchor = caret;               // ドラッグの起点
					m_dragging = true;
				}
				m_lastKind = kEditNone;
				Touch();
				return true;
			}
			if (focused) { Commit(); return true; }
		}
		if (m_dragging && focused && down) {
			const size_t c = CaretFromX(mx);      // 欄の外まで引いても選択は伸びる
			if (c != caret) { caret = c; Touch(); changed = true; }
		}
		if (released) m_dragging = false;
		return changed;
	}

	//--- キーボード（ホストから届いた文字・キー）-----------------------
	// 戻り値は内容かキャレット・選択が変わったか。
	// クリップボード（Ctrl+C/X/V）はホストの窓口が要るので UiTextInput が扱う。
	bool OnTextEvent(const MsTextEvent& e) {
		if (!focused) return false;
		if (e.type == MS_TEXT_CHAR) return InsertText(e.utf8, kEditTyping);

		const bool shift = (e.mods & MS_MOD_SHIFT) != 0;
		const bool ctrl = (e.mods & MS_MOD_CTRL) != 0;
		switch (e.key) {
		case MS_KEY_BACKSPACE: return EraseBackward();
		case MS_KEY_DELETE:    return EraseForward();
		case MS_KEY_LEFT:      return MoveCaretTo(HasSelection() && !shift ? SelectionBegin() : Utf8Prev(text, caret), shift);
		case MS_KEY_RIGHT:     return MoveCaretTo(HasSelection() && !shift ? SelectionEnd() : Utf8Next(text, caret), shift);
		case MS_KEY_HOME:      return MoveCaretTo(0, shift);
		case MS_KEY_END:       return MoveCaretTo(text.size(), shift);
		case MS_KEY_ENTER:     Commit(); return true;
		case MS_KEY_ESCAPE:    Cancel(); return true;
		case MS_KEY_A:         if (!ctrl) return false; SelectAll(); return true;
		case MS_KEY_Z:         if (!ctrl) return false; return shift ? Redo() : Undo();
		case MS_KEY_Y:         if (!ctrl) return false; return Redo();
		default:               return false;
		}
	}

	// UTF-8 の文字列をキャレット位置へ挿し込む。選択があれば置き換える。
	// 上限・受け付けない文字・扱えない文字は、その文字だけ飛ばす。
	// 1文字も入らない時は、選択も消さない（打ち間違いで選択が消えないように）。
	bool InsertText(const char* utf8) { return InsertText(utf8, kEditPaste); }

	// 選択を消す（Ctrl+X などから）。戻り値は消したか。
	bool DeleteSelection() {
		if (!HasSelection()) return false;
		EraseRange(SelectionBegin(), SelectionEnd());
		Record(kEditOther);
		return true;
	}

	bool Backspace() { return EraseBackward(); }
	bool DeleteForward() { return EraseForward(); }
	bool MoveCaret(int dir) {
		return MoveCaretTo(dir < 0 ? Utf8Prev(text, caret) : Utf8Next(text, caret), false);
	}

	//--- 元に戻す -----------------------------------------------------
	bool Undo() {
		if (m_historyPos <= 0) return false;
		Restore(m_history[--m_historyPos]);
		return true;
	}
	bool Redo() {
		if (m_historyPos + 1 >= m_historyCount) return false;
		Restore(m_history[++m_historyPos]);
		return true;
	}

	//--- 描画との橋渡し（UiDrawTextField が使う）-------------------------
	// 文字ごとの横位置を測って控える。文字列が変わった時だけ測り直す。
	void Measure(const DrawContext* dc) const {
		if (m_measured && m_measuredText == text) return;
		m_xs.clear(); m_bytes.clear();
		m_xs.reserve((size_t)maxChars + 1); m_bytes.reserve((size_t)maxChars + 1);
		int x = 0;
		for (size_t i = 0; i < text.size(); i = Utf8Next(text, i)) {
			m_xs.push_back(x); m_bytes.push_back(i);
			char one[8] = {};
			const size_t n = Utf8Next(text, i) - i;
			for (size_t k = 0; k < n && k < 7; ++k) one[k] = text[i + k];
			x += dc->TextWidth ? dc->TextWidth(dc->impl, one) : 0;
		}
		m_xs.push_back(x); m_bytes.push_back(text.size());
		m_measuredText = text;
		m_measured = true;
	}
	int XOfByte(size_t byte) const {
		for (size_t i = 0; i < m_bytes.size(); ++i) if (m_bytes[i] >= byte) return m_xs[i];
		return m_xs.empty() ? 0 : m_xs.back();
	}
	size_t ByteAtIndex(size_t i) const { return i < m_bytes.size() ? m_bytes[i] : text.size(); }
	const std::vector<int>& CharXs() const { return m_xs; }

	// 描画時の表示のずれ（横スクロール）。描画が決めて控える
	mutable int scrollPx = 0;
	mutable int textOriginX = 0;   // 文字列の先頭のローカルx（スクロール込み）
	mutable std::string drawBuf;   // 見える範囲の文字を描く作業用（使い回して毎フレーム確保しない）

private:
	enum EditKind { kEditNone, kEditTyping, kEditErase, kEditPaste, kEditOther };
	struct Snapshot { std::string text; size_t caret = 0; size_t anchor = kNoAnchor; };
	static const int kHistoryMax = 32;
	static const long long kDoubleClickMs = 500;   // Windows の既定値

	void Touch() { m_activityUs = m_clockUs; }

	// 押した位置 → 一番近い文字の切れ目（未描画なら末尾）
	size_t CaretFromX(int mx) const {
		if (!m_measured || m_xs.empty()) return text.size();
		const int x = mx - textOriginX;
		for (size_t i = 0; i + 1 < m_xs.size(); ++i)
			if (x < (m_xs[i] + m_xs[i + 1]) / 2) return m_bytes[i];
		return m_bytes.back();
	}

	bool MoveCaretTo(size_t pos, bool extend) {
		if (pos > text.size()) pos = text.size();
		const size_t oldCaret = caret, oldAnchor = anchor;
		if (extend) { if (anchor == kNoAnchor) anchor = caret; }
		else anchor = kNoAnchor;
		caret = pos;
		m_lastKind = kEditNone;            // 移動したら文字入力のまとまりを区切る
		Touch();
		return caret != oldCaret || anchor != oldAnchor;
	}

	void EraseRange(size_t from, size_t to) {
		text.erase(from, to - from);
		caret = from;
		anchor = kNoAnchor;
		Touch();
	}
	bool EraseBackward() {
		if (HasSelection()) return DeleteSelection();
		if (caret == 0) return false;
		EraseRange(Utf8Prev(text, caret), caret);
		Record(kEditErase);
		return true;
	}
	bool EraseForward() {
		if (HasSelection()) return DeleteSelection();
		if (caret >= text.size()) return false;
		EraseRange(caret, Utf8Next(text, caret));
		Record(kEditErase);
		return true;
	}

	bool InsertText(const char* utf8, EditKind kind) {
		if (!utf8 || !focused) return false;
		// 入る文字だけを先に選り分ける（1文字も入らないなら選択を消さない）
		std::string in;
		int room = maxChars - (Utf8Count(text) - Utf8Count(SelectedText()));
		bool lastWasSpace = false;
		for (const char* p = utf8; *p && room > 0; ) {
			int len = 1;
			uint32_t cp = Utf8Decode(p, len);
			const char* src = p;
			p += len;
			if (cp == '\r') continue;                          // \r\n は \n 側で空白1つ
			if (cp == '\n' || cp == '\t') {                    // 1行の欄：改行とタブは空白に
				if (lastWasSpace) continue;
				cp = ' '; src = " "; len = 1;
			}
			if (cp < 0x20 || cp == 0x7F || cp > 0xFFFF) continue;   // 制御文字・描けない文字
			if (accept && !accept(cp)) continue;
			in.append(src, (size_t)len);
			lastWasSpace = (cp == ' ');
			--room;
		}
		if (in.empty()) return false;

		if (HasSelection()) EraseRange(SelectionBegin(), SelectionEnd());
		text.insert(caret, in);
		caret += in.size();
		anchor = kNoAnchor;
		Record(kind);
		Touch();
		return true;
	}

	// 編集後の状態を履歴に積む。連続した文字入力・連続した削除は1段にまとめる。
	void Record(EditKind kind) {
		const bool merge = kind != kEditNone && kind == m_lastKind
			&& (kind == kEditTyping || kind == kEditErase)
			&& m_historyCount > 0 && m_historyPos == m_historyCount - 1;
		if (m_history.size() < (size_t)kHistoryMax) m_history.resize((size_t)kHistoryMax);   // 初回だけ確保
		if (!merge) {
			if (m_historyCount > 0) m_historyCount = m_historyPos + 1;   // やり直し側は捨てる
			if (m_historyCount >= kHistoryMax) {                         // 溢れたら一番古いものから捨てる
				for (int i = 1; i < kHistoryMax; ++i) m_history[i - 1] = m_history[i];
				--m_historyCount;
			}
			m_historyPos = m_historyCount++;
		}
		Snapshot& s = m_history[(size_t)m_historyPos];
		s.text = text; s.caret = caret; s.anchor = anchor;
		m_lastKind = kind;
	}
	void Restore(const Snapshot& s) {
		text = s.text; caret = s.caret; anchor = s.anchor;
		if (caret > text.size()) caret = text.size();
		m_lastKind = kEditNone;
		Touch();
	}

	std::string m_before;          // フォーカスを取った時の内容
	Result      m_result = kNone;

	std::vector<Snapshot> m_history;   // 元に戻す履歴（固定長。確保は初回だけ）
	int      m_historyCount = 0;
	int      m_historyPos = 0;
	EditKind m_lastKind = kEditNone;

	long long m_clockUs = 0;           // この欄の時計（Tick の累積）
	long long m_activityUs = 0;        // 最後に打った・動かした時刻（点滅を点灯に戻す）
	long long m_lastPressMs = -1;      // 直前に押した時刻（ダブルクリック判定）
	bool      m_dragging = false;

	mutable bool             m_measured = false;
	mutable std::string      m_measuredText;
	mutable std::vector<int> m_xs;       // 各文字の切れ目の横位置（先頭0、末尾=全幅）
	mutable std::vector<size_t> m_bytes; // 各切れ目のバイト位置
};

//------------------------------------------------------------
// テキスト欄とホストの文字入力をつなぐ（DLLの OnUpdate で毎フレーム呼ぶ）
//   同じサーフェス上の欄をまとめて面倒を見る。フォーカスを持てる欄は1つだけ。
//     ・欄にフォーカスがあればホストに文字入力を頼み、届いた分を流し込む
//     ・Ctrl+C/X/V はホストのクリップボードの窓口を使う
//     ・欄が確定・取り消しで抜けたら、ホストの文字入力も終える
//     ・ホストが先に終わらせていたら（DLLの外で何か起きた）、欄を確定する
//     ・キャレットの点滅を進める（OSの設定の間隔。打った直後は点灯）
//   欄を1つずつ扱うと、欄Aの「終える」が欄Bの「始める」を消してしまうので、
//   まとめて扱う形にしている。
//   戻り値は再描画が要るか。確定・取り消しの結果は各欄の TakeResult で受け取る。
//------------------------------------------------------------
struct UiTextInput {
	bool active = false;   // ホストに文字入力を頼んでいるか

	bool Pump(const HostApi* api, int surfaceId, UiTextField* const* fields, int count,
	          double deltaMs) {
		const bool changed = PumpImpl(api, surfaceId, fields, count, deltaMs);
		// ダーティ制御に参加しているDLL（段階2）のために、変わったら描き直しを頼む。
		// 段階0・1では頼まなくても描かれるので、呼んでも害は無い（作者は意識しなくてよい）
		if (changed && api && api->time && api->time->RequestRedraw) api->time->RequestRedraw(api->host);
		return changed;
	}

private:
	bool PumpImpl(const HostApi* api, int surfaceId, UiTextField* const* fields, int count,
	              double deltaMs) {
		if (!api || !api->text || !api->text->BeginTextInput || !fields) return false;
		bool changed = false;
		for (int i = 0; i < count; ++i) fields[i]->Tick(deltaMs);

		// 1) フォーカスは1つだけ。新しく取った欄を優先し、他は確定して外す
		UiTextField* f = nullptr;
		for (int i = 0; i < count; ++i)
			if (fields[i]->focused && fields[i] != m_current) { f = fields[i]; break; }
		if (!f && m_current && m_current->focused) f = m_current;
		for (int i = 0; i < count; ++i)
			if (fields[i] != f && fields[i]->focused) { fields[i]->Commit(); changed = true; }

		// 2) フォーカスのある欄が無ければ、頼んでいた入力を終える
		if (!f) {
			if (active) { api->text->EndTextInput(api->host); active = false; }
			m_current = nullptr;
			return changed;
		}

		// 3) ホストが先に終わらせていたら確定（取り消しは Esc だけ）
		if (active && f == m_current && !api->text->IsTextInputActive(api->host, surfaceId)) {
			f->Commit();
			active = false;
			m_current = nullptr;
			return true;
		}

		// 4) 入力を頼む。キャレットが動けばホストがIMEの窓の位置を合わせ直す
		const int h = f->caretH > 0 ? f->caretH : (int)(f->rect.bottom - f->rect.top);
		const int x = f->caretH > 0 ? f->caretX : (int)f->rect.left;
		const int y = f->caretH > 0 ? f->caretY : (int)f->rect.top;
		api->text->BeginTextInput(api->host, surfaceId, x, y, h, f->allowIme ? 1 : 0);
		active = true;
		m_current = f;

		// 5) 届いた文字・キーを流し込む。欄が抜けたら残りは捨てる
		MsTextEvent e;
		while (api->text->PollTextEvent(api->host, &e)) {
			if (HandleClipboard(api, *f, e)) changed = true;
			else if (f->OnTextEvent(e)) changed = true;
			if (!f->focused) break;
		}
		if (!f->focused) {
			api->text->EndTextInput(api->host);
			active = false;
			m_current = nullptr;
			return true;
		}

		// 6) 点滅。見え方が変わった時だけ再描画を頼む
		if (m_blinkMs < 0) m_blinkMs = api->text->GetCaretBlinkMs ? api->text->GetCaretBlinkMs(api->host) : 0;
		const bool on = (m_blinkMs <= 0)
			|| (((f->ClockMs() - f->LastActivityMs()) / m_blinkMs) % 2 == 0);
		if (on != f->caretVisible) { f->caretVisible = on; changed = true; }

		// 次に点滅が切り替わる時刻に起こしてもらう（段階1以上のDLLは、これが無いと
		// 触らない限り起きず、点滅が止まって見える）。作者は意識しなくてよい
		if (m_blinkMs > 0 && api->time && api->time->RequestUpdateAfter) {
			const long long e = f->ClockMs() - f->LastActivityMs();
			api->time->RequestUpdateAfter(api->host, (int)(m_blinkMs - (e % m_blinkMs)));
		}
		return changed;
	}

	// Ctrl+C / X / V。扱ったら true（欄の OnTextEvent には回さない）
	static bool HandleClipboard(const HostApi* api, UiTextField& f, const MsTextEvent& e) {
		if (e.type != MS_TEXT_KEY || !(e.mods & MS_MOD_CTRL)) return false;
		switch (e.key) {
		case MS_KEY_C:
			if (f.HasSelection() && api->text->SetClipboardText)
				api->text->SetClipboardText(api->host, f.SelectedText().c_str());
			return true;
		case MS_KEY_X:
			if (f.HasSelection() && api->text->SetClipboardText) {
				api->text->SetClipboardText(api->host, f.SelectedText().c_str());
				f.DeleteSelection();
			}
			return true;
		case MS_KEY_V: {
			if (!api->text->GetClipboardText) return true;
			char buf[1024];   // 1行の欄に貼る分としては十分（超えた分は文字の切れ目で切られる）
			if (api->text->GetClipboardText(api->host, buf, (int)sizeof(buf)) > 0) f.InsertText(buf);
			return true;
		}
		default:
			return false;
		}
	}

	UiTextField* m_current = nullptr;   // 入力を頼んでいる欄
	int          m_blinkMs = -1;        // 点滅の半周期（初回に問い合わせる）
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

//   配色は白黒が基本（落ち着いて、誰にでも合う）。強弱は白の濃さで付ける。
//   色は「見分けるため」の所だけに使う（選んでいる＝青・動いている＝緑・注意＝橙・動かない＝赤）。
//   文字の大きさにも役割がある（見出し・本文・読ませる文・補足）。番号は DrawContext.SetFont の番号で、
//   0 は基盤の文字（本文 18px）。番号を入れていなければ、どの役割も本文の大きさで描く。
struct UiStyle {
	// 背景は黒に寄せすぎない灰色（黒と白の差が大きいと、目が疲れて読みにくい）
	UiColor panel      { 0.19f, 0.19f, 0.20f, 0.92f };   // パネルの背景
	UiColor item       { 0.28f, 0.28f, 0.29f, 0.95f };   // 通常の項目・ボタン
	UiColor itemHover  { 0.35f, 0.35f, 0.36f, 0.95f };   // カーソルが上にある
	UiColor itemActive { 0.43f, 0.43f, 0.45f, 0.95f };   // 押している最中
	UiColor selected   { 0.25f, 0.45f, 0.85f, 0.90f };   // 選択中の行・オン（見分けるための青）
	int     padX = 8;                                     // 文字の左余白
	UiColor accent     { 0.92f, 0.92f, 0.92f, 0.90f };   // 目を引きたい所（はみ出している枠・スクロールのつまみ）。白を濃く
	// 文字の濃さは、背景との明るさの比で決める（弱い文字でも 4.5 以上＝読める下限を割らない）
	UiColor dim        { 0.76f, 0.76f, 0.76f, 1.00f };   // 中：補足の文字・枠（列の見出し・版・持ち主）。背景との比 約7
	UiColor faint      { 0.62f, 0.62f, 0.62f, 1.00f };   // 弱：あってもなくてもよい文字（数・止まっている物・基盤の版）。比 約5
	UiColor ok         { 0.40f, 0.85f, 0.50f, 1.00f };   // 動いている（見分けるための緑）
	UiColor warn       { 0.95f, 0.65f, 0.25f, 1.00f };   // 注意（直さなくてもよいが知っておくこと）
	UiColor danger     { 1.00f, 0.42f, 0.42f, 1.00f };   // 問題（直さないと動かない）

	int fontTitle = 0;   // 見出し（画面の名前）。基盤は 20px
	int fontText  = 0;   // 読ませる文（説明）。基盤は 16px。本文より小さくして、文の量を入れる
	int fontSmall = 0;   // 補足（列の見出し・数・版）。基盤は 14px
};

// 文字の大きさを切り替える（0＝基盤の文字の本文）。違う大きさで描いたら、0 に戻しておく
//（行の高さ・当たり判定は本文の大きさで計算しているため）
inline void UiFont(const DrawContext* dc, int fontId) {
	if (dc && dc->SetFont) dc->SetFont(dc->impl, fontId);
}

// 色付きの文字（古い基盤で DrawTextColor が無ければ普通の文字）
inline void UiDrawTextColored(const DrawContext* dc, const char* text, int x, int y, const UiColor& c) {
	if (!text) return;
	if (dc->DrawTextColor) dc->DrawTextColor(dc->impl, text, x, y, c.r, c.g, c.b, c.a);
	else if (dc->DrawText) dc->DrawText(dc->impl, text, x, y);
}

// 枠線（1px）
inline void UiDrawFrame(const DrawContext* dc, const RECT& b, const UiColor& c) {
	dc->FillRect(dc->impl, RECT{ b.left, b.top, b.right, b.top + 1 }, c.r, c.g, c.b, c.a);
	dc->FillRect(dc->impl, RECT{ b.left, b.bottom - 1, b.right, b.bottom }, c.r, c.g, c.b, c.a);
	dc->FillRect(dc->impl, RECT{ b.left, b.top + 1, b.left + 1, b.bottom - 1 }, c.r, c.g, c.b, c.a);
	dc->FillRect(dc->impl, RECT{ b.right - 1, b.top + 1, b.right, b.bottom - 1 }, c.r, c.g, c.b, c.a);
}

// 文字の縦位置を矩形の中央に合わせる。
// DrawText は y を文字の上端として扱うので、行の高さとの差を半分だけ下げる。
// 行の高さはフォント依存なので TextHeight で問い合わせる（決め打ちしない）。
inline int UiTextTop(const DrawContext* dc, const RECT& box) {
	const int th = dc->TextHeight ? dc->TextHeight(dc->impl) : 0;
	return (int)box.top + ((int)(box.bottom - box.top) - th) / 2;
}

// 文字を矩形の中に縦中央・左寄せで描く（はみ出しはそのまま）。
// 補足の大きさで1行描く。line は本文の行の矩形で、その中で縦の真ん中に置く。戻り値は描いた幅
inline int UiDrawSmall(const DrawContext* dc, const RECT& line, int x, const char* text, const UiColor& c,
	const UiStyle& st) {
	UiFont(dc, st.fontSmall);
	UiDrawTextColored(dc, text, x, UiTextTop(dc, line), c);
	const int w = dc->TextWidth ? dc->TextWidth(dc->impl, text) : 0;
	UiFont(dc, 0);
	return w;
}
// 補足の大きさでの幅
inline int UiSmallWidth(const DrawContext* dc, const char* text, const UiStyle& st) {
	UiFont(dc, st.fontSmall);
	const int w = dc->TextWidth ? dc->TextWidth(dc->impl, text) : 0;
	UiFont(dc, 0);
	return w;
}
// 見出しの大きさで、画面の名前を描く。戻り値は描いた幅
inline int UiDrawTitle(const DrawContext* dc, const RECT& box, const char* text, const UiStyle& st) {
	UiFont(dc, st.fontTitle);
	UiDrawTextColored(dc, text, (int)box.left + 2, UiTextTop(dc, box), UiColor{ 1, 1, 1, 1 });
	const int w = dc->TextWidth ? dc->TextWidth(dc->impl, text) : 0;
	UiFont(dc, 0);
	return w;
}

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

// オン/オフの切り替え。操作は UiButton のまま（押して離したら切り替える）で、
// 見た目だけを「今の状態」が分かる形にする。
//   on      … 今オンか（オンは選択色で塗る）
//   enabled … 触れるか。false は薄く描き、文字を「固定」にする（作者が固定した項目など）
inline void UiDrawToggle(const DrawContext* dc, const UiButton& b, bool on, bool enabled,
	const UiStyle& st) {
	UiColor c = on ? st.selected : (b.pressed ? st.itemActive : (b.hovered ? st.itemHover : st.item));
	if (!enabled) { c = st.item; c.a *= 0.5f; }
	else if (on && (b.hovered || b.pressed)) c.a = c.a * 0.85f;   // オンのままでも触れていると分かる
	dc->FillRect(dc->impl, b.rect, c.r, c.g, c.b, c.a);
	UiDrawTextCentered(dc, b.rect, !enabled ? (on ? "ON（固定）" : "OFF（固定）") : (on ? "ON" : "OFF"));
}

// テキスト入力（焦点で枠色が変わる＋キャレットを細い縦線で描く）
inline void UiDrawTextField(const DrawContext* dc, const UiTextField& f, const UiStyle& st) {
	const UiColor& c = f.focused ? st.itemActive : (f.hovered ? st.itemHover : st.item);
	dc->FillRect(dc->impl, f.rect, c.r, c.g, c.b, c.a);

	// フォーカスが無い時は先頭から見せ、収まらなければ「…」で見切る
	if (!f.focused || !dc->TextWidth) {
		f.scrollPx = 0;
		f.textOriginX = (int)f.rect.left + st.padX;
		UiDrawTextClipped(dc, f.rect, f.text.c_str(), st.padX);
		f.Measure(dc);   // クリックでキャレット位置を引けるように測っておく
		return;
	}

	f.Measure(dc);
	const std::vector<int>& xs = f.CharXs();
	const int left = (int)f.rect.left + st.padX;
	int width = (int)(f.rect.right - f.rect.left) - st.padX * 2;
	if (width < 1) width = 1;
	const int total = xs.back();
	const int cx = f.XOfByte(f.caret);

	// 横スクロール：キャレットが見える位置まで表示をずらす
	int scroll = f.scrollPx;
	if (cx - scroll > width) scroll = cx - width;
	if (cx < scroll)         scroll = cx;
	if (total - scroll < width) scroll = total - width;
	if (scroll < 0)          scroll = 0;
	f.scrollPx = scroll;

	// 描画の窓口に切り抜きが無いので、見える範囲の文字だけを描く。
	// 左端は文字の切れ目に揃える（半分だけ見える文字は出さない）
	size_t s = 0;
	while (s + 1 < xs.size() && xs[s] < scroll) ++s;
	const int shift = xs[s];
	size_t e = s;
	while (e + 1 < xs.size() && xs[e + 1] - shift <= width) ++e;
	f.textOriginX = left - shift;

	// 選択範囲の背景
	if (f.HasSelection()) {
		int x0 = f.XOfByte(f.SelectionBegin()) - shift;
		int x1 = f.XOfByte(f.SelectionEnd()) - shift;
		if (x0 < 0) x0 = 0;
		if (x1 > width) x1 = width;
		if (x1 > x0) {
			const int top = UiTextTop(dc, f.rect);
			const int h = dc->TextHeight ? dc->TextHeight(dc->impl) : 16;
			dc->FillRect(dc->impl, RECT{ left + x0, top, left + x1, top + h },
				st.selected.r, st.selected.g, st.selected.b, st.selected.a);
		}
	}

	// 見える範囲の文字
	const size_t b0 = f.ByteAtIndex(s), b1 = f.ByteAtIndex(e);
	if (b1 > b0) {
		f.drawBuf.assign(f.text, b0, b1 - b0);
		dc->DrawText(dc->impl, f.drawBuf.c_str(), left, UiTextTop(dc, f.rect));
	}

	// キャレット（点滅中の消えている時は描かないが、IMEの位置は控える）
	int x = left + (cx - shift);
	if (x > left + width) x = left + width;
	const int top = UiTextTop(dc, f.rect);
	const int h = dc->TextHeight ? dc->TextHeight(dc->impl) : 16;
	if (f.caretVisible) dc->FillRect(dc->impl, RECT{ x, top, x + 1, top + h }, 1, 1, 1, 0.9f);
	f.caretX = x; f.caretY = top; f.caretH = h;
}

// テキスト欄＋空の時の案内（「名前で探す」など）。打ち始めたら消える
inline void UiDrawTextFieldHint(const DrawContext* dc, const UiTextField& f, const char* hint,
	const UiStyle& st) {
	UiDrawTextField(dc, f, st);
	if (f.text.empty() && !f.focused && hint) UiDrawTextClipped(dc, f.rect, hint, st.padX);
}

// リストの1行（選択・ホバーで背景が変わる）。文字は呼ぶ側が用意する。
inline void UiDrawListRow(const DrawContext* dc, const UiList& l, int i,
	const char* label, const UiStyle& st) {
	const RECT row = l.RowRect(i);
	if (i == l.selected)         dc->FillRect(dc->impl, row, st.selected.r, st.selected.g, st.selected.b, st.selected.a);
	else if (i == l.hoveredRow)  dc->FillRect(dc->impl, row, st.itemHover.r, st.itemHover.g, st.itemHover.b, st.itemHover.a);
	UiDrawTextClipped(dc, row, label, st.padX);
}

// 並べ替えの目印。掴んだ行を薄く塗り、入る位置に線を引く（行を描いた後に呼ぶ）
inline void UiDrawReorderMarker(const DrawContext* dc, const UiList& l, const UiListReorder& r,
	const UiStyle& st) {
	if (!r.dragging) return;
	if (l.RowVisible(r.from))
		dc->FillRect(dc->impl, l.RowRect(r.from), st.itemActive.r, st.itemActive.g, st.itemActive.b, 0.5f);
	if (r.target < 0 || r.target == r.from || !l.RowVisible(r.target)) return;
	const RECT row = l.RowRect(r.target);
	const LONG y = (r.target > r.from) ? row.bottom - 2 : row.top;   // 下へ動かす時は行の下、上へは行の上
	dc->FillRect(dc->impl, RECT{ row.left, y, row.right, y + 2 }, 1.0f, 1.0f, 1.0f, 0.9f);
}

// プルダウン。開くと他の部品に重なるので、パネルの中で最後に描く
inline void UiDrawDropdown(const DrawContext* dc, const UiDropdown& d, const char* const* labels,
	const UiStyle& st) {
	const UiColor& c = d.open ? st.itemActive : (d.hovered ? st.itemHover : st.item);
	dc->FillRect(dc->impl, d.rect, c.r, c.g, c.b, c.a);
	const char* mark = d.open ? "▲" : "▼";
	const int mw = dc->TextWidth ? dc->TextWidth(dc->impl, mark) : 12;
	const RECT text{ d.rect.left, d.rect.top, d.rect.right - mw - st.padX, d.rect.bottom };
	if (labels && d.selected >= 0 && d.selected < d.count) UiDrawTextClipped(dc, text, labels[d.selected], st.padX);
	if (dc->DrawText) dc->DrawText(dc->impl, mark, (int)d.rect.right - mw - st.padX, UiTextTop(dc, d.rect));
	if (!d.open || !labels) return;

	const RECT l = d.ListRect();
	dc->FillRect(dc->impl, l, st.panel.r, st.panel.g, st.panel.b, 1.0f);   // 下の部品が透けないよう不透明に
	for (int i = 0; i < d.count; ++i) {
		const RECT row = d.RowRect(i);
		if (i == d.hoveredRow)    dc->FillRect(dc->impl, row, st.itemHover.r, st.itemHover.g, st.itemHover.b, st.itemHover.a);
		else if (i == d.selected) dc->FillRect(dc->impl, row, st.selected.r, st.selected.g, st.selected.b, st.selected.a);
		UiDrawTextClipped(dc, row, labels[i], st.padX);
	}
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

// 画像つきの1行（左に画像、続けて名前）。画像は行の高さの正方形に縦横比を保って収める。
// tex <= 0（未読み込み・読めない）なら、画像の場所を薄い四角にする
inline void UiDrawListRowImage(const DrawContext* dc, const UiList& l, int i, int tex, int frame,
	int imgW, int imgH, const char* label, const UiStyle& st) {
	const RECT row = l.RowRect(i);
	if (i == l.selected)         dc->FillRect(dc->impl, row, st.selected.r, st.selected.g, st.selected.b, st.selected.a);
	else if (i == l.hoveredRow)  dc->FillRect(dc->impl, row, st.itemHover.r, st.itemHover.g, st.itemHover.b, st.itemHover.a);

	const int pad = 2;
	const int size = l.rowHeight - pad * 2;
	const RECT box{ row.left + pad, row.top + pad, row.left + pad + size, row.top + pad + size };
	if (tex > 0 && dc->DrawImage && imgW > 0 && imgH > 0) {
		const RECT f = UiFitRect(box, imgW, imgH);
		dc->DrawImage(dc->impl, Placement{ Anchor::TopLeft, (int)f.left, (int)f.top,
			(int)(f.right - f.left), (int)(f.bottom - f.top) }, tex, frame);
	}
	else {
		dc->FillRect(dc->impl, box, st.item.r, st.item.g, st.item.b, st.item.a * 0.6f);
	}
	const RECT text{ box.right, row.top, row.right, row.bottom };
	UiDrawTextClipped(dc, text, label, st.padX);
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
	// 行内で最後に折り返してよい位置（その位置までを前の行に残す）。
	//   空白の後     … 英単語の途中で切らないため。空白は前の行の末尾から落とす
	//   日本語の文字の後 … 日本語はどの文字の間でも折り返せる
	// 日本語の文の中に空白が1つあるだけで、そこまで大きく戻って折り返すと
	// 行の後ろが大きく空いてしまう（「MemeSticker は、…」が「MemeSticker」で切れる）。
	// 日本語の文字の後も折り返し位置として記録し、一番近い所で折り返す。
	size_t lastBreak = std::string::npos;
	bool   lastBreakIsSpace = false;

	for (const char* p = text; *p; ) {
		// UTF-8 の1文字ぶんを取り出す
		const unsigned char c = (unsigned char)*p;
		int len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
		std::string ch(p, p + len);
		p += len;

		if (ch == "\n") {                       // 明示的な改行
			lines.push_back(line);
			line.clear(); lastBreak = std::string::npos; lastBreakIsSpace = false;
			if ((int)lines.size() >= maxLines) return lines;
			continue;
		}

		const std::string next = line + ch;
		if (dc->TextWidth(dc->impl, next.c_str()) <= maxW) {
			line = next;
			// 折り返せる位置を控える（空白の後・日本語などの複数バイト文字の後）
			if (ch == " ")    { lastBreak = line.size(); lastBreakIsSpace = true; }
			else if (len > 1) { lastBreak = line.size(); lastBreakIsSpace = false; }
			continue;
		}

		// 収まらない：英単語の途中なら、直前の折り返せる位置まで戻す。
		// 今入らなかった文字自体が日本語なら、その手前で切ればよい（戻らない）
		if (len == 1 && ch != " " && lastBreak != std::string::npos && lastBreak < line.size()) {
			lines.push_back(line.substr(0, lastBreakIsSpace ? lastBreak - 1 : lastBreak));
			line = line.substr(lastBreak) + ch;
		} else {
			lines.push_back(line);
			line = (ch == " ") ? std::string() : ch;   // 行頭の空白は落とす
		}
		lastBreak = std::string::npos;
		lastBreakIsSpace = false;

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
	// 行の高さ・折り返しの幅は、今の文字の大きさで測る（UiFont で切り替えてから呼べば、その大きさで並ぶ）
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

	// 溝は暗く、つまみは目立つ色（細い灰色のバーだと、スクロールできると気づかれなかった）
	const RECT track{ box.right - width, box.top, box.right, box.bottom };
	dc->FillRect(dc->impl, track, 0.0f, 0.0f, 0.0f, 0.45f);

	// つまみの長さと位置を、見えている割合から出す
	const int h = (int)(track.bottom - track.top);
	int th = h * visible / total;
	if (th < 16) th = 16;                       // 短くなりすぎないようにする
	const int room = h - th;                    // つまみが動ける範囲
	const int maxScroll = total - visible;
	const int ty = (int)track.top + (maxScroll > 0 ? room * scroll / maxScroll : 0);

	const RECT thumb{ track.left, ty, track.right, ty + th };
	dc->FillRect(dc->impl, thumb, st.accent.r, st.accent.g, st.accent.b, st.accent.a);
}

// スクロールできる枠の囲み。はみ出している時だけ目立たせる。
//   全部見えている … 薄い枠だけ（区切りとして）
//   はみ出している … 枠を目立つ色にし、下にまだあれば下端に「▼」の細い帯
//   barW   … 右端のスクロールバーの幅（帯をバーに掛けない）
// 伝えたいのは「まだ下にある」ことだけなので、小さな▼1つにする（件数は要らない。文字を読まなくても分かる）。
// ▼は文字ではなく矩形で描く。文字の高さに引きずられず、帯を細くできる（最後の行を隠しすぎない）。
// 帯は枠の中の一番下の行に重ねて描くので、一覧を描いた後に呼ぶ。
// 帯の下に隠れた行のボタンは押せないようにする（UiListHotBottom で押せる下端を決める）
constexpr int kUiScrollMoreH = 10;   // 帯の高さ（▼の高さ5＋上下の余白）

// 一覧の行を押せる下端。下にまだ行がある間は、「▼」の帯の上まで（見えない物を押させない）
inline LONG UiListHotBottom(const UiList& l) {
	const int rest = l.count - l.VisibleRows() - l.scroll;
	if (l.count > l.VisibleRows() && rest > 0) return l.rect.bottom - 1 - kUiScrollMoreH;
	return l.rect.bottom;
}

inline void UiDrawScrollFrame(const DrawContext* dc, const RECT& box, int barW,
	int scroll, int visible, int total, const UiStyle& st) {
	const bool overflow = total > visible && visible > 0;
	if (!overflow) {
		UiDrawFrame(dc, box, UiColor{ st.dim.r, st.dim.g, st.dim.b, 0.35f });
		return;
	}
	UiDrawFrame(dc, box, st.accent);
	const int rest = total - visible - scroll;
	if (rest <= 0) return;
	const int h = kUiScrollMoreH;
	const RECT strip{ box.left + 1, box.bottom - 1 - h, box.right - barW - 1, box.bottom - 1 };
	dc->FillRect(dc->impl, strip, st.panel.r, st.panel.g, st.panel.b, 0.94f);
	dc->FillRect(dc->impl, RECT{ strip.left, strip.top, strip.right, strip.top + 1 },
		st.accent.r, st.accent.g, st.accent.b, 0.5f);
	// ▼（幅9・高さ5）。1行ずつ2つ細くしながら積む
	const int cx = (int)(strip.left + strip.right) / 2;
	const int ty = (int)strip.top + (h - 5) / 2 + 1;
	for (int i = 0; i < 5; ++i)
		dc->FillRect(dc->impl, RECT{ cx - 4 + i, ty + i, cx + 5 - i, ty + i + 1 },
			st.accent.r, st.accent.g, st.accent.b, st.accent.a);
}
