//============================================================
// HostSettings — 基盤の設定（config/_host/config.json）
//
//   項目を足す時は、ここにメンバと読み書きを足し、設定画面（SettingsPanel）に行を足す。
//   ファイルに無い項目は既定値のまま（古い設定ファイルでも動く）。
//
//   全体の常時描画（検証用）は Ctrl+Alt+G のその場限りの切り替えで、ここには置かない。
//============================================================
#pragma once
#include <string>
#include "ConfigPaths.h"
#include "Json.h"
#include "JsonWriter.h"

struct HostSettings
{
	// 放置したらスリープするまでの秒（0 = 無効）。ロック・画面の消灯では設定に関係なく眠る
	int sleepSeconds = 30 * 60;

	// 設定画面で選べる値と表示。押すたびに次へ進む（最後の次は先頭）
	static int SleepChoiceCount() { return 5; }
	static int SleepChoice(int i) {
		static const int v[] = { 0, 10, 10 * 60, 30 * 60, 60 * 60 };   // 10秒は確認用
		return v[(i % 5 + 5) % 5];
	}
	static const char* SleepLabel(int seconds) {
		switch (seconds) {
		case 0:       return "無効";
		case 10:      return "10秒（確認用）";
		case 10 * 60: return "10分";
		case 30 * 60: return "30分";
		case 60 * 60: return "1時間";
		default:      return "その他";
		}
	}
	// 今の値の次の選択肢（一覧に無い値なら先頭へ）
	static int NextSleepChoice(int seconds) {
		for (int i = 0; i < SleepChoiceCount(); ++i)
			if (SleepChoice(i) == seconds) return SleepChoice(i + 1);
		return SleepChoice(0);
	}

	bool IsDefault() const { return sleepSeconds == HostSettings().sleepSeconds; }

	void Load(const std::wstring& configDir) {
		*this = HostSettings();   // 先に既定へ戻す（ファイルに無い項目は既定のまま）
		std::string text;
		if (!ConfigReadText(ConfigFilePath(configDir, kHostConfigName, L"config.json"), text)) return;
		Json j;
		j.Parse(text);
		sleepSeconds = j.GetInt("sleepSeconds", sleepSeconds);
		if (sleepSeconds < 0) sleepSeconds = 0;
	}

	// 既定と同じならファイルを消す（手で消したのと同じ状態に揃える）
	void Save(const std::wstring& configDir) const {
		const std::wstring path = ConfigFilePath(configDir, kHostConfigName, L"config.json");
		if (IsDefault()) { DeleteFileW(path.c_str()); return; }

		ConfigEnsureOwnerDir(configDir, kHostConfigName);
		JsonWriter w;
		w.BeginObject();
		w.Int("sleepSeconds", sleepSeconds);
		w.EndObject();
		ConfigWriteText(path, w.Result());
	}
};
