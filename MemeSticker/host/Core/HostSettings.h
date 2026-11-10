//============================================================
// HostSettings — 基盤の設定（config/_host/config.json）
//
//   項目を足す時は、ここにメンバと読み書きを足し、設定画面（SettingsPanel）に行を足す。
//   ファイルに無い項目は既定値のまま（古い設定ファイルでも動く）。
//
//   全体の常時描画（検証用）は Ctrl+Alt+G のその場限りの切り替えで、ここには置かない。
//   自動起動は正がレジストリ（AutoStart）なので、config.json には書かない。
//   読み書きの窓口だけここに揃え、設定画面の Save・破棄を他の項目と同じに扱う。
//============================================================
#pragma once
#include <string>
#include <vector>
#include <cstdio>
#include "ConfigPaths.h"
#include "Json.h"
#include "JsonWriter.h"
#include "AutoStart.h"
#include "PluginMeta.h"

struct HostSettings
{
	// PC起動時に自動で起動する（既定は OFF）
	bool autoStart = false;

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

	// 描画の上限（fps。0 = モニターに合わせる）。上限を超えない範囲で、モニターの
	// 書き換えが割り切れる一番高い値で描く（FrameScheduler.h の RenderDivisor）
	int renderLimit = 0;

	static int NextRenderLimit(int limit) {
		static const int v[] = { 0, 60, 30 };
		for (int i = 0; i < 3; ++i) if (v[i] == limit) return v[(i + 1) % 3];
		return v[0];
	}
	// 設定画面の表示。実際に何fpsになるかも並べる（例：「60（このモニターでは48）」）
	static std::string RenderLimitLabel(int limit, int refreshHz) {
		char buf[64];
		if (limit <= 0) {
			if (refreshHz > 0) sprintf_s(buf, "モニターに合わせる（%d）", refreshHz);
			else               sprintf_s(buf, "モニターに合わせる");
			return buf;
		}
		const int divisor = (refreshHz > 0 && limit < refreshHz) ? (refreshHz + limit - 1) / limit : 1;
		const double fps = refreshHz > 0 ? (double)refreshHz / divisor : (double)limit;
		if (refreshHz > 0 && (int)(fps + 0.5) != limit) sprintf_s(buf, "%d（このモニターでは%.4g）", limit, fps);
		else                                            sprintf_s(buf, "%d", limit);
		return buf;
	}

	// 読み込まない中身の注意（plugin.json の contentTags）。既定は性的表現だけ。
	// 苦手な人が避けられるようにする物で、見たい人は自分で外す
	std::vector<std::string> blockedTags = PluginMeta::DefaultBlocked();

	bool IsTagBlocked(const std::string& tag) const {
		for (const std::string& t : blockedTags) if (t == tag) return true;
		return false;
	}
	void SetTagBlocked(const std::string& tag, bool blocked) {
		std::vector<std::string> out;
		for (const std::string& t : blockedTags) if (t != tag) out.push_back(t);
		if (blocked) out.push_back(tag);
		blockedTags = out;
	}

	bool IsDefault() const {
		const HostSettings d;
		return sleepSeconds == d.sleepSeconds && renderLimit == d.renderLimit   // autoStart はファイルに無い
			&& SameTags(blockedTags, d.blockedTags);
	}
	// 並びに関係なく、同じタグの組か
	static bool SameTags(const std::vector<std::string>& a, const std::vector<std::string>& b) {
		if (a.size() != b.size()) return false;
		for (const std::string& t : a) {
			bool found = false;
			for (const std::string& u : b) if (u == t) found = true;
			if (!found) return false;
		}
		return true;
	}

	void Load(const std::wstring& configDir) {
		*this = HostSettings();   // 先に既定へ戻す（ファイルに無い項目は既定のまま）
		autoStart = AutoStart::IsEnabled();
		std::string text;
		if (!ConfigReadText(ConfigFilePath(configDir, kHostConfigName, L"config.json"), text)) return;
		Json j;
		j.Parse(text);
		sleepSeconds = j.GetInt("sleepSeconds", sleepSeconds);
		if (sleepSeconds < 0) sleepSeconds = 0;
		renderLimit = j.GetInt("renderLimit", renderLimit);
		if (renderLimit < 0) renderLimit = 0;
		// 書いていなければ既定のまま（空の文字＝全部読み込む、と区別する）
		if (j.Has("blockedTags")) blockedTags = PluginMeta::SplitTags(j.GetString("blockedTags"));
	}

	// 既定と同じならファイルを消す（手で消したのと同じ状態に揃える）
	void Save(const std::wstring& configDir) const {
		if (autoStart != AutoStart::IsEnabled()) AutoStart::SetEnabled(autoStart);

		const std::wstring path = ConfigFilePath(configDir, kHostConfigName, L"config.json");
		if (IsDefault()) { DeleteFileW(path.c_str()); return; }

		ConfigEnsureOwnerDir(configDir, kHostConfigName);
		JsonWriter w;
		w.BeginObject();
		w.Int("sleepSeconds", sleepSeconds);
		w.Int("renderLimit", renderLimit);
		w.Str("blockedTags", PluginMeta::JoinTags(blockedTags));   // "sexual,violence"（並びに意味は無い）
		w.EndObject();
		ConfigWriteText(path, w.Result());
	}
};
