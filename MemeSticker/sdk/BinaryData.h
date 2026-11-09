//============================================================
// BinaryData — セーブなどを型付きのバイナリで読み書きする（BinWriter / BinReader）
//
//   JSON（Json.h）は中身を見られて手で直せる代わりに、整数は32bitまで・小数は
//   精度が低い・誰でも簡単に書き換えられる。セーブのように「正確に戻ってほしい」
//   「壊れたら気づきたい」物はこちらで書く。
//
//   形：
//     先頭   目印4文字（呼ぶ側が決める。例 "DDSV"）・形の版(1バイト)・データの版(4バイト)
//     中身   「型・名札・長さ・中身」の並び。入れ物（オブジェクト・配列）は中身に並びを持つ
//     最後   検査用の値（CRC32。ここより前の全部から計算）
//   数はすべてリトルエンディアン。整数は64bit、小数は double のまま書く。
//
//   読む側は Json.h と同じく「フラットなキー」で引く（ネストは '.'、配列は添字）：
//     player.money → 123   items.0.id → "zip"   ArrayCount("items") → 件数
//   なので JSON から切り替える時は、読み書きする所の型名を替えるだけで済む。
//
//   新しい項目を足しても古いDLLが読めるように：
//     ・知らない名札は使わずに飛ばす（無い名札は既定の値。Json.h と同じ）
//     ・知らない型も長さを見て飛ばす（後から型を足せる）
//   壊れたかどうかは検査用の値で見分ける。バイナリは中身が化けても読めてしまうため。
//   壊れた入力でも例外は投げず、範囲の外も読まない。
//
//   使い方：
//     BinWriter w;
//     w.Int("money", 123);
//     w.BeginArray("items");
//       w.BeginObject(); w.Str("id", "zip"); w.Int("count", 2); w.EndObject();
//     w.EndArray();
//     std::vector<uint8_t> bytes = w.Result("DDSV", 1);
//
//     BinReader r;
//     if (r.Parse(bytes.data(), bytes.size(), "DDSV") == BinReader::kOk) {
//       long long money = r.GetInt64("money");
//       std::string id  = r.GetString("items.0.id");
//     }
//
//   鍵（key）を渡すと、検査用の値に鍵を混ぜる。鍵を知らないと検査用の値を作り直せないので、
//   中身の数字だけ書き換えると読めなくなる（スコアなどの書き換え対策）。
//   ただし鍵は DLL の中にあるので、DLL を解析すれば作り直せる。「メモ帳やバイナリエディタで
//   数字を変えるだけ」を防ぐ物で、暗号ではない（中身も読めば分かる）。
//
//   ファイルに書く・読むのは呼ぶ側（壊れない書き方は OS ごとに違うため）。
//   純粋なバイト列の処理のため Windows 非依存。GoogleTestで単体検証できる。
//============================================================
#pragma once
#include <cstdint>
#include <cstring>
#include <climits>
#include <string>
#include <vector>
#include <unordered_map>

