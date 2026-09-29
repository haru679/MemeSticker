//============================================================
// Utf8 — UTF-8 の文字単位の操作（ホストとDLLが共有する道具）
//
//   境界を渡る文字列はすべて UTF-8。1文字が1〜4バイトなので、
//   バイト単位で切ったり数えたりすると文字が壊れる。
//   文字の切れ目を扱う処理はここに集め、ホストもDLLも同じものを使う。
//     ・ホスト：OSから来た文字（コードポイント）を UTF-8 にする
//     ・DLL   ：テキスト欄のキャレット移動・削除・字数制限
//
//   純粋な計算だけなので Windows に依存しない。単体で検証できる。
//============================================================
#pragma once
#include <cstdint>
#include <string>

// 継続バイト（10xxxxxx）か。文字の途中を表す。
inline bool Utf8IsCont(char c) { return ((unsigned char)c & 0xC0) == 0x80; }

// 1コードポイントを UTF-8 にする。終端を付け、書いたバイト数を返す（0=不正）。
inline int Utf8Encode(uint32_t cp, char out[8])
{
	int n = 0;
	if (cp < 0x80) {
		out[n++] = (char)cp;
	}
	else if (cp < 0x800) {
		out[n++] = (char)(0xC0 | (cp >> 6));
		out[n++] = (char)(0x80 | (cp & 0x3F));
	}
	else if (cp < 0x10000) {
		if (cp >= 0xD800 && cp <= 0xDFFF) { out[0] = '\0'; return 0; }   // サロゲート単体は文字ではない
		out[n++] = (char)(0xE0 | (cp >> 12));
		out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
		out[n++] = (char)(0x80 | (cp & 0x3F));
	}
	else if (cp < 0x110000) {
		out[n++] = (char)(0xF0 | (cp >> 18));
		out[n++] = (char)(0x80 | ((cp >> 12) & 0x3F));
		out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
		out[n++] = (char)(0x80 | (cp & 0x3F));
	}
	else {
		out[0] = '\0';
		return 0;
	}
	out[n] = '\0';
	return n;
}

// p から1文字読んでコードポイントを返し、len にバイト数を入れる。
// 壊れた並びなら len=1 で 0 を返す（呼ぶ側は1バイト進めて読み飛ばせる）。
inline uint32_t Utf8Decode(const char* p, int& len)
{
	const unsigned char c = (unsigned char)p[0];
	if (c < 0x80) { len = 1; return c; }
	int n = 0; uint32_t cp = 0;
	if ((c & 0xE0) == 0xC0)      { n = 2; cp = c & 0x1F; }
	else if ((c & 0xF0) == 0xE0) { n = 3; cp = c & 0x0F; }
	else if ((c & 0xF8) == 0xF0) { n = 4; cp = c & 0x07; }
	else { len = 1; return 0; }
	for (int k = 1; k < n; ++k) {
		const unsigned char d = (unsigned char)p[k];
		if ((d & 0xC0) != 0x80) { len = 1; return 0; }
		cp = (cp << 6) | (d & 0x3F);
	}
	len = n;
	return cp;
}

// i の次の文字の先頭（末尾なら size）
inline size_t Utf8Next(const std::string& s, size_t i)
{
	if (i >= s.size()) return s.size();
	++i;
	while (i < s.size() && Utf8IsCont(s[i])) ++i;
	return i;
}

// i の前の文字の先頭（先頭なら 0）
inline size_t Utf8Prev(const std::string& s, size_t i)
{
	if (i == 0) return 0;
	if (i > s.size()) i = s.size();
	--i;
	while (i > 0 && Utf8IsCont(s[i])) --i;
	return i;
}

// 文字数（コードポイント数）
inline int Utf8Count(const std::string& s)
{
	int n = 0;
	for (char c : s) if (!Utf8IsCont(c)) ++n;
	return n;
}
