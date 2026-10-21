//============================================================
// GridItem — マス目に置いた素材1個と、マス目そのもの（セーブする形）
//   ストレージ・携帯メモリ・お店の在庫で同じ形を使う（値札はお店の在庫だけ）。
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
	// お店の在庫に置いた時だけ使う（ストレージ・携帯メモリでは 0）
	int  price = 0;           // 値札（0 = 値札なし。値札の無い物は売れない）
	int  reaction = 0;        // 最後の客の反応（StallSim::Reaction の番号。0 = まだ無い）
};

struct StashGrid {
	int w = 10, h = 6;
	std::vector<GridItem> items;
};

// 掴んで動かしている素材（画面の操作で使う。離すまで、どのマス目からも抜いておく。セーブしない）
struct GridHold {
	bool     active = false;
	GridItem item;              // 今の向きを含む
	GridItem from;              // 元の場所（置けなかった時に戻す）
	int      source = 0;        // 元のマス目（呼ぶ側が決める番号）
	int      grabX = 0, grabY = 0;   // 素材の左上から見た、掴んだ所（px）
};
