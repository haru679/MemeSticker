//============================================================
// PluginSettings — プラグインの既定値（defaults）と、ユーザーの変更差分
//
//   plugin.json（作者の既定・読むだけ）
//     "defaults": {
//       "autoStart": true,                                   … 値だけ＝ユーザーが変えられる
//       "keepUpdating": { "value": false, "locked": true }   … 作者が固定（設定画面で触れない）
//     }
//   config/<name>/config.json（ユーザーの変更差分・基盤が書く）
//     { "defaults": { "autoStart": false } }
//
//   実際に使う値 ＝ 固定なら作者の値、そうでなければ差分があれば差分、無ければ作者の値。
//   作者が後から固定に変えても、保存済みの差分は消さずに残す（適用だけしない）。
//   固定を外せば、ユーザーの設定がそのまま戻る。
//
//   純粋なデータと計算だけ。ファイルの読み書きは呼ぶ側が行う（テストで文字列を渡せる）。
//============================================================
#pragma once
#include <string>
#include "Json.h"
#include "JsonWriter.h"

// 既定値1項目ぶん
struct DefaultSetting
{
	bool def = false;            // 作者の既定
	bool locked = false;         // 作者が固定したか
	bool hasOverride = false;    // ユーザーの差分があるか
	bool overrideValue = false;  // ユーザーの差分の値

	bool Effective() const { return (!locked && hasOverride) ? overrideValue : def; }

	// plugin.json から作者の既定を読む。値だけの書き方と {value, locked} の両方を受ける。
	void ReadDefault(const Json& meta, const std::string& key, bool fallback) {
		const std::string base = "defaults." + key;
		if (meta.Has(base + ".value")) {
			def = meta.GetBool(base + ".value", fallback);
			locked = meta.GetBool(base + ".locked", false);
		}
		else {
			def = meta.GetBool(base, fallback);
			locked = false;
		}
	}

	// config からユーザーの差分を読む（無ければ差分なし）。
	void ReadOverride(const Json& config, const std::string& key) {
		const std::string k = "defaults." + key;
		hasOverride = config.Has(k);
		overrideValue = hasOverride ? config.GetBool(k, def) : false;
	}

	// ユーザーが値を変えた。作者の既定と同じなら差分は持たない（既定に戻したのと同じ）。
	// 固定された項目は変えられない（false を返す）。
	bool Set(bool value) {
		if (locked) return false;
		hasOverride = (value != def);
		overrideValue = value;
		return true;
	}

	// 既定に戻す。固定された項目は、残してある差分ごと触らない。
	bool Reset() {
		if (locked) return false;
		hasOverride = false;
		return true;
	}
};

// 基盤が知っている既定値の項目。設定画面の表示名と、反映のタイミングの注記も持つ。
// プラグインが独自に持つ設定項目（plugin.json の "settings"）は、別の仕組みで後から足す。
struct DefaultSettingKey {
	const char* key;
	const char* label;
	const char* note;
	bool fallback;          // plugin.json に書かれていない時の値
};

inline const DefaultSettingKey* DefaultSettingKeys(int& count)
{
	static const DefaultSettingKey keys[] = {
		{ "autoStart",    "起動時に自動で開始する",         "次に基盤を起動した時から反映", true  },
		{ "focusOnStart", "起動したら操作できる状態にする", "次にこのプラグインを起動した時から反映", false },
		{ "keepUpdating", "退避中も動き続ける",             "すぐ反映", false },
		// 描画の最適化に参加しているプラグイン（updatePolicy が onEvent / manual）を、
		// 毎フレーム描く扱いに戻す。表示が更新されない時の切り分けや、相性が悪い時の逃げ道。
		// 描く回数を増やす方向にしか変えないので、ユーザーが触っても表示は壊れない。
		{ "forceContinuous", "常時描画にする（描画の最適化をしない）", "表示が更新されない時の切り分け用。すぐ反映", false },
	};
	count = (int)(sizeof(keys) / sizeof(keys[0]));
	return keys;
}

// 差分を config の形で書く。差分が1つも無ければ空文字（呼ぶ側がファイルを消す）。
// 固定されていて今は使われない差分も書き残す（固定が外れた時に戻せるように）。
inline std::string WriteDefaultOverrides(const DefaultSetting* settings, int count)
{
	int keyCount = 0;
	const DefaultSettingKey* keys = DefaultSettingKeys(keyCount);
	bool any = false;
	for (int i = 0; i < count && i < keyCount; ++i) if (settings[i].hasOverride) any = true;
	if (!any) return std::string();

	JsonWriter w;
	w.BeginObject();
	w.BeginObject("defaults");
	for (int i = 0; i < count && i < keyCount; ++i)
		if (settings[i].hasOverride) w.Bool(keys[i].key, settings[i].overrideValue);
	w.EndObject();
	w.EndObject();
	return w.Result();
}
