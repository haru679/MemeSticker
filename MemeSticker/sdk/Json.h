//============================================================
// Json — plugin.json / config 用の最小JSONパーサ
//
//   この作品で必要な範囲だけを扱う。外部ライブラリを増やさないための自前実装。
//     ・文字列   "name": "WordShot"
//     ・真偽値   "autoStart": true
//     ・整数     "version": 2
//     ・ネスト   "defaults": { ... }
//     ・配列     "hotkeys": [ { ... }, { ... } ]
//   小数は扱わない（必要になった時点でライブラリ導入を検討）。
//
//   値は「フラットなキー」で引く。ネストは '.'、配列は添字で繋ぐ：
//     name               → "WordShot"
//     defaults.autoStart → true
//     hotkeys.0.id       → "quit"
//   配列の要素数は ArrayCount("hotkeys") で取る。
//
//   壊れた入力でも例外は投げず、取れたところまでを保持する（常駐アプリなので
//   不正なDLL同梱ファイルで基盤が落ちないことを優先）。
//
//   純粋な文字列処理のため Windows 非依存。GoogleTestで単体検証できる。
//============================================================
#pragma once
#include <string>
#include <unordered_map>
#include <climits>
#include <cfloat>
#include <cstdlib>

class Json
{
public:
	// JSON文字列を読む。壊れていても落ちず、読めた分だけ保持する。
	// 戻り値：構文的に最後まで読めたか（false でも取得済みの値は使える）
	bool Parse(const std::string& text) {
		m_values.clear();
		size_t i = 0;
		SkipWs(text, i);
		if (i >= text.size() || text[i] != '{') return false;
		++i;
		return ParseObject(text, i, "");
	}

	// キーの有無
	bool Has(const std::string& key) const {
		return m_values.find(key) != m_values.end();
	}

	// 文字列として取得。無ければ def
	std::string GetString(const std::string& key, const std::string& def = "") const {
		auto it = m_values.find(key);
		return (it == m_values.end()) ? def : it->second;
	}

	// 真偽値として取得。"true" のみ true 扱い。無ければ def
	bool GetBool(const std::string& key, bool def = false) const {
		auto it = m_values.find(key);
		if (it == m_values.end()) return def;
		return it->second == "true";
	}

	// 整数として取得。数字として読めなければ def。int に入らない数は端に丸める
	//（std::stoi は桁あふれで例外を投げるので使わない）
	int GetInt(const std::string& key, int def = 0) const {
		auto it = m_values.find(key);
		if (it == m_values.end()) return def;
		const std::string& v = it->second;
		if (v.empty()) return def;
		const bool neg = v[0] == '-';
		size_t p = neg ? 1 : 0;
		if (p >= v.size()) return def;
		const long long cap = (long long)INT_MAX + 1;   // これを超えたら、先を読んでも丸めた値は同じ
		long long n = 0;
		for (; p < v.size(); ++p) {
			if (v[p] < '0' || v[p] > '9') return def;
			if (n < cap) n = n * 10 + (v[p] - '0');
		}
		if (neg) n = -n;
		if (n > INT_MAX) return INT_MAX;
		if (n < INT_MIN) return INT_MIN;
		return (int)n;
	}

	// 小数として取得。数字として読めなければ def。float に入らない数は端に丸める
	//（std::stof は桁あふれで例外を投げるので、例外を投げない strtod で読む）
	float GetFloat(const std::string& key, float def = 0.0f) const {
		auto it = m_values.find(key);
		if (it == m_values.end()) return def;
		const std::string& v = it->second;
		if (v.empty()) return def;

		size_t p = (v[0] == '-') ? 1 : 0;
		bool dot = false, digit = false;
		for (size_t k = p; k < v.size(); ++k) {
			if (v[k] == '.') { if (dot) return def; dot = true; continue; }
			if (v[k] < '0' || v[k] > '9') return def;
			digit = true;
		}
		if (!digit) return def;
		const double d = std::strtod(v.c_str(), nullptr);
		if (d > FLT_MAX) return FLT_MAX;
		if (d < -FLT_MAX) return -FLT_MAX;
		return (float)d;
	}

	// 配列の要素数（無ければ0）。要素は key.0.xxx / key.1.xxx で引く。
	int ArrayCount(const std::string& key) const {
		auto it = m_values.find(key + kCountSuffix);
		return (it == m_values.end()) ? 0 : GetInt(key + kCountSuffix, 0);
	}