// CRC32（ZIP・PNG と同じ多項式）。crc に前回の値を渡すと続きから計算できる
inline uint32_t BinCrc32(const uint8_t* data, size_t size, uint32_t crc = 0)
{
	struct Table {
		uint32_t v[256];
		Table() {
			for (uint32_t i = 0; i < 256; ++i) {
				uint32_t c = i;
				for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
				v[i] = c;
			}
		}
	};
	static const Table table;
	crc = ~crc;
	for (size_t i = 0; i < size; ++i) crc = table.v[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
	return ~crc;
}

// 鍵から、検査用の値の始めの値を作る（鍵なし＝0＝ふつうの CRC32）
inline uint32_t BinKeySeed(const char* key)
{
	if (!key || !*key) return 0;
	return BinCrc32((const uint8_t*)key, std::strlen(key), 0x9E3779B9u);
}

// 書く側と読む側で共有する決まり
namespace BinFormat {
	constexpr uint8_t kVersion = 1;            // 形の版。形そのものを変えた時だけ上げる
	constexpr size_t  kHeaderSize = 4 + 1 + 4; // 目印・形の版・データの版
	constexpr size_t  kCrcSize = 4;
	constexpr int     kMaxDepth = 32;          // 入れ物の深さの上限（壊れた入力で深く潜り続けないように）

	enum Type : uint8_t {
		kInt = 1,     // 64bit 整数
		kNum = 2,     // double
		kBool = 3,    // 1バイト
		kStr = 4,     // UTF-8 の文字列
		kBytes = 5,   // 生のバイト列
		kObject = 6,  // 中身は名札付きの並び
		kArray = 7,   // 中身は名札なしの並び
	};
}

class BinWriter
{
public:
	// 名札は255バイトまで（超えた分は切る）。'.' は読む側のキーの区切りなので '_' に替える。
	// 配列の中では名札を渡さない（渡しても無視される）
	BinWriter& Int(const char* key, long long value) {
		uint8_t b[8]; PutU64(b, (uint64_t)value);
		Value(BinFormat::kInt, key, b, 8);
		return *this;
	}

	BinWriter& Num(const char* key, double value) {
		uint64_t bits; std::memcpy(&bits, &value, 8);
		uint8_t b[8]; PutU64(b, bits);
		Value(BinFormat::kNum, key, b, 8);
		return *this;
	}

	BinWriter& Bool(const char* key, bool value) {
		const uint8_t b = value ? 1 : 0;
		Value(BinFormat::kBool, key, &b, 1);
		return *this;
	}

	BinWriter& Str(const char* key, const std::string& value) {
		Value(BinFormat::kStr, key, (const uint8_t*)value.data(), value.size());
		return *this;
	}

	BinWriter& Bytes(const char* key, const void* data, size_t size) {
		Value(BinFormat::kBytes, key, (const uint8_t*)data, data ? size : 0);
		return *this;
	}

	BinWriter& BeginObject(const char* key = nullptr) { Open(BinFormat::kObject, key); return *this; }
	BinWriter& EndObject() { Close(); return *this; }
	BinWriter& BeginArray(const char* key = nullptr) { Open(BinFormat::kArray, key); return *this; }
	BinWriter& EndArray() { Close(); return *this; }

	// 書いた物を、先頭と検査用の値で包んで返す。閉じ忘れた入れ物はここで閉じる。
	//   magic       … 目印4文字（足りない分は空白）。読む側の Parse に同じ物を渡す
	//   dataVersion … 中身の版。項目の意味を変えた時に上げ、読む側が読み替えに使う
	//   key         … 検査用の値に混ぜる鍵（nullptr＝混ぜない）。読む側の Parse に同じ物を渡す
	std::vector<uint8_t> Result(const char* magic, uint32_t dataVersion, const char* key = nullptr) {
		while (!m_open.empty()) Close();
		std::vector<uint8_t> out;
		out.reserve(BinFormat::kHeaderSize + m_body.size() + BinFormat::kCrcSize);
		bool ended = false;
		for (int i = 0; i < 4; ++i) {
			if (!ended && (!magic || !magic[i])) ended = true;   // 終わりの先は読まない
			out.push_back(ended ? (uint8_t)' ' : (uint8_t)magic[i]);
		}
		out.push_back(BinFormat::kVersion);
		uint8_t v[4]; PutU32(v, dataVersion);
		out.insert(out.end(), v, v + 4);
		out.insert(out.end(), m_body.begin(), m_body.end());
		uint8_t c[4]; PutU32(c, BinCrc32(out.data(), out.size(), BinKeySeed(key)));
		out.insert(out.end(), c, c + 4);
		return out;
	}

private:
	struct Open_ { size_t lenPos; bool isArray; };
	std::vector<uint8_t> m_body;
	std::vector<Open_> m_open;

	static void PutU32(uint8_t* p, uint32_t v) {
		for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i));
	}
	static void PutU64(uint8_t* p, uint64_t v) {
		for (int i = 0; i < 8; ++i) p[i] = (uint8_t)(v >> (8 * i));
	}

	bool InArray() const { return !m_open.empty() && m_open.back().isArray; }

	// 型と名札を書き、長さを書く場所を返す
	size_t Head(uint8_t type, const char* key) {
		m_body.push_back(type);
		std::string k = (key && !InArray()) ? key : "";
		if (k.size() > 255) k.resize(255);
		for (char& ch : k) if (ch == '.') ch = '_';
		m_body.push_back((uint8_t)k.size());
		m_body.insert(m_body.end(), k.begin(), k.end());
		const size_t lenPos = m_body.size();
		m_body.insert(m_body.end(), 4, 0);
		return lenPos;
	}

	void Value(uint8_t type, const char* key, const uint8_t* data, size_t size) {
		if (size > UINT32_MAX) size = 0;   // 長さが入らない物は空で書く（読む側を壊さない）
		const size_t lenPos = Head(type, key);
		PutU32(&m_body[lenPos], (uint32_t)size);
		if (size) m_body.insert(m_body.end(), data, data + size);
	}

	void Open(uint8_t type, const char* key) {
		const size_t lenPos = Head(type, key);
		m_open.push_back(Open_{ lenPos, type == BinFormat::kArray });
	}

	void Close() {
		if (m_open.empty()) return;
		const Open_ o = m_open.back();
		m_open.pop_back();
		const size_t len = m_body.size() - (o.lenPos + 4);
		PutU32(&m_body[o.lenPos], len > UINT32_MAX ? 0 : (uint32_t)len);
	}
};

