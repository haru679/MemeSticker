//============================================================
// HostSettings — 基盤の設定（config/_host/config.json）
//
//   項目を足す時は、ここにメンバと読み書きを足し、設定画面（SettingsPanel）に行を足す。
//   ファイルに無い項目は既定値のまま（古い設定ファイルでも動く）。
//
//   今は項目が無い。3段階目のスリープ（無効／30分／1時間…）をここに足す予定。
//   全体の常時描画（検証用）は Ctrl+Alt+G のその場限りの切り替えで、保存しない。
//============================================================
#pragma once
#include <string>
#include "ConfigPaths.h"
#include "Json.h"
#include "JsonWriter.h"

struct HostSettings
{
	void Load(const std::wstring& configDir) {
		*this = HostSettings();   // 先に既定へ戻す（ファイルに無い項目は既定のまま）
		std::string text;
		if (!ConfigReadText(ConfigFilePath(configDir, kHostConfigName, L"config.json"), text)) return;
		Json j;
		j.Parse(text);
		(void)j;   // 項目を足したらここで読む
	}

	// 既定と同じならファイルを消す（手で消したのと同じ状態に揃える）
	void Save(const std::wstring& configDir) const {
		const std::wstring path = ConfigFilePath(configDir, kHostConfigName, L"config.json");
		DeleteFileW(path.c_str());   // 項目が無いので、常に既定と同じ
	}
};
