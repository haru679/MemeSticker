//============================================================
// AutoStartRules — PC起動時の自動起動の決まり（文字列の計算だけ。テストできる）
//
//   登録は HKCU\...\CurrentVersion\Run に「"exeのパス" --autostart」を書く（AutoStart.cpp）。
//   ここは、その文字列の作り方・読み方と、タスクマネージャーで無効にされたかの判定を持つ。
//============================================================
#pragma once
#include <string>
#include <cwctype>

namespace AutoStartRules
{
	// 自動起動で立ち上がったことを示す引数（手で起動した時と動きを変える）
	inline const wchar_t* Arg() { return L"--autostart"; }

	// 登録するコマンド。パスに空白があっても切れないよう、引用符で囲む
	inline std::wstring Command(const std::wstring& exePath) {
		return L"\"" + exePath + L"\" " + Arg();
	}

	// コマンドの先頭の exe のパス（引用符の有無どちらも読む）
	inline std::wstring ExeOf(const std::wstring& command) {
		if (command.empty()) return std::wstring();
		if (command[0] == L'"') {
			const size_t end = command.find(L'"', 1);
			return command.substr(1, end == std::wstring::npos ? std::wstring::npos : end - 1);
		}
		return command.substr(0, command.find(L' '));
	}

	// 登録されているコマンドが、この exe を指しているか（パスの大文字小文字は区別しない）
	inline bool PointsTo(const std::wstring& command, const std::wstring& exePath) {
		const std::wstring a = ExeOf(command);
		if (a.size() != exePath.size() || a.empty()) return false;
		for (size_t i = 0; i < a.size(); ++i)
			if (std::towlower(a[i]) != std::towlower(exePath[i])) return false;
		return true;
	}

	// タスクマネージャーの「スタートアップ」で無効にされているか。
	// StartupApproved\Run の値の先頭バイトが奇数なら無効（値が無ければ有効）
	inline bool DisabledByUser(const unsigned char* data, size_t size) {
		return data && size > 0 && (data[0] & 1) != 0;
	}

	// コマンドラインに --autostart が引数として入っているか（exe のパスの中の文字は見ない）
	inline bool HasArg(const wchar_t* commandLine) {
		if (!commandLine) return false;
		const std::wstring s = commandLine;
		size_t i = 0;
		bool first = true;
		while (i < s.size()) {
			while (i < s.size() && s[i] == L' ') ++i;
			if (i >= s.size()) break;
			size_t end;
			if (s[i] == L'"') { end = s.find(L'"', i + 1); end = (end == std::wstring::npos) ? s.size() : end + 1; }
			else              { end = s.find(L' ', i);     if (end == std::wstring::npos) end = s.size(); }
			if (!first && s.compare(i, end - i, Arg()) == 0) return true;
			first = false;   // 先頭は exe のパス
			i = end;
		}
		return false;
	}
}
