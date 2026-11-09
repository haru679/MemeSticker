//============================================================
// JsonWriter — Json.h で読める形を書き出すための最小ライター
//
//   Json.h が読める範囲だけを書く（文字列・真偽値・整数・ネスト・配列）。
//   小数は扱わない。読む側と対になっているので、書いたものは必ず読める。
//
//   手で文字列を組み立てると、カンマの付け忘れ・引用符のエスケープ漏れが
//   必ず起きる。配置データのように「配列の中にオブジェクト」が入る形では
//   特に崩れやすいので、積むだけで正しい形になるものを用意する。
//
//   使い方：
//     JsonWriter w;
//     w.BeginObject();
//       w.Str("name", "cat");
//       w.BeginArray("items");
//         w.BeginObject();
//           w.Str("id", "a"); w.Int("x", 10);
//         w.EndObject();
//       w.EndArray();
//     w.EndObject();
//     std::string s = w.Result();
//
//   配列の中では key を渡さない（渡しても無視される）。
//   純粋な文字列処理のため Windows 非依存。GoogleTestで単体検証できる。
//============================================================
#pragma once
#include <string>
#include <vector>
#include <cstdio>

class JsonWriter
{
public:
	// オブジェクトを開く。key を渡すと "key": { … }、省略すると { … }
	JsonWriter& BeginObject(const char* key = nullptr) {
		Prefix(key);
		m_out += "{\n";
		Push(false);
		return *this;
	}

	JsonWriter& EndObject() {
		Pop();
		Indent();
		m_out += "}";
		return *this;
	}

	// 配列を開く。中身はオブジェクトでも値でもよい。
	JsonWriter& BeginArray(const char* key = nullptr) {
		Prefix(key);
		m_out += "[\n";
		Push(true);
		return *this;
	}

	JsonWriter& EndArray() {
		Pop();
		Indent();
		m_out += "]";
		return *this;
	}

	JsonWriter& Str(const char* key, const std::string& value) {
		Prefix(key);
		m_out += "\"" + Escape(value) + "\"";
		return *this;
	}

	JsonWriter& Int(const char* key, int value) {
		Prefix(key);
		m_out += ToDec(value);
		return *this;
	}

	// 小数。倍率など、整数では足りないもの向け。桁は落として短く書く。
	JsonWriter& Num(const char* key, float value) {
		Prefix(key);
		char buf[32];
		sprintf_s(buf, "%.4g", (double)value);
		m_out += buf;
		return *this;
	}

	JsonWriter& Bool(const char* key, bool value) {
		Prefix(key);
		m_out += value ? "true" : "false";
		return *this;
	}

	// 出来上がった本文。末尾に改行を1つ付ける（テキストファイルの作法）。
	std::string Result() const { return m_out + "\n"; }

	// 開いた階層が全て閉じているか。閉じ忘れの検出用（保存前の確認）。
	bool IsBalanced() const { return m_levels.empty(); }

private:
	struct Level { bool isArray; bool hasItem; };

	void Push(bool isArray) { m_levels.push_back(Level{ isArray, false }); }

	void Pop() {
		if (!m_levels.empty()) {
			const bool had = m_levels.back().hasItem;
			m_levels.pop_back();
			if (had) m_out += "\n";   // 中身があった時だけ改行して閉じ括弧を下げる
		}
	}

	// 区切りと字下げ、必要ならキーを書く。
	// 「直前に要素があればカンマ」を1箇所に集約して、付け忘れを構造的に防ぐ。
	void Prefix(const char* key) {
		if (!m_levels.empty()) {
			Level& lv = m_levels.back();
			if (lv.hasItem) m_out += ",\n";
			lv.hasItem = true;
		}
		Indent();
		// 配列の中は名前を持たない。オブジェクトの中だけ "key": を付ける。
		const bool inArray = !m_levels.empty() && m_levels.back().isArray;
		if (key && !inArray) m_out += "\"" + Escape(key) + "\": ";
	}

	void Indent() {
		for (size_t i = 0; i < m_levels.size(); ++i) m_out += "  ";
	}

	// JSONで意味を持つ文字を逃がす。制御文字はそのまま書くと壊れるので \u 形式。
	static std::string Escape(const std::string& s) {
		std::string r;
		r.reserve(s.size());
		for (char ch : s) {
			const unsigned char c = (unsigned char)ch;
			switch (ch) {
			case '\"': r += "\\\""; break;
			case '\\': r += "\\\\"; break;
			case '\n': r += "\\n";  break;
			case '\r': r += "\\r";  break;
			case '\t': r += "\\t";  break;
			default:
				if (c < 0x20) {
					static constexpr char kHex[17] = "0123456789abcdef";   // 大きさを型に持たせて、範囲外を読まないと分かるように
					r += "\\u00";
					r += kHex[(c >> 4) & 0xF];
					r += kHex[c & 0xF];
				}
				else {
					r += ch;   // UTF-8のマルチバイトはそのまま通す
				}
			}
		}
		return r;
	}

	// std::to_string を使わずに書く（環境差を持ち込まないため）。
	// 下の位から積んで最後に裏返す（固定の大きさの配列を使わないので、範囲外の心配が無い）
	static std::string ToDec(int v) {
		if (v == 0) return "0";
		const bool neg = v < 0;
		unsigned int u = neg ? (unsigned int)(-(long long)v) : (unsigned int)v;
		std::string r;
		while (u > 0) { r += (char)('0' + (u % 10)); u /= 10; }
		if (neg) r += '-';
		return std::string(r.rbegin(), r.rend());
	}

	std::string        m_out;
	std::vector<Level> m_levels;
};
