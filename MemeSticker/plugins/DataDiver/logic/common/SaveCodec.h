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
#include <cstdint>
#include <string>
#include <climits>

namespace SaveCodec {

// セーブの版。GameState の形を変えたら上げ、DecodeSave に古い版の読み替えを書く。
constexpr int kSaveVersion = 5;
// 5：（コミット14から）露店の棚（stall）は書かない。読んだ棚はお店の在庫へ移す。
//    回収物（haul）を携帯メモリ（memory。大きさの決まった、持ち越せる入れ物）に替えた。版4の haul は memory として読む
//    （大きさは起動した時に stash.json に合わせ、はみ出した物はストレージへ）。
//    お店の在庫（shop。値札付きのマス目）・値札の引き継ぎ（priceMemo）・値段の当たり（priceRecords）・客の反応（visits。前は sales）を足した。
// 4：倉庫（種類ごとの個数）を、ストレージ（storage。形のままマス目に置く）と回収物（haul）に替えた。
//    3 以前の倉庫は legacyStash に読み、起動した時にストレージへ詰め直す（入らない分は回収物へ）。
// 3：露店の棚（stall）を足した。2 以前は棚が空。2：倉庫（stash）を足した。1 は倉庫が空として読む
constexpr int kSettingsVersion = 1;
constexpr int kPriceRecordsVersion = 2;   // 値段の記録の形（2 = 安い・いいね・高いの境目。これより前の記録は読まない）

constexpr int kMaxPrice = 999999;   // 値札は6桁まで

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

//--- 時間（ms）を「秒」と「端数のms」の2つの整数で読み書きする ------------

inline void WriteTime(JsonWriter& w, const char* key, int64_t ms) {
	if (ms < 0) ms = 0;
	int64_t sec = ms / 1000;
	int     rem = (int)(ms % 1000);
	if (sec > INT_MAX) { sec = INT_MAX; rem = 999; }   // 68年を超えたら止める
	w.BeginObject(key);
	w.Int("sec", (int)sec);
	w.Int("ms", rem);
	w.EndObject();
}

inline int64_t ReadTime(const Json& j, const std::string& key, int64_t def) {
	if (!j.Has(key + ".sec")) return def;
	const int sec = ReadNonNegInt(j, key + ".sec", 0);
	int rem = ReadNonNegInt(j, key + ".ms", 0);
	if (rem > 999) rem = 0;
	return (int64_t)sec * 1000 + rem;
}

// 32bitの符号なし整数（乱数の種）。JSON の整数は32bit符号付きまでなので、文字列で持つ
inline uint32_t ReadU32Text(const Json& j, const std::string& key, uint32_t def) {
	if (!j.Has(key)) return def;
	const std::string v = j.GetString(key);
	if (v.empty() || v.size() > 10) return def;
	unsigned long long n = 0;
	for (char c : v) { if (c < '0' || c > '9') return def; n = n * 10 + (unsigned)(c - '0'); }
	return (n > 0xFFFFFFFFULL) ? def : (uint32_t)n;
}

//--- 亀裂 --------------------------------------------------------

inline void WriteCrackList(JsonWriter& w, const char* key, const std::vector<Crack>& list) {
	w.BeginArray(key);
	for (const Crack& c : list) {
		if (!c.active) continue;   // 空の枠は書かない（枠の数は CrackRules が決める）
		w.BeginObject();
		w.Str("id", std::to_string(c.id));
		w.Int("point", c.spawnIndex < 0 ? 0 : c.spawnIndex);
		w.Int("depth", c.depth);
		WriteTime(w, "born", c.bornMs);
		w.EndObject();
	}
	w.EndArray();
}

inline std::vector<Crack> ReadCrackList(const Json& j, const std::string& key) {
	std::vector<Crack> out;
	const int n = j.ArrayCount(key);
	for (int i = 0; i < n; ++i) {
		const std::string p = key + "." + std::to_string(i) + ".";
		Crack c;
		c.id = ReadU32Text(j, p + "id", 0);
		if (c.id == 0) continue;   // 番号の無い物は捨てる
		c.active = true;
		c.spawnIndex = ReadNonNegInt(j, p + "point", 0);
		c.depth = ReadNonNegInt(j, p + "depth", 1);
		c.bornMs = ReadTime(j, p + "born", 0);
		out.push_back(c);
	}
	return out;
}

inline void WriteCracks(JsonWriter& w, const CrackState& c) {
	w.BeginObject("cracks");
	w.Str("seed", std::to_string(c.seed));
	w.Str("nextId", std::to_string(c.nextId));
	if (c.nextSpawnMs >= 0) WriteTime(w, "nextSpawn", c.nextSpawnMs);
	WriteCrackList(w, "slots", c.slots);
	WriteCrackList(w, "reserve", c.reserve);
	w.EndObject();
}

inline CrackState ReadCracks(const Json& j) {
	CrackState c;
	c.seed = ReadU32Text(j, "cracks.seed", 1);
	if (c.seed == 0) c.seed = 1;
	c.nextId = ReadU32Text(j, "cracks.nextId", 1);
	if (c.nextId == 0) c.nextId = 1;
	c.nextSpawnMs = ReadTime(j, "cracks.nextSpawn", -1);
	c.slots = ReadCrackList(j, "cracks.slots");
	c.reserve = ReadCrackList(j, "cracks.reserve");
	for (const Crack& k : c.slots)   if (k.id >= c.nextId) c.nextId = k.id + 1;   // 番号の重なりを防ぐ
	for (const Crack& k : c.reserve) if (k.id >= c.nextId) c.nextId = k.id + 1;
	return c;
}

//--- 倉庫（版3以前）・マス目（ストレージ・携帯メモリ・お店の在庫） --------

inline void WriteStacks(JsonWriter& w, const char* key, const std::vector<ItemStack>& list) {
	w.BeginArray(key);
	for (const ItemStack& s : list) {
		if (s.id.empty() || s.count <= 0) continue;
		w.BeginObject();
		w.Str("id", s.id);
		w.Int("r", s.rarity);
		w.Int("n", s.count);
		w.EndObject();
	}
	w.EndArray();
}

// 同じ種類・レア度が2行あればまとめる。個数0・名前の無い行は捨てる。レア度は1〜5に丸める
inline std::vector<ItemStack> ReadStacks(const Json& j, const std::string& key) {
	std::vector<ItemStack> out;
	const int n = j.ArrayCount(key);
	for (int i = 0; i < n; ++i) {
		const std::string p = key + "." + std::to_string(i) + ".";
		const std::string id = j.GetString(p + "id");
		const int count = ReadNonNegInt(j, p + "n", 0);
		int rarity = ReadNonNegInt(j, p + "r", 1);   // 無ければ ★1
		if (rarity < 1) rarity = 1;
		if (rarity > 5) rarity = 5;
		if (id.empty() || count <= 0) continue;
		bool merged = false;
		for (ItemStack& s : out) {
			if (s.id != id || s.rarity != rarity) continue;
			const long long v = (long long)s.count + count;
			s.count = v > 2000000000LL ? 2000000000 : (int)v;
			merged = true;
		}
		if (!merged) out.push_back(ItemStack{ id, rarity, count });
	}
	return out;
}

// マス目：{ "w", "h", "items": [ { id, r, x, y, o（向き）, l（鍵） } ] }。向き0・鍵無しは書かない
inline void WriteGrid(JsonWriter& w, const char* key, const StashGrid& g) {
	w.BeginObject(key);
	w.Int("w", g.w);
	w.Int("h", g.h);
	w.BeginArray("items");
	for (const GridItem& it : g.items) {
		if (it.id.empty()) continue;
		w.BeginObject();
		w.Str("id", it.id);
		w.Int("r", it.rarity);
		w.Int("x", it.x);
		w.Int("y", it.y);
		if (it.rot != 0) w.Int("o", it.rot);
		if (it.locked) w.Bool("l", true);
		if (it.price > 0) w.Int("p", it.price);
		if (it.reaction != 0) w.Int("e", it.reaction);
		w.EndObject();
	}
	w.EndArray();
	w.EndObject();
}

// 名前の無い行は捨てる。レア度は1〜5、向きは0〜3に丸める。大きさは 1〜32（無ければ def のまま）。
// 置き方（はみ出し・重なり）はここでは確かめない（形を知らないので、読んだ後に Grid::Normalize で直す）
inline StashGrid ReadGrid(const Json& j, const std::string& key, StashGrid def) {
	StashGrid g = def;
	g.items.clear();
	const int w = ReadNonNegInt(j, key + ".w", 0), h = ReadNonNegInt(j, key + ".h", 0);
	if (w >= 1 && w <= 32) g.w = w;
	if (h >= 1 && h <= 32) g.h = h;
	const int n = j.ArrayCount(key + ".items");
	for (int i = 0; i < n && i < 4096; ++i) {
		const std::string p = key + ".items." + std::to_string(i) + ".";
		GridItem it;
		it.id = j.GetString(p + "id");
		if (it.id.empty()) continue;
		it.rarity = ReadNonNegInt(j, p + "r", 1);
		if (it.rarity < 1) it.rarity = 1;
		if (it.rarity > 5) it.rarity = 5;
		it.x = ReadNonNegInt(j, p + "x", 0);
		it.y = ReadNonNegInt(j, p + "y", 0);
		it.rot = ReadNonNegInt(j, p + "o", 0) % 4;
		it.locked = j.GetBool(p + "l", false);
		it.price = ReadNonNegInt(j, p + "p", 0);
		if (it.price > kMaxPrice) it.price = kMaxPrice;
		it.reaction = ReadNonNegInt(j, p + "e", 0);
		if (it.reaction > 3) it.reaction = 0;
		g.items.push_back(it);
	}
	return g;
}

//--- お店の記録 --------------------------------------------------

inline void WriteShopRecords(JsonWriter& w, const GameState& s) {
	w.BeginArray("priceMemo");
	for (const PriceMemo& m : s.priceMemo) {
		if (m.id.empty() || m.price <= 0) continue;
		w.BeginObject(); w.Str("id", m.id); w.Int("r", m.rarity); w.Int("p", m.price); w.EndObject();
	}
	w.EndArray();
	w.Int("priceRecordsV", kPriceRecordsVersion);
	w.BeginArray("priceRecords");
	for (const PriceRecord& r : s.priceRecords) {
		if (r.id.empty()) continue;
		w.BeginObject(); w.Str("id", r.id); w.Int("r", r.rarity);
		if (r.okMax > 0) w.Int("ok", r.okMax);
		if (r.highMin > 0) w.Int("hi", r.highMin);
		if (r.cheapMax > 0) w.Int("ch", r.cheapMax);
		if (r.fairMin > 0) w.Int("fl", r.fairMin);
		if (r.fairMax > 0) w.Int("fh", r.fairMax);
		w.EndObject();
	}
	w.EndArray();
	w.BeginArray("visits");
	for (const VisitRecord& r : s.visits) {
		if (r.id.empty()) continue;
		w.BeginObject(); w.Str("id", r.id); w.Int("r", r.rarity); w.Int("p", r.price); w.Int("e", r.reaction); w.EndObject();
	}
	w.EndArray();
}

// 名前の無い行は捨てる。レア度は1〜5、値段は 0〜kMaxPrice に丸める
inline void ReadShopRecords(const Json& j, GameState& s) {
	auto rarityAt = [&](const std::string& p) {
		const int r = ReadNonNegInt(j, p + "r", 1);
		return r < 1 ? 1 : (r > 5 ? 5 : r);
	};
	auto priceAt = [&](const std::string& p, const char* key) {
		const int v = ReadNonNegInt(j, p + key, 0);
		return v > kMaxPrice ? kMaxPrice : v;
	};
	for (int i = 0, n = j.ArrayCount("priceMemo"); i < n && i < 1024; ++i) {
		const std::string p = "priceMemo." + std::to_string(i) + ".";
		PriceMemo m{ j.GetString(p + "id"), rarityAt(p), priceAt(p, "p") };
		if (!m.id.empty() && m.price > 0) s.priceMemo.push_back(m);
	}
	// 値段の記録は、今の形（反応ごとの境目・1マス100の値段）で書いた物だけ読む。
	// 前の記録は安いといいねの区別が無く、値段の基準も違うので、読み替えずに捨てる（読み替えると境目が食い違う）
	const int recV = ReadNonNegInt(j, "priceRecordsV", 0);
	for (int i = 0, n = recV >= kPriceRecordsVersion ? j.ArrayCount("priceRecords") : 0; i < n && i < 1024; ++i) {
		const std::string p = "priceRecords." + std::to_string(i) + ".";
		PriceRecord r{ j.GetString(p + "id"), rarityAt(p), priceAt(p, "ok"), priceAt(p, "hi"),
		               priceAt(p, "ch"), priceAt(p, "fl"), priceAt(p, "fh") };
		if (r.fairMin > r.fairMax) r.fairMin = r.fairMax;
		if (!r.id.empty()) s.priceRecords.push_back(r);
	}
	// 客の反応（コミット15までは売れた物だけを "sales" に書いていた。あればそちらも読む）
	const char* key = j.ArrayCount("visits") > 0 ? "visits" : "sales";
	for (int i = 0, n = j.ArrayCount(key); i < n && i < 256; ++i) {
		const std::string p = std::string(key) + "." + std::to_string(i) + ".";
		VisitRecord r{ j.GetString(p + "id"), rarityAt(p), priceAt(p, "p"), ReadNonNegInt(j, p + "e", 0) };
		if (r.reaction > 3) r.reaction = 0;
		if (!r.id.empty()) s.visits.push_back(r);
	}
}

// 露店の棚（版3〜5のセーブにある。読むだけ。起動時に GridFit がお店の在庫へ移す）。行は id・r（レア度）・p（値札）・e（最後の反応）
// 壊れた行（値札が1未満・レア度が範囲外）は丸める。名前の無い行は空の枠
inline std::vector<StallSlot> ReadStall(const Json& j) {
	std::vector<StallSlot> out;
	const int n = j.ArrayCount("stall");
	for (int i = 0; i < n && i < 64; ++i) {
		const std::string p = "stall." + std::to_string(i) + ".";
		StallSlot s;
		s.id = j.GetString(p + "id");
		if (!s.id.empty()) {
			s.rarity = ReadNonNegInt(j, p + "r", 1);
			if (s.rarity < 1) s.rarity = 1;
			if (s.rarity > 5) s.rarity = 5;
			s.price = ReadNonNegInt(j, p + "p", 1);
			if (s.price < 1) s.price = 1;
			s.reaction = ReadNonNegInt(j, p + "e", 0);
			if (s.reaction > 3) s.reaction = 0;
		}
		out.push_back(s);
	}
	return out;
}

//--- セーブ ------------------------------------------------------

inline std::string EncodeSave(const GameState& s) {
	JsonWriter w;
	w.BeginObject();
	w.Int("version", kSaveVersion);
	w.Int("money", (s.money < 0) ? 0 : s.money);
	WriteTime(w, "playTime", s.playMs);
	WriteCracks(w, s.cracks);
	WriteGrid(w, "storage", s.storage);
	WriteGrid(w, "memory", s.memory);
	WriteGrid(w, "shop", s.shopStock);
	WriteShopRecords(w, s);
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
	s.playMs = ReadTime(j, "playTime", 0);
	s.cracks = ReadCracks(j);   // 亀裂を持たない古いセーブなら、新しいゲームと同じ状態
	if (ver <= 3) s.legacyStash = ReadStacks(j, "stash");   // 版1には無い（空の倉庫）
	s.storage = ReadGrid(j, "storage", s.storage);         // 版3以前には無い（空のストレージ）
	s.memory = ReadGrid(j, ver == 4 ? "haul" : "memory", s.memory);   // 版4の回収物は携帯メモリとして読む
	s.shopStock = ReadGrid(j, "shop", s.shopStock);
	ReadShopRecords(j, s);
	s.legacyStall = ReadStall(j);   // 露店の棚（版3〜5。もう書かない）。起動時にお店の在庫へ移す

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
	w.Bool("stallVisible", d.shopVisible);   // 鍵の名前は露店の頃のまま（前の settings.json をそのまま読めるように）
	w.Bool("shopMedium", d.shopMedium);
	auto pos = [&](const char* key, const PanelPosition& p) {
		if (!p.custom) return;   // 既定の位置のままなら書かない（基盤の layout.json と同じ）
		w.BeginObject(key);
		w.Int("anchor", p.anchor);
		w.Int("x", p.offX);
		w.Int("y", p.offY);
		w.EndObject();
	};
	pos("desktopPanel", d.desktopPanel);
	pos("stall", d.shop);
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
	d.shopVisible = j.GetBool("stallVisible", d.shopVisible);
	d.shopMedium = j.GetBool("shopMedium", d.shopMedium);
	auto pos = [&](const std::string& key, PanelPosition& p) {
		const int a = ReadInt(j, key + ".anchor", -1);
		if (a < 0 || a > 8) return;   // 壊れた値なら既定の位置のまま
		p.custom = true;
		p.anchor = a;
		p.offX = ReadInt(j, key + ".x", 0);
		p.offY = ReadInt(j, key + ".y", 0);
	};
	pos("desktopPanel", d.desktopPanel);
	pos("stall", d.shop);
	return d;
}

} // namespace SaveCodec
