//============================================================
// Loot — ボーナス部屋に落ちている素材を決める
//
//   数は亀裂の深さで増え（4 + 深さ）、深いほど高いレア度が出る。
//   出るレア度の上限は「深さの段（1〜5）+ 1」。段に近いレア度ほど出やすい。
//   置き場所は部屋の中にまばらに、入口（プレイヤーの始めの位置）と出口の近くは避ける。
//   乱数は種から決める（同じ亀裂なら同じ並び）。Windows にも基盤にも触らない。
//============================================================
#pragma once
#include "BonusRoom.h"
#include "../common/Items.h"
#include "../desktop/CrackSystem.h"   // Mix

namespace Loot {

// 深さ（crack.json の範囲）を、素材のレア度に合わせた段 1〜5 にする
inline int TierOf(int depth, int depthMin, int depthMax) {
	const int span = (depthMax >= depthMin) ? depthMax - depthMin + 1 : 1;
	int t = 1 + (depth - depthMin) * 5 / span;
	if (t < 1) t = 1;
	if (t > 5) t = 5;
	return t;
}

// レア度 r の出やすさ（段 tier の亀裂で）。0 は出ない
inline int Weight(int rarity, int tier) {
	if (rarity > tier + 1) return 0;
	const int d = rarity > tier ? rarity - tier : tier - rarity;
	const int w = 6 - 2 * d;   // 段と同じ：6、1つ違い：4、2つ違い：2
	return w > 0 ? w : 1;
}

inline std::vector<Pickup> Generate(const BonusRoom& room, const ItemCatalog& cat, uint32_t seed, int tier) {
	std::vector<Pickup> out;
	if (cat.defs.empty()) return out;
	int total = 0;
	for (const ItemDef& d : cat.defs) total += Weight(d.rarity, tier);
	if (total <= 0) return out;

	const int count = 4 + tier;
	const float margin = 80.0f;
	for (int i = 0, tries = 0; (int)out.size() < count && tries < count * 40; ++tries) {
		const uint32_t k = CrackSystem::Mix(seed ^ (0x9E3779B9u * (uint32_t)(tries + 1)));
		Pickup p;
		p.x = margin + (float)(k % 10000u) / 10000.0f * (room.worldW - 2 * margin);
		p.y = margin + (float)((k >> 14) % 10000u) / 10000.0f * (room.worldH - 2 * margin);
		// 入口と出口の近くは避ける・他の素材と重ねない
		const float sx = p.x - room.px, sy = p.y - room.py;
		if (sx * sx + sy * sy < 300.0f * 300.0f) continue;
		const float ex = p.x - (room.exitX + room.exitW * 0.5f), ey = p.y - (room.exitY + room.exitH * 0.5f);
		if (ex * ex + ey * ey < 200.0f * 200.0f) continue;
		bool close = false;
		for (const Pickup& q : out) {
			const float dx = q.x - p.x, dy = q.y - p.y;
			if (dx * dx + dy * dy < 120.0f * 120.0f) { close = true; break; }
		}
		if (close) continue;
		// 種類：出やすさの重みで選ぶ
		int r = (int)(CrackSystem::Mix(k + 0x51u) % (uint32_t)total);
		for (size_t d = 0; d < cat.defs.size(); ++d) {
			r -= Weight(cat.defs[d].rarity, tier);
			if (r < 0) { p.item = (int)d; break; }
		}
		out.push_back(p);
		++i;
	}
	return out;
}

// 拾った物（素材の番号の並び）を、倉庫の形（種類ごとの個数）にまとめて足す
inline void PutInto(std::vector<ItemStack>& stash, const std::vector<int>& bag, const ItemCatalog& cat) {
	for (int idx : bag)
		if (idx >= 0 && idx < (int)cat.defs.size()) Inventory::Add(stash, cat.defs[(size_t)idx].id, 1);
}

} // namespace Loot
