//============================================================
// CrackView — デスクトップ層の亀裂の表示
//
//   亀裂1つ＝サーフェス1枚。基盤では動かせない（ドラッグ不可）。
//   見た目は仮：壊れたデータ風の欠片が時々ちらつく。ちらつきは数百msごとに
//   起きて描き直すだけで、毎フレームは回さない（低負荷の方針）。
//   クリックを拾うのは真ん中の割れ目だけ。周りは透明で、下のアイコンなどに届く。
//   次に上書きされる亀裂（枠が満杯の時の一番古い物）は薄く描いて見分けられるようにする。
//============================================================
#pragma once
#include <string>
#include "../DDState.h"

namespace CrackView {
	// 状態（GameState.cracks）と表示を合わせる。生まれた・消えた・設定が変わった時に呼ぶ
	void Sync(DDState* st);
	// 全部消す（停止時など）
	void Clear(DDState* st);
	// 消える演出の終わった物を片付ける（OnUpdate から）
	void UpdateFades(DDState* st);
	// 消える演出を描く（Draw から）
	void DrawFade(DDState* st, const CrackFade& f, const DrawContext* dc);

	bool Owns(int localId);   // この番号が亀裂のサーフェスか
	void Draw(DDState* st, int localId, const DrawContext* dc);
	int  HitTest(DDState* st, int localId, const HitTestContext* hc);

	// 見せ方の調整（入る演出・小窓で、ふだんより強く見せる時に使う）
	struct CrackFx {
		uint32_t tick = 0;          // 見た目のコマ番号
		float alpha = 1.0f;         // 全体の濃さ
		float widen = 1.0f;         // 割れ目の太さの倍率（1 = ふだん）
		float tall = 1.0f;          // 縦の倍率
		float slice = 1.0f;         // 横のずれの大きさの倍率
		float glow = 1.0f;          // モヤの強さの倍率
		int   split = -1;           // 色のずれの幅（-1 = ふだん通り：ずれの瞬間だけ開く）
		bool  forceGlitch = false;  // このコマを必ず「横のずれ」にする
		int   extraNoise = 0;       // 砂嵐を増やす数
		float square = 0.0f;        // 0 = 割れ目の形 / 1 = 上下まで同じ太さ（画面を覆い切る時）
	};
	// 亀裂を (cx, cy) を中心に描く。サーフェスの中でも、全画面の演出の中でも使える
	void Paint(DDState* st, const Crack& c, const DrawContext* dc, int cx, int cy, const CrackFx& fx);
	// 亀裂が画面のどこに出ているか（モヤを含むサーフェスの範囲）
	bool ScreenRect(DDState* st, const Crack& c, RECT& out);
	// 深さの段（0〜4。見た目の5段）
	int  TierOf(const DDState* st, const Crack& c);
	// 深さの呼び名（段ごと）。裏の世界は測り切れないので、層の数は見せずに呼び名で濁す
	const char* DepthName(const DDState* st, const Crack& c);
	// 亀裂の識別記号（"◇k7*q" のような、頭の記号＋4文字。英字は小文字）。英数字と一部の記号で、バグった感じを出しつつ見分けられるように。
	// 生まれた順の番号は見せない。同じ亀裂はいつも同じ記号（id とセーブの乱数の種から決まる）
	std::string Code(const DDState* st, const Crack& c);
	// 縁の色（演出の帯などに同じ色を使う）
	void LookColors(DDState* st, const Crack& c, float a[3], float b[3]);
	// 素材のレア度（1〜5）の色。亀裂の5段と同じ色（潜行の素材・お店の棚で使う）
	void RarityColors(DDState* st, int rarity, float a[3], float b[3]);
	// 縁の内側を2色の間の淡い色へ寄せる強さ（0〜1。シアン＋マゼンタの段だけ小さい）
	float EdgeBlend(const DDState* st, const Crack& c);

	// 選ぶ（1回目のダブルクリック）：少し広がって、強く見せたまま待つ。もう一度ダブルクリックで入る。
	// 時間が過ぎた・別の亀裂を選んだ・亀裂が消えたら元に戻る
	void  Select(DDState* st, uint32_t id);
	void  Deselect(DDState* st);
	bool  IsSelected(const DDState* st, uint32_t id);
	float SelectAmount(const DDState* st);              // 広がり具合 0〜1
	void  SelectedFx(const DDState* st, CrackFx& fx);   // 選んでいる時の見せ方（入る演出はここから始める）
	// 時間切れを確かめる。次に起きてほしい ms（選んでいなければ -1）
	int   UpdateSelection(DDState* st);

	// 左ボタンが押された。亀裂のダブルクリックなら true と、その亀裂の id を返す
	bool OnMouseDown(DDState* st, uint32_t& doubleClicked);

	// ちらつきの間隔（ms）。表示している亀裂が無ければ -1
	int  FlickerIntervalMs(const DDState* st);
}
