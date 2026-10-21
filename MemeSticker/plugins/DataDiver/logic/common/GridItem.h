//============================================================
// GridItem — マス目に置いた素材1個と、マス目そのもの（セーブする形）
//   セーブする状態（GameState）とマス目の操作（StashGrid.h）の両方から使うので、ここだけ分けてある。
//============================================================
#pragma once
#include <string>
#include <vector>

struct GridItem {
	std::string id;           // 素材の種類（拡張子）
	int  rarity = 1;          // 1〜5
	int  x = 0, y = 0;        // 形の左上のマス
	int  rot = 0;             // 右回りに 90° × rot（0〜3）
	bool locked = false;      // 鍵：整える時に動かさない
};

struct StashGrid {
	int w = 10, h = 6;
	std::vector<GridItem> items;
};
