//============================================================
// DiveView — 全画面：亀裂に入る演出 → 潜行の画面（今は仮のボーナス部屋）→ 戻る演出
//
//   入る演出の間は透明な所が残り、デスクトップの上で亀裂が裂けて広がる。
//   黒に染まった後は不透明で、デスクトップを完全に隠す（普通の全画面ゲームと同じ）。
//
//   キーボード：入る時に TakeKeyboardFocus で前面を取り、キーを他のアプリへ流さない。
//   疑似フルスクリーン：演出（透明な所が要る段）はオーバーレイ、遊ぶ画面は基盤の疑似フルスクリーン層。
//   前面から外れても止めない（他のアプリを見ながら動き続ける）。前面でない間はキーを受けない。
//   止まるのは Esc のポーズと、基盤の退避の時。基盤にこの層が無い時は、オーバーレイ1枚で通し、
//   前面から外れたら止めてデスクトップ層へ下げる（設計メモ 3章・8章）。
//   カーソルは、遊んでいて自分の画面が一番手前の所でだけ消す（ランチャーなどの上では出す）。
//   部屋の中は固定の刻み（BonusRoom::kStepSec）で進め、キーは「入力の命令」にして渡す。
//   Tab で携帯メモリを開き、その場で並べ替え・回す・捨てる（開いている間は部屋の時間を止め、カーソルを出す）。
//
//   時間と強さは data\transition.json（logic\dive\Transition.h）。
//   開発用キー「入る演出を確認する」で、亀裂を消さずに何度でも見られる（少し見せて自動で戻る）。
//============================================================
#pragma once
#include "../DDState.h"

namespace DiveView {
	bool IsActive(const DDState* st);

	// data\transition.json を読む（起動時）
	void LoadTimings(DDState* st);

	// 入る。crack が nullptr なら、画面の真ん中に仮の亀裂を置いて演出だけ見せる。
	// preview = true なら、亀裂を消さず、部屋を少し見せて自動で戻る（開発用）。
	// クリック・キーの直後に呼ぶこと（キーボードを受け取るため。Windows は操作の直後でないと前面にさせない）
	void Begin(DDState* st, const Crack* crack, bool preview);

	void Update(DDState* st, double deltaMs);
	void Draw(DDState* st, const DrawContext* dc);
	void OnKey(DDState* st, int vk, bool down);

	// 後ろへ下がっている潜行の画面を手前に戻して再開する（ホットキー）
	void BringBack(DDState* st);

	// 停止の時：表示の記録だけ忘れる（サーフェスは基盤が片付ける）
	void Forget(DDState* st);
}