class BinReader
{
public:
	enum Result {
		kOk = 0,
		kTooShort,     // 先頭と検査用の値すら入らない
		kBadMagic,     // 目印が違う（別の物のファイル）
		kNewerFormat,  // 形の版が新しい（新しい基盤・DLLで書かれた）
		kBadCrc,       // 検査用の値が合わない（壊れている・書き換えられた）
		kBroken,       // 検査は通ったのに並びが壊れている。読めた所までは使える
	};

	// バイト列を読む。magic・key は書いた時と同じ物（鍵が違うと kBadCrc）。
	// kBroken 以外の失敗では何も持たない（中身を信用できないため）
	Result Parse(const uint8_t* data, size_t size, const char* magic, const char* key = nullptr) {
		m_values.clear();
		m_dataVersion = 0;
		if (!data || size < BinFormat::kHeaderSize + BinFormat::kCrcSize) return kTooShort;
		bool ended = false;
		for (int i = 0; i < 4; ++i) {
			if (!ended && (!magic || !magic[i])) ended = true;   // 終わりの先は読まない
			const uint8_t want = ended ? (uint8_t)' ' : (uint8_t)magic[i];
			if (data[i] != want) return kBadMagic;
		}
		if (data[4] > BinFormat::kVersion) return kNewerFormat;
		const size_t bodyEnd = size - BinFormat::kCrcSize;
		if (GetU32(data + bodyEnd) != BinCrc32(data, bodyEnd, BinKeySeed(key))) return kBadCrc;
		m_dataVersion = GetU32(data + 5);
		size_t i = BinFormat::kHeaderSize;
		return ParseList(data, i, bodyEnd, "", false, 0) ? kOk : kBroken;
	}

	// 書いた時の Result(magic, dataVersion) の dataVersion
	uint32_t DataVersion() const { return m_dataVersion; }

	bool Has(const std::string& key) const { return m_values.find(key) != m_values.end(); }

	long long GetInt64(const std::string& key, long long def = 0) const {
		const Val* v = Find(key, BinFormat::kInt);
		return v ? v->i : def;
	}

	// int に入らない数は端に丸める（例外は投げない）
	int GetInt(const std::string& key, int def = 0) const {
		const Val* v = Find(key, BinFormat::kInt);
		if (!v) return def;
		if (v->i > INT_MAX) return INT_MAX;
		if (v->i < INT_MIN) return INT_MIN;
		return (int)v->i;
	}

	// 整数で書いた物も小数として読める
	double GetNum(const std::string& key, double def = 0.0) const {
		if (const Val* v = Find(key, BinFormat::kNum)) return v->d;
		if (const Val* v = Find(key, BinFormat::kInt)) return (double)v->i;
		return def;
	}

	float GetFloat(const std::string& key, float def = 0.0f) const {
		return Has(key) ? (float)GetNum(key, def) : def;
	}

