//============================================================
// ConfigPaths — ユーザーの物（設定・保存データ）の置き場所
//
//   ユーザーの物は全部 user\ に集める。配布物（exe・assets・plugins\）と分けておくと、
//   配る時は user\ を除くだけ、更新は user\ に触らないだけ、引き継ぎは user\ を持っていくだけで済む。
//     user\config\  … 設定（下の通り）
//     user\data\<name>\ … プラグインの保存データ（GetDataDir）
//
//   設定は持ち主ごとにフォルダを分ける（以下の config は user\config）：
//     config/_host/config.json     … 基盤の設定
//     config/_host/hotkey.json     … 基盤のホットキーの差分
//     config/<name>/config.json    … プラグインの既定値の差分
//     config/<name>/hotkey.json    … プラグインのホットキーの差分
//   <name> は plugin.json の name（変わらないID）。displayName は変わり得るので使わない。
//   基盤を "_host" にしているのは、プラグインの name と被らないようにするため。
//
//   フォルダごと消せば、その持ち主の設定が既定に戻る。DLLを消す時に一緒に消せる。
//
//   以前は config 直下に <name>_hotkey.json / host_hotkey.json を置いていた。
//   読む時は新しい場所を優先し、無ければ以前の場所を読む。書く時は新しい場所へ書き、
//   以前のファイルは消す（1回保存すれば移行が終わる）。
//============================================================
#pragma once
#include <windows.h>
#include <string>
#include <fstream>
#include <sstream>

const wchar_t* const kHostConfigName = L"_host";

// UTF-8 → ワイド文字（name をフォルダ名にするため）
inline std::wstring ConfigWide(const std::string& utf8)
{
	if (utf8.empty()) return std::wstring();
	const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), nullptr, 0);
	if (len <= 0) return std::wstring();
	std::wstring w((size_t)len, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), &w[0], len);
	return w;
}

// ユーザーの物の置き場所（exe のフォルダ\user）。以前は exe の隣に config\ を置いていたので、
// あれば user\config\ へ移す（1回だけ。同じドライブなので名前の付け替えで済む）
inline std::wstring UserDirPrepare(const std::wstring& exeDir)
{
	const std::wstring user = exeDir + L"\\user";
	CreateDirectoryW(user.c_str(), nullptr);
	const std::wstring oldConfig = exeDir + L"\\config", newConfig = user + L"\\config";
	if (GetFileAttributesW(oldConfig.c_str()) != INVALID_FILE_ATTRIBUTES &&
		GetFileAttributesW(newConfig.c_str()) == INVALID_FILE_ATTRIBUTES)
		MoveFileExW(oldConfig.c_str(), newConfig.c_str(), 0);
	return user;
}

inline bool ConfigFileExists(const std::wstring& path)
{
	const DWORD a = GetFileAttributesW(path.c_str());
	return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// config/<owner>/<file>
inline std::wstring ConfigFilePath(const std::wstring& configDir, const std::wstring& owner,
                                   const wchar_t* file)
{
	return configDir + L"\\" + owner + L"\\" + file;
}

// 書く前に呼ぶ。config/ と config/<owner>/ が無ければ作る
inline void ConfigEnsureOwnerDir(const std::wstring& configDir, const std::wstring& owner)
{
	CreateDirectoryW(configDir.c_str(), nullptr);
	CreateDirectoryW((configDir + L"\\" + owner).c_str(), nullptr);
}

// 以前のホットキーの差分の置き場所
inline std::wstring ConfigLegacyHotkeyPath(const std::wstring& configDir, const std::wstring& owner)
{
	if (owner == kHostConfigName) return configDir + L"\\host_hotkey.json";
	return configDir + L"\\" + owner + L"_hotkey.json";
}

// ホットキーの差分を読む場所。新しい場所に無ければ以前の場所（移行のため）
inline std::wstring ConfigHotkeyReadPath(const std::wstring& configDir, const std::wstring& owner)
{
	const std::wstring now = ConfigFilePath(configDir, owner, L"hotkey.json");
	if (ConfigFileExists(now)) return now;
	const std::wstring old = ConfigLegacyHotkeyPath(configDir, owner);
	if (ConfigFileExists(old)) return old;
	return now;
}

// テキストファイルの読み書き（設定の保存・読込の時だけ。フレーム毎には呼ばない）
inline bool ConfigReadText(const std::wstring& path, std::string& out)
{
	std::ifstream f(path, std::ios::binary);
	if (!f) return false;
	std::ostringstream ss;
	ss << f.rdbuf();
	out = ss.str();
	return true;
}

inline bool ConfigWriteText(const std::wstring& path, const std::string& text)
{
	std::ofstream f(path, std::ios::binary | std::ios::trunc);
	if (!f) return false;
	f.write(text.data(), (std::streamsize)text.size());
	return (bool)f;
}
