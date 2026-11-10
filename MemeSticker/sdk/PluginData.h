//============================================================
// PluginData — 保存データの置き場所を得る・前の版の置き場所から移す
//
//   プラグインのフォルダ（GetPluginDir）は配布物の置き場。更新で上書きされ、配る時に
//   そのまま渡される。ユーザーが作った物・遊んだ記録はそこに置かず、保存データの置き場所
//  （GetDataDir ＝ user\data\<name>）に置く。こちらは更新でも配る時にも触られず、
//   引き継ぎでまとめて持ち出される。
//
//   使い方（OnInit で）：
//     const std::string pluginDir = …GetPluginDir…;
//     st->dataDir = MsDataDir(host, pluginDir);
//     MsMoveToDataDir(pluginDir, st->dataDir, { "saves", "settings.json" });   // 前の版の分を移す
//============================================================
#pragma once
#include <windows.h>
#include <string>
#include <initializer_list>
#include "Plugin.h"

// 保存データの置き場所（UTF-8・末尾に \ なし）。取れない時はプラグインのフォルダを返す
// （保存はできる。配る時に混ざるだけ）
inline std::string MsDataDir(const HostApi* host, const std::string& pluginDir)
{
	char buf[1024] = {};
	if (host && host->system && host->system->GetDataDir &&
		host->system->GetDataDir(host->host, buf, (int)sizeof(buf)))
		return buf;
	return pluginDir;
}

// 前の版でプラグインのフォルダに置いていた物（ファイルでもフォルダでもよい）を、保存データの
// 置き場所へ移す。移し先に同じ名前の物がある時は触らない（新しい方を残す）。毎回呼んでよい
// （移す物が無ければ何もしない）。
inline void MsMoveToDataDir(const std::string& pluginDir, const std::string& dataDir,
	std::initializer_list<const char*> names)
{
	if (pluginDir.empty() || dataDir.empty() || pluginDir == dataDir) return;
	auto wide = [](const std::string& s) {
		if (s.empty()) return std::wstring();
		const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
		std::wstring w((size_t)(n > 0 ? n : 0), L'\0');
		if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
		return w;
	};
	const std::wstring from = wide(pluginDir), to = wide(dataDir);
	for (const char* name : names) {
		const std::wstring n = wide(name);
		const std::wstring src = from + L"\\" + n, dst = to + L"\\" + n;
		if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
		if (GetFileAttributesW(dst.c_str()) != INVALID_FILE_ATTRIBUTES) continue;
		// 同じドライブの中なので、フォルダも名前の付け替えだけで移る（中身を写さない）
		MoveFileExW(src.c_str(), dst.c_str(), 0);
	}
}
