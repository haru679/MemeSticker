//============================================================
// Items — 回収するデータ（素材）の種類と、個数での持ち方
//
//   素材は「種類」と「レア度」の2つで決まる（設計メモ 10.5章）。
//     種類   … 拡張子（.txt・.png・.exe …）。何に使えるか（分類）と、基準の値段・出やすさを持つ。
//               強化で要る素材は種類で決まる（例：店の棚には「部品」）。
//     レア度 … 1〜5。同じ .png でも ★1〜★5 がある。深い亀裂ほど高いレア度が出る。
//               値段はレア度で上がる（倍率は items.json の rarityValue）。
//   種類ごとにも、出るレア度の範囲（rarityMin〜Max）と出やすさ（weight）の違いを持たせる
//   （.txt はたくさん出るが ★4 まで、.sav はめったに出ないが ★4〜5 だけ、など）。
//   形 … 種類ごとに、保管庫のマス目で占める形を持つ（"XX" / "X." のような行の並び。StashGrid.h）。
//   数える時は「種類 × レア度ごとの個数」で持つ。ストレージ・携帯メモリはマス目に1個ずつ置く（StashGrid.h）。Windows にも基盤にも触らない。
//============================================================
#pragma once
#include "Json.h"
#include "SaveCodec.h"   // ReadNonNegInt
#include "ItemStack.h"
#include <string>
#include <vector>

struct ItemDef {
	std::string id;              // 拡張子（"txt" など。セーブ・図鑑のキー）
	std::string name;            // 画面に出す名前
	std::string category;        // 分類（何の強化に使えるか。文書・メディア・部品・プログラム・記録）
	int         value = 10;      // ★1 の基準の値段（隠れた値。露店の反応はこれと流行から決まる）
	int         weight = 5;      // 出やすさ（他の種類との比）
	int         rarityMin = 1;   // この種類で出るレア度の範囲
	int         rarityMax = 5;
	std::vector<std::string> shape{ "X" };   // マス目での形（X が埋まる所。行の長さはそろえる）。既定は1マス
};

struct ItemCatalog {
	std::vector<ItemDef> defs;
	int rarityValuePct[5] = { 100, 160, 260, 420, 700 };   // レア度ごとの値段の倍率（%）

	const ItemDef* Find(const std::string& id) const {
		for (const ItemDef& d : defs) if (d.id == id) return &d;
		return nullptr;
	}
	int IndexOf(const std::string& id) const {
		for (size_t i = 0; i < defs.size(); ++i) if (defs[i].id == id) return (int)i;
		return -1;
	}
	// その種類・レア度の基準の値段（知らない種類は 0）
	long long ValueOf(const std::string& id, int rarity) const {
		const ItemDef* d = Find(id);
		if (!d) return 0;
		const int r = rarity < 1 ? 1 : (rarity > 5 ? 5 : rarity);
		return (long long)d->value * rarityValuePct[r - 1] / 100;
	}
};