	bool GetBool(const std::string& key, bool def = false) const {
		const Val* v = Find(key, BinFormat::kBool);
		return v ? v->i != 0 : def;
	}

	std::string GetString(const std::string& key, const std::string& def = "") const {
		const Val* v = Find(key, BinFormat::kStr);
		return v ? v->s : def;
	}

	std::vector<uint8_t> GetBytes(const std::string& key) const {
		const Val* v = Find(key, BinFormat::kBytes);
		return v ? std::vector<uint8_t>(v->s.begin(), v->s.end()) : std::vector<uint8_t>();
	}

	// 配列の要素数。配列でなければ 0
	int ArrayCount(const std::string& key) const {
		const Val* v = Find(key, BinFormat::kArray);
		return v ? (int)v->i : 0;
	}

private:
	struct Val {
		uint8_t type = 0;
		long long i = 0;    // 整数・真偽値・配列の要素数
		double d = 0.0;
		std::string s;      // 文字列・バイト列
	};
	std::unordered_map<std::string, Val> m_values;
	uint32_t m_dataVersion = 0;

	static uint32_t GetU32(const uint8_t* p) {
		return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
	}
	static uint64_t GetU64(const uint8_t* p) {
		uint64_t v = 0;
		for (int k = 7; k >= 0; --k) v = (v << 8) | p[k];
		return v;
	}

	const Val* Find(const std::string& key, uint8_t type) const {
		auto it = m_values.find(key);
		return (it != m_values.end() && it->second.type == type) ? &it->second : nullptr;
	}

	// [i, end) に並ぶ要素を読む。isArray なら名札の代わりに添字をキーにする
	bool ParseList(const uint8_t* d, size_t& i, size_t end, const std::string& prefix, bool isArray, int depth) {
		if (depth > BinFormat::kMaxDepth) return false;
		int index = 0;
		while (i < end) {
			// 型(1)・名札の長さ(1)
			if (end - i < 2) return false;
			const uint8_t type = d[i];
			const size_t keyLen = d[i + 1];
			i += 2;
			if (end - i < keyLen + 4) return false;
			const std::string name = isArray ? std::to_string(index) : std::string((const char*)d + i, keyLen);
			i += keyLen;
			const size_t len = GetU32(d + i);
			i += 4;
			if (end - i < len) return false;
			const size_t valEnd = i + len;
			const std::string key = prefix.empty() ? name : prefix + "." + name;
			++index;

			Val v;
			v.type = type;
			switch (type) {
			case BinFormat::kInt:
				if (len != 8) return false;
				v.i = (long long)GetU64(d + i);
				break;
			case BinFormat::kNum: {
				if (len != 8) return false;
				const uint64_t bits = GetU64(d + i);
				std::memcpy(&v.d, &bits, 8);
				break;
			}
			case BinFormat::kBool:
				if (len != 1) return false;
				v.i = d[i] ? 1 : 0;
				break;
			case BinFormat::kStr:
			case BinFormat::kBytes:
				v.s.assign((const char*)d + i, len);
				break;
			case BinFormat::kObject:
			case BinFormat::kArray: {
				const bool arr = type == BinFormat::kArray;
				size_t j = i;
				if (arr) v.i = CountItems(d, i, valEnd);
				m_values[key] = v;
				if (!ParseList(d, j, valEnd, key, arr, depth + 1)) return false;
				i = valEnd;
				continue;
			}
			default:
				// 知らない型（後の版で足された物）は飛ばす
				i = valEnd;
				continue;
			}
			m_values[key] = std::move(v);
			i = valEnd;
		}
		return i == end;
	}

	// 配列の中の要素の数（中身は読まずに長さだけ辿る）
	static long long CountItems(const uint8_t* d, size_t i, size_t end) {
		long long n = 0;
		while (i < end) {
			if (end - i < 2) break;
			const size_t keyLen = d[i + 1];
			i += 2;
			if (end - i < keyLen + 4) break;
			i += keyLen;
			const size_t len = GetU32(d + i);
			i += 4;
			if (end - i < len) break;
			i += len;
			++n;
		}
		return n;
	}
};
