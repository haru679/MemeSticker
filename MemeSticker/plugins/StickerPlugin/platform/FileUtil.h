// ============================================================
//  FileUtil — 日本語のパスで読み書きするためのファイル操作と、パスの文字列の分解
//  ANSI 版の API だと日本語のパス・名前が化けて開けないので、全部ワイド版で行う。
//  ステッカーのフォルダ（stickers・layouts・exports）の写し・消し・走査に使う。
// ============================================================
#pragma once
#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>

inline std::wstring ToWide(const std::string& s) {
	if (s.empty()) return std::wstring();
	const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
	std::wstring w((size_t)n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
	return w;
}
inline std::string ToUtf8(const wchar_t* s) {
	if (!s || !*s) return std::string();
	const int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
	if (n <= 1) return std::string();
	std::string u((size_t)n - 1, '\0');
	WideCharToMultiByte(CP_UTF8, 0, s, -1, &u[0], n, nullptr, nullptr);
	return u;
}

inline std::string BaseName(const std::string& path) {
	size_t s = path.find_last_of("\\/");
	size_t d = path.find_last_of('.');
	const size_t from = (s == std::string::npos) ? 0 : s + 1;
	if (d == std::string::npos || d < from) d = path.size();
	return path.substr(from, d - from);
}
inline std::string DirOf(const std::string& path) {
	const size_t s = path.find_last_of("\\/");
	return (s == std::string::npos) ? std::string(".") : path.substr(0, s);
}
inline std::string ExtOf(const std::string& path) {
	const size_t d = path.find_last_of('.');
	return (d == std::string::npos) ? std::string(".png") : path.substr(d);
}
// 前後の空白を落とす（名前の欄。空白だけの名前を作らせない）
inline std::string Trim(const std::string& s) {
	size_t a = 0, b = s.size();
	while (a < b && s[a] == ' ') ++a;
	while (b > a && s[b - 1] == ' ') --b;
	return s.substr(a, b - a);
}
inline bool StartsWithNoCase(const std::string& s, const char* prefix) {
	for (size_t i = 0; prefix[i]; ++i) {
		if (i >= s.size()) return false;
		char c = s[i];
		if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
		if (c != prefix[i]) return false;
	}
	return true;
}

// ファイル操作はワイド版で行う。パスにもファイル名にも日本語が入る場合ANSI版だと化けて開けないため。
inline bool CopyFileBytes(const std::string& src, const std::string& dst) {
	FILE* in = nullptr; FILE* out = nullptr;
	if (_wfopen_s(&in, ToWide(src).c_str(), L"rb") != 0 || !in) return false;
	if (_wfopen_s(&out, ToWide(dst).c_str(), L"wb") != 0 || !out) {
		fclose(in);
		return false;
	}
	char buf[8192];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), in)) > 0) fwrite(buf, 1, n, out);
	fclose(in); fclose(out);
	return true;
}
inline bool ReadTextFile(const std::string& path, std::string& out) {
	FILE* f = nullptr;
	if (_wfopen_s(&f, ToWide(path).c_str(), L"rb") != 0 || !f) return false;
	char buf[4096]; size_t n;
	out.clear();
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
	fclose(f);
	return true;
}
inline bool WriteTextFile(const std::string& path, const std::string& text) {
	FILE* f = nullptr;
	if (_wfopen_s(&f, ToWide(path).c_str(), L"wb") != 0 || !f) return false;
	fwrite(text.data(), 1, text.size(), f);
	fclose(f);
	return true;
}
inline bool Exists(const std::string& path) {
	return GetFileAttributesW(ToWide(path).c_str()) != INVALID_FILE_ATTRIBUTES;
}
inline void MakeDir(const std::string& path) {
	CreateDirectoryW(ToWide(path).c_str(), nullptr);
}
inline bool MoveDir(const std::string& from, const std::string& to) {
	return MoveFileW(ToWide(from).c_str(), ToWide(to).c_str()) != 0;
}

// フォルダの中身を丸ごと写す・消す（レイアウトは stickers/<名前>/ まで入れ子になる）
inline void CopyDirTree(const std::string& src, const std::string& dst) {
	MakeDir(dst);
	WIN32_FIND_DATAW fd{};
	HANDLE h = FindFirstFileW(ToWide(src + "\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	do {
		if (fd.cFileName[0] == L'.') continue;
		const std::string name = ToUtf8(fd.cFileName);
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) CopyDirTree(src + "\\" + name, dst + "\\" + name);
		else CopyFileBytes(src + "\\" + name, dst + "\\" + name);
	} while (FindNextFileW(h, &fd));
	FindClose(h);
}
inline void RemoveDirTree(const std::string& dir) {
	WIN32_FIND_DATAW fd{};
	HANDLE h = FindFirstFileW(ToWide(dir + "\\*").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			if (fd.cFileName[0] == L'.') continue;
			const std::string full = dir + "\\" + ToUtf8(fd.cFileName);
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveDirTree(full);
			else DeleteFileW(ToWide(full).c_str());
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	RemoveDirectoryW(ToWide(dir).c_str());
}
// フォルダの直下のフォルダ名を集める
inline std::vector<std::string> SubDirs(const std::string& root) {
	std::vector<std::string> out;
	WIN32_FIND_DATAW fd{};
	HANDLE h = FindFirstFileW(ToWide(root + "\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return out;
	do {
		if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.')
			out.push_back(ToUtf8(fd.cFileName));
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	return out;
}
