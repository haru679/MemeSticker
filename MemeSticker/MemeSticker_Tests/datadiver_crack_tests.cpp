#include "gtest/gtest.h"
#include "logic/desktop/CrackSystem.h"   // plugins\DataDiver（追加のインクルードディレクトリ）
#include "logic/desktop/SpawnLayout.h"
#include <set>

namespace {
	constexpr int64_t kMin = 60LL * 1000;

	CrackRules Rules() {
		CrackRules r;
		r.slotCount = 5;
		r.intervalMs = 20 * kMin;
		return r;
	}
	CrackState Fresh(uint32_t seed = 123) {
		CrackState s;
		s.seed = seed;
		return s;
	}
}

//------------------------------------------------------------
// 生まれる
//------------------------------------------------------------
TEST(DDCrack, FirstAdvanceOnlySchedules) {
	CrackState s = Fresh();
	EXPECT_EQ(CrackSystem::Advance(s, Rules(), 0, 10), 0);
	EXPECT_EQ(s.nextSpawnMs, 20 * kMin);
	EXPECT_EQ(s.slots.size(), 5u);
	EXPECT_EQ(CrackSystem::ActiveCount(s), 0);
}

TEST(DDCrack, BornEveryInterval) {
	CrackState s = Fresh();
	const CrackRules r = Rules();
	CrackSystem::Advance(s, r, 0, 10);
	EXPECT_EQ(CrackSystem::Advance(s, r, 20 * kMin - 1, 10), 0);
	EXPECT_EQ(CrackSystem::Advance(s, r, 20 * kMin, 10), 1);
	EXPECT_EQ(CrackSystem::ActiveCount(s), 1);
	EXPECT_EQ(CrackSystem::Advance(s, r, 60 * kMin, 10), 2);   // 40分・60分の2つ
	EXPECT_EQ(CrackSystem::ActiveCount(s), 3);
	EXPECT_EQ(s.nextSpawnMs, 80 * kMin);
}

TEST(DDCrack, BornTimeIsTheScheduledTime) {
	CrackState s = Fresh();
	const CrackRules r = Rules();
	CrackSystem::Advance(s, r, 0, 10);
	CrackSystem::Advance(s, r, 45 * kMin, 10);   // 20分・40分に生まれている
	std::set<int64_t> born;
	for (const Crack& c : s.slots) if (c.active) born.insert(c.bornMs);
	EXPECT_EQ(born, (std::set<int64_t>{ 20 * kMin, 40 * kMin }));
}

//------------------------------------------------------------
// 溢れたらローテ
//------------------------------------------------------------
TEST(DDCrack, OverflowReplacesOldest) {
	CrackState s = Fresh();
	const CrackRules r = Rules();
	for (int i = 0; i < 5; ++i) CrackSystem::SpawnAt(s, r, i, 10);   // id 1〜5
	EXPECT_EQ(CrackSystem::NextToBeReplaced(s), 1u);
	const uint32_t replaced = CrackSystem::SpawnAt(s, r, 99, 10);    // id 6
	EXPECT_EQ(replaced, 1u);
	EXPECT_EQ(CrackSystem::ActiveCount(s), 5);
	EXPECT_EQ(CrackSystem::Find(s, 1), nullptr);
	EXPECT_NE(CrackSystem::Find(s, 6), nullptr);
	EXPECT_EQ(CrackSystem::NextToBeReplaced(s), 2u);
}

TEST(DDCrack, NoReplaceWhileThereIsRoom) {
	CrackState s = Fresh();
	CrackSystem::SpawnAt(s, Rules(), 0, 10);
	EXPECT_EQ(CrackSystem::NextToBeReplaced(s), 0u);
}

TEST(DDCrack, ReplacedCrackMovesToAnotherPoint) {
	const CrackRules r = Rules();
	for (uint32_t seed = 1; seed < 200; ++seed) {   // どの種でも成り立つ
		CrackState s = Fresh(seed);
		for (int i = 0; i < 5; ++i) CrackSystem::SpawnAt(s, r, i, 10);
		const int oldPoint = CrackSystem::Find(s, 1)->spawnIndex;
		CrackSystem::SpawnAt(s, r, 99, 10);
		EXPECT_NE(CrackSystem::Find(s, 6)->spawnIndex, oldPoint) << "seed=" << seed;
	}
}