namespace ItemConfig {

// items.json が無い・壊れている時の中身（items.json と同じ）
inline ItemCatalog Default() {
	ItemCatalog c;
	//            id     名前            分類          値段 出やすさ 範囲  形
	c.defs = {
		{ "txt", "テキスト",     "文書",        8, 10, 1, 4, { "X" } },
		{ "log", "ログ",         "文書",       10,  8, 1, 4, { "X", "X" } },
		{ "png", "画像",         "メディア",   18,  7, 1, 5, { "XX", "XX" } },
		{ "mp3", "音声",         "メディア",   24,  6, 1, 5, { "X.", "XX" } },
		{ "dll", "部品",         "部品",       45,  4, 2, 5, { "XXX", ".X." } },
		{ "zip", "圧縮ファイル", "部品",       60,  3, 2, 5, { "XX", "XX", "X." } },
		{ "exe", "実行ファイル", "プログラム", 90,  2, 3, 5, { "XXX", "X.." } },
		{ "sav", "セーブデータ", "記録",      150,  1, 4, 5, { "XX" } },
	};
	return c;
}

// items.json：
// { "rarityValue": [100,160,260,420,700],
//   "items": [ { "id": "txt", "name": "テキスト", "category": "文書", "value": 8, "weight": 10,
//                "rarityMin": 1, "rarityMax": 4, "shape": ["X.", "XX"] }, ... ] }
// id の無い物・同じ id の2つ目は捨てる。値段・出やすさは1以上、レア度は1〜5（最小>最大なら入れ替え）。
// 形は ShapeRows で確かめ、おかしければ1マス。
// 1つも読めなければ既定
// 形の行を確かめる：1〜4行・1〜4列、行の長さがそろい、X と . だけで、X が1つ以上。
// 外側の空の行・列は詰める（掴む位置がずれないように）。おかしければ1マス
inline std::vector<std::string> ShapeRows(const std::vector<std::string>& rows) {
	const std::vector<std::string> one{ "X" };
	if (rows.empty() || rows.size() > 4) return one;
	const size_t w = rows[0].size();
	if (w == 0 || w > 4) return one;
	int top = 99, bottom = -1, left = 99, right = -1;
	for (size_t y = 0; y < rows.size(); ++y) {
		if (rows[y].size() != w) return one;
		for (size_t x = 0; x < w; ++x) {
			const char ch = rows[y][x];
			if (ch != 'X' && ch != '.') return one;
			if (ch == 'X') {
				if ((int)y < top) top = (int)y;
				if ((int)y > bottom) bottom = (int)y;
				if ((int)x < left) left = (int)x;
				if ((int)x > right) right = (int)x;
			}
		}
	}
	if (bottom < 0) return one;
	std::vector<std::string> out;
	for (int y = top; y <= bottom; ++y) out.push_back(rows[y].substr(left, right - left + 1));
	return out;
}

inline ItemCatalog Decode(const std::string& text) {
	Json j;
	if (!j.Parse(text)) return Default();
	ItemCatalog c;
	if (j.ArrayCount("rarityValue") == 5) {
		for (int i = 0; i < 5; ++i) {
			const int v = SaveCodec::ReadNonNegInt(j, "rarityValue." + std::to_string(i), c.rarityValuePct[i]);
			if (v >= 1) c.rarityValuePct[i] = v;
		}
	}
	auto clampR = [](int r) { return r < 1 ? 1 : (r > 5 ? 5 : r); };
	const int n = j.ArrayCount("items");
	for (int i = 0; i < n; ++i) {
		const std::string p = "items." + std::to_string(i) + ".";
		ItemDef d;
		d.id = j.GetString(p + "id");
		if (d.id.empty() || c.Find(d.id)) continue;
		d.name = j.GetString(p + "name", d.id);
		d.category = j.GetString(p + "category", "");
		d.value = SaveCodec::ReadNonNegInt(j, p + "value", 10);
		if (d.value < 1) d.value = 1;
		d.weight = SaveCodec::ReadNonNegInt(j, p + "weight", 5);
		if (d.weight < 1) d.weight = 1;
		d.rarityMin = clampR(SaveCodec::ReadNonNegInt(j, p + "rarityMin", 1));
		d.rarityMax = clampR(SaveCodec::ReadNonNegInt(j, p + "rarityMax", 5));
		if (d.rarityMin > d.rarityMax) { const int t = d.rarityMin; d.rarityMin = d.rarityMax; d.rarityMax = t; }
		std::vector<std::string> rows;
		const int nr = j.ArrayCount(p + "shape");
		for (int k = 0; k < nr; ++k) rows.push_back(j.GetString(p + "shape." + std::to_string(k)));
		d.shape = ShapeRows(rows);
		c.defs.push_back(d);
	}
	if (c.defs.empty()) {
		ItemCatalog def = Default();
		for (int i = 0; i < 5; ++i) def.rarityValuePct[i] = c.rarityValuePct[i];
		return def;
	}
	return c;
}

} // namespace ItemConfig

namespace Inventory {

inline int ClampRarity(int r) { return r < 1 ? 1 : (r > 5 ? 5 : r); }

inline int Count(const std::vector<ItemStack>& list, const std::string& id, int rarity) {
	for (const ItemStack& s : list) if (s.id == id && s.rarity == rarity) return s.count;
	return 0;
}

// その種類の個数（レア度を問わない）
inline int CountKind(const std::vector<ItemStack>& list, const std::string& id) {
	long long t = 0;
	for (const ItemStack& s : list) if (s.id == id) t += s.count;
	return t > 2000000000LL ? 2000000000 : (int)t;
}

inline int Total(const std::vector<ItemStack>& list) {
	long long t = 0;
	for (const ItemStack& s : list) t += s.count;
	return t > 2000000000LL ? 2000000000 : (int)t;
}

// 足す。同じ種類・レア度があればまとめる（個数は約20億で止める）
inline void Add(std::vector<ItemStack>& list, const std::string& id, int rarity, int n) {
	if (id.empty() || n <= 0) return;
	rarity = ClampRarity(rarity);
	for (ItemStack& s : list) {
		if (s.id != id || s.rarity != rarity) continue;
		const long long v = (long long)s.count + n;
		s.count = v > 2000000000LL ? 2000000000 : (int)v;
		return;
	}
	list.push_back(ItemStack{ id, rarity, n });
}

// n 個取り出す。足りなければ何もせず false。0個になった行は消す
inline bool Take(std::vector<ItemStack>& list, const std::string& id, int rarity, int n) {
	if (n <= 0) return false;
	for (size_t i = 0; i < list.size(); ++i) {
		if (list[i].id != id || list[i].rarity != rarity) continue;
		if (list[i].count < n) return false;
		list[i].count -= n;
		if (list[i].count == 0) list.erase(list.begin() + (long)i);
		return true;
	}
	return false;
}

// 基準の値段の合計（知らない種類は数えない）
inline long long Worth(const std::vector<ItemStack>& list, const ItemCatalog& cat) {
	long long t = 0;
	for (const ItemStack& s : list) t += cat.ValueOf(s.id, s.rarity) * s.count;
	return t;
}

} // namespace Inventory
