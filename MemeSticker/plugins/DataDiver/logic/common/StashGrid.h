//============================================================
// StashGrid — 保管庫のマス目（形のある素材を1個ずつ置く。設計メモ 10章「パズル化」）
//
//   遊びの中心は「自分で詰める」こと（EFT のスタッシュ整理のような時間）。なので、ここの補助は賢くしない。
//     自動で入れる … 左上から順に、最初に空いている所へ置くだけ（AddAll）。入らない分は返す（呼び出し側で廃棄）。
//     整える      … 鍵の付いていない物を、大きい物から左上へ詰め直すだけ（Tidy）。鍵の付いた物は動かさない。
//   回転は右回り（90°ずつ）だけ。形は種類ごとに items.json の shape（Items.h）。
//   マス目の大きさは呼び出し側が決める（stash.json と、後の強化）。Windows にも基盤にも触らない。
//   同じ仕組みを、ストレージ（持ち帰った物の置き場）と、帰還した時の回収物（まだストレージに入れていない物）に使う。
//============================================================
#pragma once
#include "Items.h"
#include "ItemStack.h"
#include "GridItem.h"
#include <algorithm>
#include <string>
#include <vector>

namespace Grid {

// 回した後の形（埋まるマスの表）
struct Cells {
	int w = 1, h = 1;
	std::vector<char> on{ 1 };
	bool At(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h && on[(size_t)(y * w + x)] != 0; }
	int Area() const { int n = 0; for (char c : on) n += c ? 1 : 0; return n; }
};

// 行の並び（"X." など）を右回りに rot 回した形。右回り1回で、新しい (x, y) は元の (y, 高さ-1-x)
inline Cells CellsOf(const std::vector<std::string>& rows, int rot) {
	Cells c;
	c.h = (int)rows.size();
	c.w = c.h > 0 ? (int)rows[0].size() : 0;
	if (c.w <= 0 || c.h <= 0) return Cells{};
	c.on.assign((size_t)(c.w * c.h), 0);
	for (int y = 0; y < c.h; ++y)
		for (int x = 0; x < c.w; ++x) c.on[(size_t)(y * c.w + x)] = rows[(size_t)y][(size_t)x] == 'X';
	rot = ((rot % 4) + 4) % 4;
	for (int k = 0; k < rot; ++k) {
		Cells r;
		r.w = c.h; r.h = c.w;
		r.on.assign((size_t)(r.w * r.h), 0);
		for (int y = 0; y < r.h; ++y)
			for (int x = 0; x < r.w; ++x) r.on[(size_t)(y * r.w + x)] = c.At(y, c.h - 1 - x) ? 1 : 0;
		c = r;
	}
	return c;
}

// 種類の形（知らない種類は1マス）
inline Cells CellsOf(const ItemCatalog& cat, const std::string& id, int rot) {
	const ItemDef* d = cat.Find(id);
	return d ? CellsOf(d->shape, rot) : Cells{};
}

// マスごとに、置いてある物の番号（無ければ -1）。ignore の物は無い物として扱う（動かしている途中の物）
inline std::vector<int> Occupancy(const StashGrid& g, const ItemCatalog& cat, int ignore = -1) {
	std::vector<int> occ((size_t)(g.w * g.h), -1);
	for (int i = 0; i < (int)g.items.size(); ++i) {
		if (i == ignore) continue;
		const GridItem& it = g.items[(size_t)i];
		const Cells c = CellsOf(cat, it.id, it.rot);
		for (int y = 0; y < c.h; ++y)
			for (int x = 0; x < c.w; ++x) {
				if (!c.At(x, y)) continue;
				const int gx = it.x + x, gy = it.y + y;
				if (gx >= 0 && gy >= 0 && gx < g.w && gy < g.h) occ[(size_t)(gy * g.w + gx)] = i;
			}
	}
	return occ;
}

// 形 c を (x, y) に置けるか（はみ出さず、他と重ならない）
inline bool FitsCells(const StashGrid& g, const std::vector<int>& occ, const Cells& c, int x, int y) {
	for (int cy = 0; cy < c.h; ++cy)
		for (int cx = 0; cx < c.w; ++cx) {
			if (!c.At(cx, cy)) continue;
			const int gx = x + cx, gy = y + cy;
			if (gx < 0 || gy < 0 || gx >= g.w || gy >= g.h) return false;
			if (occ[(size_t)(gy * g.w + gx)] >= 0) return false;
		}
	return true;
}

inline bool Fits(const StashGrid& g, const ItemCatalog& cat, const std::string& id, int rot, int x, int y, int ignore = -1) {
	return FitsCells(g, Occupancy(g, cat, ignore), CellsOf(cat, id, rot), x, y);
}

// そのマスにある物の番号（無ければ -1）
inline int ItemAt(const StashGrid& g, const ItemCatalog& cat, int x, int y) {
	if (x < 0 || y < 0 || x >= g.w || y >= g.h) return -1;
	return Occupancy(g, cat)[(size_t)(y * g.w + x)];
}

// 置く。置けたら番号、置けなければ -1
inline int Place(StashGrid& g, const ItemCatalog& cat, const GridItem& it) {
	if (!Fits(g, cat, it.id, it.rot, it.x, it.y)) return -1;
	GridItem v = it;
	v.rot = ((v.rot % 4) + 4) % 4;
	v.rarity = Inventory::ClampRarity(v.rarity);
	g.items.push_back(v);
	return (int)g.items.size() - 1;
}

// 動かす（向きも変えられる）。置けなければ何も変えずに false
inline bool Move(StashGrid& g, const ItemCatalog& cat, int index, int x, int y, int rot) {
	if (index < 0 || index >= (int)g.items.size()) return false;
	GridItem& it = g.items[(size_t)index];
	if (!Fits(g, cat, it.id, rot, x, y, index)) return false;
	it.x = x; it.y = y; it.rot = ((rot % 4) + 4) % 4;
	return true;
}

inline bool Remove(StashGrid& g, int index, GridItem* out = nullptr) {
	if (index < 0 || index >= (int)g.items.size()) return false;
	if (out) *out = g.items[(size_t)index];
	g.items.erase(g.items.begin() + index);
	return true;
}

inline bool ToggleLock(StashGrid& g, int index) {
	if (index < 0 || index >= (int)g.items.size()) return false;
	g.items[(size_t)index].locked = !g.items[(size_t)index].locked;
	return true;
}

// 最初に空いている所：上の行から、左から順に見る。まず元の向きで全体を探し、無ければ1回回して探す
inline bool FindSpot(const StashGrid& g, const ItemCatalog& cat, const std::string& id, int& outX, int& outY, int& outRot) {
	const std::vector<int> occ = Occupancy(g, cat);
	for (int rot = 0; rot < 2; ++rot) {
		const Cells c = CellsOf(cat, id, rot);
		for (int y = 0; y + c.h <= g.h; ++y)
			for (int x = 0; x + c.w <= g.w; ++x)
				if (FitsCells(g, occ, c, x, y)) { outX = x; outY = y; outRot = rot; return true; }
	}
	return false;
}

// 自動で入れる時の順番：大きい物から、同じ大きさなら値段の高い物から（大きい物を先に置く方が隙間が少ない）
inline void SortForPacking(std::vector<GridItem>& v, const ItemCatalog& cat) {
	std::stable_sort(v.begin(), v.end(), [&](const GridItem& a, const GridItem& b) {
		const int aa = CellsOf(cat, a.id, 0).Area(), ba = CellsOf(cat, b.id, 0).Area();
		if (aa != ba) return aa > ba;
		const int ai = cat.IndexOf(a.id), bi = cat.IndexOf(b.id);
		if (ai != bi) return ai < bi;
		return a.rarity > b.rarity;
	});
}

// まとめて入れる（帰還した時の荷下ろしなど）。入らなかった分を、種類 × レア度ごとの個数で返す
inline std::vector<ItemStack> AddAll(StashGrid& g, const ItemCatalog& cat, const std::vector<ItemStack>& incoming) {
	std::vector<GridItem> one;
	for (const ItemStack& s : incoming)
		for (int k = 0; k < s.count && k < 10000; ++k) one.push_back(GridItem{ s.id, s.rarity });
	SortForPacking(one, cat);
	std::vector<ItemStack> left;
	for (GridItem& it : one) {
		if (FindSpot(g, cat, it.id, it.x, it.y, it.rot)) Place(g, cat, it);
		else Inventory::Add(left, it.id, it.rarity, 1);
	}
	return left;
}

// 整える：鍵の付いていない物を、大きい物から左上へ詰め直す。全部入らなければ元のまま false
inline bool Tidy(StashGrid& g, const ItemCatalog& cat) {
	const StashGrid before = g;
	std::vector<GridItem> loose;
	std::vector<GridItem> kept;
	for (const GridItem& it : g.items) (it.locked ? kept : loose).push_back(it);
	g.items = kept;
	SortForPacking(loose, cat);
	for (GridItem& it : loose) {
		if (!FindSpot(g, cat, it.id, it.x, it.y, it.rot) || Place(g, cat, it) < 0) { g = before; return false; }
	}
	return true;
}

// 回収物からストレージへ、まとめて移す（大きい物から、左上から最初に空いている所へ）。移した数を返す。
// 入らなかった物は回収物の同じ場所に残る
inline int TransferAll(StashGrid& from, StashGrid& to, const ItemCatalog& cat) {
	std::vector<GridItem> order = from.items;
	SortForPacking(order, cat);
	std::vector<GridItem> stay;
	int moved = 0;
	for (const GridItem& src : order) {
		GridItem it = src;
		it.locked = false;
		if (FindSpot(to, cat, it.id, it.x, it.y, it.rot) && Place(to, cat, it) >= 0) { ++moved; continue; }
		stay.push_back(src);
	}
	// 残った物は、元の並び順・元の場所のまま
	std::vector<GridItem> kept;
	for (const GridItem& a : from.items) {
		for (size_t k = 0; k < stay.size(); ++k) {
			const GridItem& b = stay[k];
			if (a.id == b.id && a.rarity == b.rarity && a.x == b.x && a.y == b.y && a.rot == b.rot) {
				kept.push_back(a);
				stay.erase(stay.begin() + (long)k);
				break;
			}
		}
	}
	from.items = kept;
	return moved;
}

// 回収物のマス目に入れる：入りきらなければ、下へ1行ずつ伸ばして入れ直す（回収物は捨てずに全部見せる）。
// 空なら width×width から始める（前の回収物が残っていれば、その大きさから）。maxH まで伸ばしても入らなかった分を返す
inline std::vector<ItemStack> AddGrowing(StashGrid& g, const ItemCatalog& cat, const std::vector<ItemStack>& incoming,
                                         int width, int maxH) {
	if (g.items.empty() || g.w <= 0 || g.h <= 0) { g.w = width; g.h = width; }
	std::vector<ItemStack> left = AddAll(g, cat, incoming);
	while (!left.empty() && g.h < maxH) {
		++g.h;
		left = AddAll(g, cat, left);
	}
	return left;
}

// 大きさを合わせ、置き方を確かめる（セーブを読んだ後・stash.json で大きさを変えた後）。
// 前から順に、はみ出す・重なる物を外して、外した分を返す。鍵や向きはそのまま（知らない種類は1マスとして扱う）
inline std::vector<ItemStack> Normalize(StashGrid& g, const ItemCatalog& cat, int w, int h) {
	std::vector<GridItem> all = g.items;
	g.w = w; g.h = h;
	g.items.clear();
	std::vector<ItemStack> out;
	for (const GridItem& it : all) {
		if (Place(g, cat, it) < 0) Inventory::Add(out, it.id, it.rarity, 1);
	}
	return out;
}

// 数える（端末の一覧・露店の品出し用）
inline int Count(const StashGrid& g, const std::string& id, int rarity) {
	int n = 0;
	for (const GridItem& it : g.items) if (it.id == id && it.rarity == rarity) ++n;
	return n;
}
inline int Total(const StashGrid& g) { return (int)g.items.size(); }
inline std::vector<ItemStack> Stacks(const StashGrid& g) {
	std::vector<ItemStack> v;
	for (const GridItem& it : g.items) Inventory::Add(v, it.id, it.rarity, 1);
	return v;
}
// 空いているマスの数
inline int FreeCells(const StashGrid& g, const ItemCatalog& cat) {
	int n = 0;
	for (int v : Occupancy(g, cat)) n += v < 0 ? 1 : 0;
	return n;
}

} // namespace Grid

// stash.json：{ "w": 10, "h": 6 }。保管庫の大きさ（強化で広げる時の基準）。範囲外・壊れていれば既定
namespace StashConfig {
inline StashGrid DecodeSize(const std::string& text) {
	StashGrid g;
	Json j;
	if (!j.Parse(text)) return g;
	const int w = SaveCodec::ReadNonNegInt(j, "w", g.w), h = SaveCodec::ReadNonNegInt(j, "h", g.h);
	if (w >= 4 && w <= 20) g.w = w;
	if (h >= 3 && h <= 16) g.h = h;
	return g;
}
} // namespace StashConfig