TEST(DDCrack, ActiveCracksNeverShareAPoint) {
	const CrackRules r = Rules();
	CrackState s = Fresh(7);
	for (int i = 0; i < 40; ++i) {
		CrackSystem::SpawnAt(s, r, i, 10);
		std::set<int> used;
		for (const Crack& c : s.slots) if (c.active) EXPECT_TRUE(used.insert(c.spawnIndex).second);
	}
}

// 長く離れていても、最後の枠の数だけ作る（番号は飛ばした分も進む）
TEST(DDCrack, LongAbsenceKeepsOnlyLastSlots) {
	CrackState s = Fresh();
	const CrackRules r = Rules();
	CrackSystem::Advance(s, r, 0, 10);
	const int born = CrackSystem::Advance(s, r, 100 * 20 * kMin, 10);   // 100回分
	EXPECT_EQ(born, 5);
	EXPECT_EQ(CrackSystem::ActiveCount(s), 5);
	EXPECT_EQ(s.nextId, 101u);
	std::set<uint32_t> ids;
	for (const Crack& c : s.slots) ids.insert(c.id);
	EXPECT_EQ(ids, (std::set<uint32_t>{ 96, 97, 98, 99, 100 }));
	EXPECT_EQ(s.nextSpawnMs, 101 * 20 * kMin);
}

TEST(DDCrack, SameSeedSameResult) {
	const CrackRules r = Rules();
	CrackState a = Fresh(42), b = Fresh(42);
	for (int i = 0; i < 12; ++i) { CrackSystem::SpawnAt(a, r, i, 10); CrackSystem::SpawnAt(b, r, i, 10); }
	for (size_t i = 0; i < a.slots.size(); ++i) {
		EXPECT_EQ(a.slots[i].id, b.slots[i].id);
		EXPECT_EQ(a.slots[i].spawnIndex, b.slots[i].spawnIndex);
		EXPECT_EQ(a.slots[i].depth, b.slots[i].depth);
	}
}

TEST(DDCrack, DepthStaysInRange) {
	CrackRules r = Rules();
	r.depthMin = 2; r.depthMax = 6;
	CrackState s = Fresh(9);
	for (int i = 0; i < 100; ++i) {
		CrackSystem::SpawnAt(s, r, i, 10);
		for (const Crack& c : s.slots) if (c.active) { EXPECT_GE(c.depth, 2); EXPECT_LE(c.depth, 6); }
	}
}

//------------------------------------------------------------
// 強化で枠が増える・取り置き・消す
//------------------------------------------------------------
TEST(DDCrack, MoreSlotsAfterUpgrade) {
	CrackState s = Fresh();
	CrackRules r = Rules();
	for (int i = 0; i < 5; ++i) CrackSystem::SpawnAt(s, r, i, 12);
	r.slotCount = 6;
	EXPECT_EQ(CrackSystem::SpawnAt(s, r, 9, 12), 0u);   // 増えた枠に入り、上書きしない
	EXPECT_EQ(CrackSystem::ActiveCount(s), 6);
}

TEST(DDCrack, ReserveIsUntouchedByRotation) {
	CrackState s = Fresh();
	const CrackRules r = Rules();
	CrackSystem::EnsureSlots(s, r);
	ASSERT_EQ(s.reserve.size(), 2u);
	Crack kept; kept.active = true; kept.id = 500; kept.spawnIndex = 0; kept.depth = 6;
	s.reserve[0] = kept;
	s.nextId = 501;
	for (int i = 0; i < 30; ++i) CrackSystem::SpawnAt(s, r, i, 10);
	ASSERT_NE(CrackSystem::Find(s, 500), nullptr);
	for (const Crack& c : s.slots) EXPECT_NE(c.spawnIndex, 0);   // 取り置きの場所は使わない
}

TEST(DDCrack, RemoveFreesTheSlot) {
	CrackState s = Fresh();
	const CrackRules r = Rules();
	CrackSystem::SpawnAt(s, r, 0, 10);
	EXPECT_TRUE(CrackSystem::Remove(s, 1));
	EXPECT_FALSE(CrackSystem::Remove(s, 1));
	EXPECT_EQ(CrackSystem::ActiveCount(s), 0);
}

//------------------------------------------------------------
// 出現場所（おまかせ）
//------------------------------------------------------------
TEST(DDSpawn, MorePointsThanSlots) {
	EXPECT_GE(SpawnLayout::PointCountFor(5), 8);
	EXPECT_GT(SpawnLayout::PointCountFor(5), 5);
	EXPECT_GT(SpawnLayout::PointCountFor(8), 8);
}

