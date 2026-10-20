//============================================================
// Items — 回収するデータ（素材）の種類と、倉庫・鞄の持ち方
//
//   種類は拡張子で表す（.txt・.png・.exe …）。名前・基準の値段・レア度は data\items.json。
//   倉庫と鞄は「種類ごとの個数」で持つ（同じ種類は1行にまとめる）。
//   露店の値札・図鑑・流行は、この種類の id をキーにして足していく（設計メモ 10章）。
//   Windows にも基盤にも触らない。
//============================================================
#pragma once
#include "Json.h"
#include "SaveCodec.h"   // ReadNonNegInt
#include "ItemStack.h"
#include <string>
#include <vector>

struct ItemDef {
	std::string id;          // 拡張子（"txt" など。セーブ・図鑑のキー）
	std::string name;        // 画面に出す名前
	int         value = 10;  // 基準の値段（隠れた値。露店の反応はこれと流行から決まる）
	int         rarity = 1;  // 1〜5（亀裂の深さと同じ5段。深い亀裂ほど高いレア度が出る）
};

struct ItemCatalog {
	std::vector<ItemDef> defs;

	const ItemDef* Find(const std::string& id) const {
		for (const ItemDef& d : defs) if (d.id == id) return &d;
		return nullptr;
	}
	int IndexOf(const std::string& id) const {
		for (size_t i = 0; i < defs.size(); ++i) if (defs[i].id == id) return (int)i;
		return -1;
	}
};

namespace ItemConfig {

// items.json が無い・壊れている時の中身（items.json と同じ）
inline ItemCatalog Default() {
	ItemCatalog c;
	c.defs = {
		{ "txt", "テキスト",       8, 1 },
		{ "log", "ログ",          10, 1 },
		{ "png", "画像",          18, 2 },
		{ "mp3", "音声",          24, 2 },
		{ "dll", "部品",          45, 3 },
		{ "zip", "圧縮ファイル",  60, 3 },
		{ "exe", "実行ファイル",  90, 4 },
		{ "sav", "セーブデータ", 150, 5 },
	};
	return c;
}

// items.json：{ "items": [ { "id": "txt", "name": "テキスト", "value": 8, "rarity": 1 }, ... ] }
// id の無い物・同じ id の2つ目は捨てる。値段は1以上、レア度は1〜5に丸める。1つも読めなければ既定
inline ItemCatalog Decode(const std::string& text) {
	Json j;
	if (!j.Parse(text)) return Default();
	ItemCatalog c;
	const int n = j.ArrayCount("items");
	for (int i = 0; i < n; ++i) {
		const std::string p = "items." + std::to_string(i) + ".";
		ItemDef d;
		d.id = j.GetString(p + "id");
		if (d.id.empty() || c.Find(d.id)) continue;
		d.name = j.GetString(p + "name", d.id);
		d.value = SaveCodec::ReadNonNegInt(j, p + "value", 10);
		if (d.value < 1) d.value = 1;
		d.rarity = SaveCodec::ReadNonNegInt(j, p + "rarity", 1);
		if (d.rarity < 1) d.rarity = 1;
		if (d.rarity > 5) d.rarity = 5;
		c.defs.push_back(d);
	}
	return c.defs.empty() ? Default() : c;
}

} // namespace ItemConfig

namespace Inventory {

inline int Count(const std::vector<ItemStack>& list, const std::string& id) {
	for (const ItemStack& s : list) if (s.id == id) return s.count;
	return 0;
}

inline int Total(const std::vector<ItemStack>& list) {
	long long t = 0;
	for (const ItemStack& s : list) t += s.count;
	return t > 2000000000LL ? 2000000000 : (int)t;
}

// 足す。同じ種類があればまとめる（個数は約20億で止める）
inline void Add(std::vector<ItemStack>& list, const std::string& id, int n) {
	if (id.empty() || n <= 0) return;
	for (ItemStack& s : list) {
		if (s.id != id) continue;
		const long long v = (long long)s.count + n;
		s.count = v > 2000000000LL ? 2000000000 : (int)v;
		return;
	}
	list.push_back(ItemStack{ id, n });
}

// n 個取り出す。足りなければ何もせず false。0個になった行は消す
inline bool Take(std::vector<ItemStack>& list, const std::string& id, int n) {
	if (n <= 0) return false;
	for (size_t i = 0; i < list.size(); ++i) {
		if (list[i].id != id) continue;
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
	for (const ItemStack& s : list)
		if (const ItemDef* d = cat.Find(s.id)) t += (long long)d->value * s.count;
	return t;
}

} // namespace Inventory
