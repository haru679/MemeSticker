//============================================================
// DesktopZ — 「その点でデスクトップが見えているか」を、ウィンドウの重なり順（Z順）で調べる
//
//   デスクトップ層のステッカーは一番下のウィンドウに描くので、他のアプリに隠れることがある。
//   隠れている所でクリックを拾うと、見えていないステッカーが反応してしまう。
//   そこで、手前のウィンドウから順に見て、
//     ・点を含む普通のウィンドウに先に当たったら … 隠れている（クリックはそのアプリへ）
//     ・エクスプローラーのデスクトップに先に着いたら … 見えている（デスクトップ層が拾う）
//   と決める。
//
//   WindowFromPoint は使わない。相手のアプリにメッセージを送って確かめるので、
//   相手が固まっているとマウスフックごと止まる恐れがあるため。Z順をたどる方法は
//   メッセージを送らない。
//
//   判定（VisibleAt）は純粋な関数にしてあり、Z順の並びを渡せばテストできる。
//   Win+D の検知（⑤）も、同じZ順のたどり方を使う。
//============================================================
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vector>

namespace DesktopZ
{
	enum class Kind { Window, Desktop };   // 普通のウィンドウ／エクスプローラーのデスクトップ

	// Z順の1枚。手前から順に並べて渡す
	struct Entry
	{
		Kind kind = Kind::Window;
		RECT rect = {};
	};

	// 点 pt でデスクトップが見えているか（手前から並んだ zOrder を見る）。
	// どちらにも当たらない時（エクスプローラーが居ない等）は、見えているとみなす
	inline bool VisibleAt(const std::vector<Entry>& zOrder, POINT pt)
	{
		for (const Entry& e : zOrder) {
			if (e.kind == Kind::Desktop) return true;
			if (PtInRect(&e.rect, pt)) return false;
		}
		return true;
	}

	// 今の画面で調べ、点を隠しているウィンドウを返す（見えていれば nullptr）。数えないウィンドウ：
	//   自分のプロセスのもの・見えない・最小化・覆い隠し（cloak）、
	//   クリックが素通りしうるもの（素通しの指定・画素ごとの透明・色抜き・全体が透明）、
	//   ウィンドウの形（SetWindowRgn）が点を含まないもの
	HWND CoverAt(POINT pt);
	inline bool IsDesktopVisibleAt(POINT pt) { return CoverAt(pt) == nullptr; }

	// 自分の一番下のウィンドウ（self）より手前を、上からたどる（数え方は CoverAt と同じ）。
	//   raised … self より手前にエクスプローラーのデスクトップがある（Win+D で持ち上がっている）
	//   above  … 見えているウィンドウの範囲。raised ならデスクトップより手前の物だけ
	//            （Win+D の後に開いたアプリ・タスクバー）、そうでなければ self より手前の全部
	struct Scan
	{
		bool raised = false;
		std::vector<RECT> above;
	};
	Scan ScanAbove(HWND self);

	// ウィンドウの説明（クラス名・題名・プロセス・拡張スタイル・矩形）。判定の食い違いを記録する時に使う
	void Describe(HWND h, wchar_t* out, int outLen);
}