TEST(DDSpawn, InsideMarginsAndDeterministic) {
	const auto a = SpawnLayout::Scattered(10, 77);
	const auto b = SpawnLayout::Scattered(10, 77);
	ASSERT_EQ(a.size(), 10u);
	for (size_t i = 0; i < a.size(); ++i) {
		EXPECT_EQ(a[i].x, b[i].x);
		EXPECT_EQ(a[i].y, b[i].y);
		EXPECT_GE(a[i].x, 700); EXPECT_LE(a[i].x, 9300);
		EXPECT_GE(a[i].y, 700); EXPECT_LE(a[i].y, 9300);
	}
}

// 数を増やしても、前の点は変わらない（強化で枠が増えても亀裂の場所がずれない）
TEST(DDSpawn, AddingPointsKeepsEarlierOnes) {
	const auto a = SpawnLayout::Scattered(8, 5);
	const auto b = SpawnLayout::Scattered(12, 5);
	for (size_t i = 0; i < a.size(); ++i) {
		EXPECT_EQ(a[i].x, b[i].x);
		EXPECT_EQ(a[i].y, b[i].y);
	}
}

TEST(DDSpawn, PointsAreSpreadOut) {
	const auto p = SpawnLayout::Scattered(8, 3);
	long long minD = -1;
	for (size_t i = 0; i < p.size(); ++i)
		for (size_t j = i + 1; j < p.size(); ++j) {
			const long long dx = p[i].x - p[j].x, dy = p[i].y - p[j].y;
			const long long d = dx * dx + dy * dy;
			if (minD < 0 || d < minD) minD = d;
		}
	EXPECT_GT(minD, 1000LL * 1000);   // どの2点も画面の1割以上離れている
}

TEST(DDSpawn, AvoidsGivenRects) {
	// 左の帯（アイコンが並ぶ所のつもり）を避ける
	const std::vector<NormRect> avoid = { NormRect{ 0, 0, 2500, 10000 } };
	const auto p = SpawnLayout::Scattered(8, 11, avoid);
	for (const SpawnPoint& s : p) EXPECT_GT(s.x, 2500 + 300) << s.x;
}

//------------------------------------------------------------
// crack.json（数値をビルドし直さずに変える）
//------------------------------------------------------------
#include "logic/desktop/CrackConfig.h"

TEST(DDCrackConfig, ReadsValues) {
	const CrackRules r = CrackConfig::Decode(
		R"({ "intervalSec": 30, "slots": 7, "reserve": 3, "depthMin": 1, "depthMax": 9 })");
	EXPECT_EQ(r.intervalMs, 30000);
	EXPECT_EQ(r.slotCount, 7);
	EXPECT_EQ(r.reserveCount, 3);
	EXPECT_EQ(r.depthMin, 1);
	EXPECT_EQ(r.depthMax, 9);
}

TEST(DDCrackConfig, BrokenOrOddValuesFallBackToDefaults) {
	const CrackRules def;
	const CrackRules a = CrackConfig::Decode("broken");
	EXPECT_EQ(a.intervalMs, def.intervalMs);
	EXPECT_EQ(a.slotCount, def.slotCount);
	const CrackRules b = CrackConfig::Decode(
		R"({ "intervalSec": 0, "slots": 0, "depthMin": 5, "depthMax": 2 })");
	EXPECT_EQ(b.intervalMs, def.intervalMs);   // 0秒は無し
	EXPECT_EQ(b.slotCount, def.slotCount);     // 0枠は無し
	EXPECT_EQ(b.depthMin, def.depthMin);       // 最小 > 最大は無し
	EXPECT_EQ(b.depthMax, def.depthMax);
}

TEST(DDCrackConfig, ShorterIntervalPullsScheduleIn) {
	CrackState s;
	s.nextSpawnMs = 1000 + 20 * 60 * 1000;   // 20分の間隔で決まっていた予定
	CrackRules r;
	r.intervalMs = 30 * 1000;                 // 30秒に縮めた
	CrackSystem::ClampSchedule(s, r, 1000);
	EXPECT_EQ(s.nextSpawnMs, 1000 + 30 * 1000);
	r.intervalMs = 60 * 60 * 1000;            // 長くした時は今の予定のまま
	CrackSystem::ClampSchedule(s, r, 1000);
	EXPECT_EQ(s.nextSpawnMs, 1000 + 30 * 1000);
}
