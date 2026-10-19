//============================================================
// SaveCodec — GameState / DisplaySettings と JSON 文字列の相互変換
//
//   ファイルの読み書きはしない（それは DLL 側の SaveFile.h）。ここは文字列だけを扱うので、
//   Windows に依存せず GoogleTest で「書いて読むと元に戻る」「壊れていても落ちない」を確かめられる。
//
//   数値の決まり：基盤の JSON は32bitの整数しか正確に扱えない。
//     ・稼働時間は ms のまま書くと約24.8日で溢れるので、「秒」と「1秒未満の端数(ms)」の
//       2つの整数に分けて書く。秒なら約68年持ち、端数も書くので保存と読み込みで時間がずれない。
//     ・数値の読み取りに Json::GetInt は使わない。桁あふれする数で std::stoi が例外を投げるため。
//       壊れたファイルでも落ちないように、ReadNonNegInt で上限に丸めて読む。
//============================================================
#pragma once
#include "GameState.h"
#include "Json.h"
#include "JsonWriter.h"
#include <string>
#include <climits>

namespace SaveCodec {

// セーブの版。GameState の形を変えたら上げ、DecodeSave に古い版の読み替えを書く。
constexpr int kSaveVersion = 1;
constexpr int kSettingsVersion = 1;

// 0以上の整数を読む。無い・数字でない・マイナスなら def。INT_MAX を超えたら INT_MAX に丸める。
inline int ReadNonNegInt(const Json& j, const std::string& key, int def) {
	if (!j.Has(key)) return def;
	const std::string v = j.GetString(key);
	if (v.empty()) return def;
	long long n = 0;
	for (char c : v) {
		if (c < '0' || c > '9') return def;
		n = n * 10 + (c - '0');
		if (n > INT_MAX) return INT_MAX;
	}
	return (int)n;
}

// 符号付きの整数を読む。無い・数字でないなら def。int の範囲外は端に丸める。
inline int ReadInt(const Json& j, const std::string& key, int def) {
	if (!j.Has(key)) return def;
	const std::string v = j.GetString(key);
	size_t i = 0;
	bool neg = false;
	if (!v.empty() && v[0] == '-') { neg = true; i = 1; }
	if (i >= v.size()) return def;
	long long n = 0;
	for (; i < v.size(); ++i) {
		const char c = v[i];
		if (c < '0' || c > '9') return def;
		n = n * 10 + (c - '0');
		if (n > (long long)INT_MAX + 1) break;   // これ以上は見ても同じ
	}
	if (neg) n = -n;
	if (n > INT_MAX) return INT_MAX;
	if (n < INT_MIN) return INT_MIN;
	return (int)n;
}

//--- セーブ ------------------------------------------------------

inline std::string EncodeSave(const GameState& s) {
	const int64_t ms = (s.playMs < 0) ? 0 : s.playMs;
	int64_t sec = ms / 1000;
	int     rem = (int)(ms % 1000);
	if (sec > INT_MAX) { sec = INT_MAX; rem = 999; }   // 68年を超えたら止める

	JsonWriter w;
	w.BeginObject();
	w.Int("version", kSaveVersion);
	w.Int("money", (s.money < 0) ? 0 : s.money);
	w.BeginObject("playTime");
	w.Int("sec", (int)sec);
	w.Int("ms", rem);
	w.EndObject();
	w.EndObject();
	return w.Result();
}

// 読めたら true を返し、out を書き換える。
// 読めない（JSONとして壊れている・版が無い・このビルドより新しい版）なら false で、out は変えない。
// 項目が足りないだけなら、足りない所を初期値にして読む。
inline bool DecodeSave(const std::string& text, GameState& out) {
	Json j;
	if (!j.Parse(text)) return false;

	const int ver = ReadNonNegInt(j, "version", 0);
	if (ver < 1 || ver > kSaveVersion) return false;

	GameState s;
	s.money = ReadNonNegInt(j, "money", 0);
	const int sec = ReadNonNegInt(j, "playTime.sec", 0);
	int rem = ReadNonNegInt(j, "playTime.ms", 0);
	if (rem > 999) rem = 0;
	s.playMs = (int64_t)sec * 1000 + rem;

	out = s;
	return true;
}

//--- 表示の設定 --------------------------------------------------

inline std::string EncodeSettings(const DisplaySettings& d) {
	JsonWriter w;
	w.BeginObject();
	w.Int("version", kSettingsVersion);
	w.Bool("desktopVisible", d.desktopVisible);
	w.Bool("cracksVisible", d.cracksVisible);
	if (d.desktopPanel.custom) {   // 既定の位置のままなら書かない（基盤の layout.json と同じ）
		w.BeginObject("desktopPanel");
		w.Int("anchor", d.desktopPanel.anchor);
		w.Int("x", d.desktopPanel.offX);
		w.Int("y", d.desktopPanel.offY);
		w.EndObject();
	}
	w.EndObject();
	return w.Result();
}

// 設定は壊れていても困らないので、読めた所だけ使い、残りは既定にする。
inline DisplaySettings DecodeSettings(const std::string& text) {
	Json j;
	j.Parse(text);
	DisplaySettings d;
	d.desktopVisible = j.GetBool("desktopVisible", d.desktopVisible);
	d.cracksVisible  = j.GetBool("cracksVisible", d.cracksVisible);
	const int a = ReadInt(j, "desktopPanel.anchor", -1);
	if (a >= 0 && a <= 8) {   // 壊れた値なら既定の位置のまま
		d.desktopPanel.custom = true;
		d.desktopPanel.anchor = a;
		d.desktopPanel.offX = ReadInt(j, "desktopPanel.x", 0);
		d.desktopPanel.offY = ReadInt(j, "desktopPanel.y", 0);
	}
	return d;
}

} // namespace SaveCodec
