//============================================================
// ShopRecords — お店の記録（セーブする形）
//   値札の引き継ぎ・値段の当たりの記録（後で図鑑に出す）・売れた物の記録。
//   セーブする状態（GameState）とお店のロジック（ShopSim.h）の両方から使うので、ここだけ分けてある。
//============================================================
#pragma once
#include <string>

// 種類 × レア度ごとに、最後に付けた値札（同じ物を在庫に入れた時に、この値段から始める）
struct PriceMemo {
	std::string id;
	int rarity = 1;
	int price = 0;
};

// 種類 × レア度ごとの、値段の当たり（図鑑に出す。平均ではなく境目を持つ）
//   okMax   … 「安い」か「いいね」で買われた一番高い値段（0 = まだ無い）
//   highMin … 「高い」と言われた一番安い値段（0 = まだ無い）
//   本当の値段は okMax 以上・highMin 未満のどこか。売るたびに範囲が狭まる
struct PriceRecord {
	std::string id;
	int rarity = 1;
	int okMax = 0;
	int highMin = 0;
};

// 売れた物1つ（お店の「中」の表示に、新しい物から出す）
struct SaleRecord {
	std::string id;
	int rarity = 1;
	int price = 0;
	int reaction = 0;   // StallSim::Reaction の番号（安い・いいね）
};
