//============================================================
// Json — plugin.json / config 用の最小JSONパーサ
//
//   この作品で必要な範囲だけを扱う。外部ライブラリを増やさないための自前実装。
//     ・文字列   "name": "WordShot"
//     ・真偽値   "autoStart": true
//     ・整数     "version": 2
//     ・1段のネスト "defaults": { ... }
//   配列・小数・深いネストは扱わない（必要になった時点でライブラリ導入を検討）。
//
//   値は「フラットなキー」で引く。ネストは '.' で繋ぐ：
//     name              → "WordShot"
//     defaults.autoStart → true
//
//   壊れた入力でも例外は投げず、取れたところまでを保持する（常駐アプリなので
//   不正なDLL同梱ファイルで基盤が落ちないことを優先）。
//
//   純粋な文字列処理のため Windows 非依存。GoogleTestで単体検証できる。
//============================================================
#pragma once
#include <string>
#include <unordered_map>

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

	// 整数として取得。数字として読めなければ def
	int GetInt(const std::string& key, int def = 0) const {
		auto it = m_values.find(key);
		if (it == m_values.end()) return def;
		const std::string& v = it->second;
		if (v.empty()) return def;
		size_t p = (v[0] == '-') ? 1 : 0;
		if (p >= v.size()) return def;
		for (size_t k = p; k < v.size(); ++k)
			if (v[k] < '0' || v[k] > '9') return def;
		return std::stoi(v);
	}

	// 保持している全キー（デバッグ・列挙用）
	const std::unordered_map<std::string, std::string>& Values() const { return m_values; }

private:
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

	// 素の値（true/false/数値）を読む。区切りの手前まで
	static void ReadBare(const std::string& s, size_t& i, std::string& out) {
		out.clear();
		while (i < s.size()) {
			char c = s[i];
			if (c == ',' || c == '}' || c == ' ' || c == '\t' ||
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
			else if (s[i] == '[') {            // 配列は非対応：中身を読み飛ばす
				int depth = 0;
				while (i < s.size()) {
					if (s[i] == '[') ++depth;
					else if (s[i] == ']') { --depth; if (depth == 0) { ++i; break; } }
					++i;
				}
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
