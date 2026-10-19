//============================================================
// SaveFile — セーブ・設定ファイルの読み書き（Windows）
//
//   ・書く時は一時ファイル（<名前>.tmp）に書いてから差し替える。
//     書いている途中で落ちても、前のファイルが残る（中途半端なセーブにならない）。
//   ・パスはワイド文字で扱う（フォルダ名に日本語が入っても開けるように）。
//============================================================
#pragma once
#include <windows.h>
#include <string>

namespace SaveFile {

inline std::wstring Widen(const std::string& utf8) {
	if (utf8.empty()) return std::wstring();
	const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), nullptr, 0);
	if (n <= 0) return std::wstring();
	std::wstring w((size_t)n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), w.data(), n);
	return w;
}

// ファイルを丸ごと読む。ファイルが無ければ false。
// あるのに読めない・大きすぎる時は true で out を空にする（呼び出し側は「壊れている」として扱う）。
inline bool ReadAll(const std::wstring& path, std::string& out) {
	out.clear();
	HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE) return GetLastError() != ERROR_FILE_NOT_FOUND;

	LARGE_INTEGER size{};
	const LONGLONG kMax = 16LL * 1024 * 1024;   // セーブがこれより大きいことはない
	if (GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart <= kMax) {
		out.resize((size_t)size.QuadPart);
		DWORD read = 0;
		if (ReadFile(h, out.data(), (DWORD)out.size(), &read, nullptr)) out.resize(read);
		else out.clear();
	}
	CloseHandle(h);
	return true;
}

// 一時ファイルに書いてから差し替える。成功したら true。
inline bool WriteAtomic(const std::wstring& path, const std::string& text) {
	const std::wstring tmp = path + L".tmp";
	HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr,
		CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE) return false;

	DWORD written = 0;
	bool ok = text.empty()
		|| (WriteFile(h, text.data(), (DWORD)text.size(), &written, nullptr) && written == text.size());
	ok = ok && FlushFileBuffers(h);   // ディスクに書き終えてから差し替える
	CloseHandle(h);

	if (ok) ok = MoveFileExW(tmp.c_str(), path.c_str(),
		MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
	if (!ok) DeleteFileW(tmp.c_str());
	return ok;
}

// フォルダが無ければ作る（親は既にある前提。1段だけ）。
inline void EnsureDir(const std::wstring& dir) {
	CreateDirectoryW(dir.c_str(), nullptr);   // 既にあれば失敗するだけ
}

// 読めなかったファイルを brokenDir へ移して残す（黙って上書きして消さない）。
// 名前は「元の名前_日時.拡張子」。何回壊れても、それぞれ別に残る。
inline void KeepBroken(const std::wstring& path, const std::wstring& brokenDir) {
	EnsureDir(brokenDir);
	const size_t slash = path.find_last_of(L"\\/");
	std::wstring name = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
	std::wstring ext;
	const size_t dot = name.find_last_of(L'.');
	if (dot != std::wstring::npos) { ext = name.substr(dot); name = name.substr(0, dot); }

	SYSTEMTIME t{};
	GetLocalTime(&t);
	wchar_t stamp[32];
	swprintf_s(stamp, L"_%04u%02u%02u-%02u%02u%02u",
		t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);

	std::wstring dst = brokenDir + L"\\" + name + stamp + ext;
	// 同じ秒に2回壊れた時は番号を足す
	for (int n = 2; GetFileAttributesW(dst.c_str()) != INVALID_FILE_ATTRIBUTES && n < 100; ++n)
		dst = brokenDir + L"\\" + name + stamp + L"_" + std::to_wstring(n) + ext;
	MoveFileExW(path.c_str(), dst.c_str(), 0);
}

inline void Remove(const std::wstring& path) {
	DeleteFileW(path.c_str());
}

} // namespace SaveFile