	// 保持している全キー（デバッグ・列挙用）
	const std::unordered_map<std::string, std::string>& Values() const { return m_values; }

private:
	// 配列の要素数を入れるキーの目印。通常のキー名には使わない文字にしておく。
	static constexpr const char* kCountSuffix = ".#";

	// '[' の中身を読む。要素は prefix.0 / prefix.1 … の形で保持する。
	// オブジェクトの配列なら prefix.0.name のように繋がる。
	bool ParseArray(const std::string& s, size_t& i, const std::string& prefix) {
		int n = 0;
		for (;;) {
			SkipWs(s, i);
			if (i >= s.size()) return false;
			if (s[i] == ']') {
				++i;
				m_values[prefix + kCountSuffix] = std::to_string(n);
				return true;
			}
			if (s[i] == ',') { ++i; continue; }

			const std::string item = prefix + "." + std::to_string(n);
			if (s[i] == '{') {                 // オブジェクトの要素
				++i;
				if (!ParseObject(s, i, item + ".")) return false;
			}
			else if (s[i] == '"') {            // 文字列の要素
				std::string val;
				if (!ReadString(s, i, val)) return false;
				m_values[item] = val;
			}
			else if (s[i] == '[') {            // 入れ子の配列
				++i;
				if (!ParseArray(s, i, item)) return false;
			}
			else {                             // true/false/数値
				std::string val;
				ReadBare(s, i, val);
				if (val.empty()) return false;
				m_values[item] = val;
			}
			++n;
		}
	}

	static void SkipWs(const std::string& s, size_t& i) {
		while (i < s.size() &&
			(s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
	}

	// "..." を読む。エスケープは \" \\ \n \t のみ対応
	static bool ReadString(const std::string& s, size_t& i, std::string& out) {
		if (i >= s.size() || s[i] != '"') return false;
		++i;
		out.clear();
		while (i < s.size()) {
			char c = s[i];
			if (c == '"') { ++i; return true; }
			if (c == '\\' && i + 1 < s.size()) {
				char e = s[i + 1];
				if (e == '"')       out += '"';
				else if (e == '\\') out += '\\';
				else if (e == 'n')  out += '\n';
				else if (e == 't')  out += '\t';
				else                out += e;   // 未対応のエスケープはそのまま
				i += 2;
				continue;
			}
			out += c;
			++i;
		}
		return false;   // 閉じ引用符が無い
	}

	// 素の値（true/false/数値）を読む。区切りの手前まで。
	// 配列の最後の要素は ']' で終わるので、これも区切りに含める。
	static void ReadBare(const std::string& s, size_t& i, std::string& out) {
		out.clear();
		while (i < s.size()) {
			char c = s[i];
			if (c == ',' || c == '}' || c == ']' || c == ' ' || c == '\t' ||
				c == '\r' || c == '\n') break;
			out += c;
			++i;
		}
	}

	// '{' の中身を読む。prefix はネストのキー接頭辞（"defaults." など）
	bool ParseObject(const std::string& s, size_t& i, const std::string& prefix) {
		for (;;) {
			SkipWs(s, i);
			if (i >= s.size()) return false;
			if (s[i] == '}') { ++i; return true; }   // 空 or 終端
			if (s[i] == ',') { ++i; continue; }

			// キー
			std::string key;
			if (!ReadString(s, i, key)) return false;
			SkipWs(s, i);
			if (i >= s.size() || s[i] != ':') return false;
			++i;
			SkipWs(s, i);
			if (i >= s.size()) return false;

			const std::string full = prefix + key;

			if (s[i] == '"') {                 // 文字列
				std::string val;
				if (!ReadString(s, i, val)) return false;
				m_values[full] = val;
			}
			else if (s[i] == '{') {            // ネスト（1段だけ想定）
				++i;
				if (!ParseObject(s, i, full + ".")) return false;
			}
			else if (s[i] == '[') {            // 配列
				++i;
				if (!ParseArray(s, i, full)) return false;
			}
			else {                             // true/false/数値
				std::string val;
				ReadBare(s, i, val);
				if (val.empty()) return false;
				m_values[full] = val;
			}
		}
	}

	std::unordered_map<std::string, std::string> m_values;   // "a.b" → 値
};
