//============================================================
// ShopSim — お店のロジック（在庫の値札・客の反応・売上・記録）
//
//   設計メモ 10章「次の方向」。露店（StallSim）の棚を、形のあるマス目の在庫（4×3）に替えた物。
//     ・在庫は GridItem のマス目。値札は素材ごと（0 = 値札なし。値札の無い物は客が手に取らない）。
//     ・値札は ％ で動かさない。最初は空で、0 から当たりをつける。6桁まで。
//     ・同じ種類 × レア度は、前に付けた値札を引き継ぐ（priceMemo）。
//     ・客の来る間隔・反応の境目は露店と同じ（StallRules・ReactionOf・Schedule を使う）。
//     ・客は値札のある物から1つ手に取る。安い・いいねなら売れる。
//       高いなら戻して、反応を値札に残す。どの反応も「客の反応」（visits）と「値段の当たり」（priceRecords）に記録する。
//   時刻は外から渡す（稼働時間 ms）。Windows にも基盤にも触らない（テストから使う）。
//============================================================
#pragma once
#include "StallSim.h"
#include "../common/ShopRecords.h"
#include "../common/SaveCodec.h"   // kMaxPrice
#include <vector>

namespace ShopSim {

constexpr int kMaxVisits = 20;   // 客の反応の記録は新しい物から20件

inline int ClampPrice(long long v) { return v < 0 ? 0 : (v > SaveCodec::kMaxPrice ? SaveCodec::kMaxPrice : (int)v); }

// 種類 × レア度の、前に付けた値札（無ければ 0）
inline int MemoPrice(const std::vector<PriceMemo>& memo, const std::string& id, int rarity) {
	for (const PriceMemo& m : memo) if (m.id == id && m.rarity == rarity) return m.price;
	return 0;
}

inline void RememberPrice(std::vector<PriceMemo>& memo, const std::string& id, int rarity, int price) {
	if (id.empty() || price <= 0) return;
	for (PriceMemo& m : memo) if (m.id == id && m.rarity == rarity) { m.price = price; return; }
	memo.push_back(PriceMemo{ id, rarity, price });
}

// 在庫に入れる時：値札が無ければ、前に付けた値札を付ける。反応はまっさらにする
inline void PrepareForStock(GridItem& it, const std::vector<PriceMemo>& memo) {
	it.locked = false;
	it.reaction = 0;
	if (it.price <= 0) it.price = MemoPrice(memo, it.id, it.rarity);
}

// 在庫から出す時（ストレージ・携帯メモリへ）：値札を外す
inline void ClearTag(GridItem& it) {
	it.price = 0;
	it.reaction = 0;
}

// 値札を付け直す（0〜999999。0 は値札なし）。前の反応は消し、0 でなければ引き継ぎ用に覚える
inline bool SetPrice(StashGrid& stock, int index, long long price, std::vector<PriceMemo>& memo) {
	if (index < 0 || index >= (int)stock.items.size()) return false;
	GridItem& it = stock.items[(size_t)index];
	it.price = ClampPrice(price);
	it.reaction = 0;
	RememberPrice(memo, it.id, it.rarity, it.price);
	return true;
}

// 値段の記録を更新する（反応ごとの境目：安い → 一番高い値段、いいね → 値段の幅、高い → 一番安い値段）
inline void Record(std::vector<PriceRecord>& recs, const std::string& id, int rarity, int price, StallSim::Reaction r) {
	if (id.empty() || price <= 0 || r == StallSim::Reaction::None) return;
	PriceRecord* p = nullptr;
	for (PriceRecord& x : recs) if (x.id == id && x.rarity == rarity) { p = &x; break; }
	if (!p) { recs.push_back(PriceRecord{ id, rarity }); p = &recs.back(); }
	if (r == StallSim::Reaction::High) { if (p->highMin == 0 || price < p->highMin) p->highMin = price; return; }
	if (price > p->okMax) p->okMax = price;
	if (r == StallSim::Reaction::Cheap) { if (price > p->cheapMax) p->cheapMax = price; }
	else {
		if (p->fairMin == 0 || price < p->fairMin) p->fairMin = price;
		if (price > p->fairMax) p->fairMax = price;
	}
}

struct Visit {
	bool happened = false;
	bool sold = false;
	GridItem item;                               // 手に取った物（売れた時は在庫から抜けている）
	StallSim::Reaction reaction = StallSim::Reaction::None;
};

// 時間を進める。客が来る時刻なら1人来る（1回の呼び出しで1人まで。次の客は今から数え直す）。
// 値札の付いた物が無ければ客は来ない（時刻だけ先へ送る）。反応は売れても売れなくても記録し、売れたらお金に足す
inline Visit Advance(StashGrid& stock, StallRuntime& rt, const StallRules& r, const ItemCatalog& cat, int64_t nowMs,
                     int& money, std::vector<PriceRecord>& recs, std::vector<VisitRecord>& visits) {
	Visit v;
	if (rt.nextCustomerMs < 0) { StallSim::Schedule(rt, r, nowMs); return v; }
	if (nowMs < rt.nextCustomerMs) return v;
	StallSim::Schedule(rt, r, nowMs);

	std::vector<int> priced;
	for (size_t i = 0; i < stock.items.size(); ++i) if (stock.items[i].price > 0) priced.push_back((int)i);
	if (priced.empty()) return v;

	rt.seed = CrackSystem::Mix(rt.seed + 17u);
	const int idx = priced[rt.seed % (uint32_t)priced.size()];
	GridItem& it = stock.items[(size_t)idx];
	v.happened = true;
	v.reaction = StallSim::ReactionOf(it.price, StallSim::TrueValue(cat, it.id, it.rarity), r);
	Record(recs, it.id, it.rarity, it.price, v.reaction);
	visits.push_back(VisitRecord{ it.id, it.rarity, it.price, (int)v.reaction });   // 売れなかった時も残す
	if ((int)visits.size() > kMaxVisits) visits.erase(visits.begin(), visits.begin() + ((int)visits.size() - kMaxVisits));
	if (v.reaction == StallSim::Reaction::High) {
		it.reaction = (int)v.reaction;   // 戻す。反応は値札に残す
		v.item = it;
		return v;
	}
	v.sold = true;
	v.item = it;
	const long long m = (long long)money + it.price;
	money = m > 2000000000LL ? 2000000000 : (int)m;
	Grid::Remove(stock, idx);
	return v;
}

} // namespace ShopSim
