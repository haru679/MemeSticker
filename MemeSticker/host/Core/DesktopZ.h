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
	//   alsoCount … 自分のプロセスでも数えるウィンドウ（疑似フルスクリーンのウィンドウ。普通のアプリと
	//               同じ重なり方をするので、デスクトップを隠す1枚として数える）。nullptr なら無し
	HWND CoverAt(POINT pt, HWND alsoCount = nullptr);
	inline bool IsDesktopVisibleAt(POINT pt, HWND alsoCount = nullptr) { return CoverAt(pt, alsoCount) == nullptr; }

	// 自分の一番下のウィンドウ（self）より手前を、上からたどる（数え方は CoverAt と同じ）。
	//   raised   … self より手前にエクスプローラーのデスクトップがある（Win+D で持ち上がっている）
	//   above    … 見えているウィンドウの範囲（タスクバーは除く）。raised ならデスクトップより
	//              手前の物だけ（Win+D の後に開いたアプリ）、そうでなければ self より手前の全部
	//   taskbars … タスクバーの見えている所（タスクバーより手前のウィンドウに隠れた所は除く）。
	//              スタート・検索などシェルの画面は引かない（タスクバーと一緒に前へ出る物で、
	//              ステッカーを隠す相手ではない。それらは元々オーバーレイより上に出る）
	//   aboveWnds / aboveShell … above と同じ並びのウィンドウと、シェルの画面か（記録用）
	struct Scan
	{
		bool raised = false;
		std::vector<RECT> above;
		std::vector<RECT> taskbars;
		std::vector<HWND> aboveWnds;
		std::vector<bool> aboveShell;
	};
	Scan ScanAbove(HWND self);

	// タスクバー（主・他のモニター）か
	bool IsTaskbar(HWND h);
	// 見えているタスクバーの矩形（Z順は見ない。タスクバーの重なり順は OS の操作で入れ替わるため）
	std::vector<RECT> TaskbarRects();
	// window より手前にタスクバーがあるか（上からたどり、先に着いた方で決める）
	bool TaskbarAbove(HWND window);

	// タスクバーと一緒に前へ出るシェルの画面（スタート・検索・通知・クイック設定）の exe か。
	// 名前だけを見る（大文字小文字は区別しない）。テストできるよう、ここに置く
	inline bool IsShellUiExe(const wchar_t* exeName)
	{
		if (!exeName) return false;
		static const wchar_t* const kNames[] = {
			L"StartMenuExperienceHost.exe", L"SearchHost.exe", L"SearchApp.exe",
			L"ShellExperienceHost.exe", L"ShellHost.exe",
		};
		for (const wchar_t* n : kNames)
			if (_wcsicmp(exeName, n) == 0) return true;
		return false;
	}

	// 前面が、タスクバーかシェルの画面か（Win キー・タスクバーのクリックで、タスクバーが前へ出ている）
	bool IsShellForeground();
	// ウィンドウがシェルの画面か（exe の名前で見る）
	bool IsShellUiWindow(HWND h);

	// 調べた結果を出力ウィンドウに書く（食い違いを調べる時の記録）
	void LogScan(const Scan& sc, const wchar_t* why);

	// ウィンドウの説明（クラス名・題名・プロセス・拡張スタイル・矩形）。判定の食い違いを記録する時に使う
	void Describe(HWND h, wchar_t* out, int outLen);
}
