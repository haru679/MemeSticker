//============================================================
// NotificationCenter — 基盤の通知（トースト）
//
//   システム台帳（層4。基盤専用・いちばん手前）に1枚のサーフェスを置き、縦に4段並べる。
//     ・モード通知（1段）… 基盤のモードの切り替え（クリック透過・常時描画）。
//                         何度切り替えても1段を上書きする（3段に積むと読みにくいため）
//     ・通常の通知（3段）… それ以外。新しいものほどモード通知の近くに出る
//   段の向きは置き場所に合わせる。下寄り（基準が下）なら下から「モード → 通常」、
//   上寄り・中央なら上から「モード → 通常」。モード通知が無い時は、通常の通知が端から詰める。
//     ・文だけの通知 … 2.5秒で消える
//     ・ボタン付き   … 押されるまで残る（はい／いいえ、詰み防止の逃げ道など）
//   すべての通知に × を付ける（Windows の通知と同じ）。ボタン付きを × で閉じた時は
//   どれも選ばなかったことになり、押された時の処理に -1 が渡る。
//
//   クリックを拾うのは × とボタンの所だけ。文の上は下のものへ素通しにする。
//   消える時刻にだけ起きて描き直すので、出ていない間のコストは0（ダーティ制御）。
//
//   移動モードの間は、通知の場所に見本の枠を出し、ドラッグで動かせる
//   （通知は数秒で消えるので、見本が無いと掴めない）。
//============================================================
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <functional>
#include "Placement.h"
#include "UiWidgets.h"

class SurfaceManager;
class InputState;

class NotificationCenter
{
public:
	// 押された時の処理。index = 押されたボタンの番号（0〜）、× なら -1
	using Result = std::function<void(int index)>;

	void Create(SurfaceManager& systemLedger, InputState& input,
	            const int& cursorX, const int& cursorY);

	// 文だけの通知（2.5秒で消える）
	void Show(const std::string& text);
	// モード通知（1段を上書き。2.5秒で消える）
	void ShowMode(const std::string& text);
	// ボタン付きの通知（押されるか × まで残る）
	void Show(const std::string& text, const std::vector<std::string>& buttons, Result onResult);

	// 毎フレーム。消える時刻を過ぎたものを消し、ボタンの操作を受ける。戻り値は再描画が要るか
	bool Update(long long nowMs);
	// 次に消える時刻（無ければ -1）。ループはこの時刻に起きればよい
	long long NextExpireAt() const;

	// 移動モード（見本の枠を出し、ドラッグで動かせる）
	void SetMoveMode(bool on);
	bool IsMoveMode() const { return m_moveMode; }

	int SurfaceId() const { return m_surfaceId; }
	static int Width();
	static int Height();

private:
	struct Item {
		std::string text;
		std::vector<std::string> buttons;
		Result onResult;
		long long expireAt = -1;         // -1 = 押されるまで残る
		UiButton close;
		std::vector<UiButton> btns;
	};

	void Draw(const DrawContext* dc);
	int  HitTest(const HitTestContext* hc) const;
	void Layout();                       // 各通知の × とボタンの矩形を決める
	RECT SlotRect(int slot) const;       // 端から slot 番目の枠（0 = 端。向きは置き場所で決まる）
	bool FromBottom() const;             // 下から積むか（置き場所の基準が下寄りなら true）
	void LayoutItem(Item& it, const RECT& r);
	void Push(Item item);
	void Finish(size_t index, int result);   // 閉じて、押された時の処理を呼ぶ
	void FinishMode();                       // モード通知を閉じる

	SurfaceManager* m_ledger = nullptr;
	InputState*     m_input = nullptr;
	const int*      m_cursorX = nullptr;
	const int*      m_cursorY = nullptr;

	int  m_surfaceId = 0;
	bool m_moveMode = false;
	bool m_dirty = false;
	long long m_nowMs = 0;
	std::vector<Item> m_items;           // 通常の通知。古い順（最大3件）
	Item m_mode;                         // モード通知（1段）
	bool m_hasMode = false;
	Anchor m_layoutAnchor = Anchor::BottomCenter;   // 最後に並べた時の基準（向きが変わったら並べ直す）
	UiStyle m_style;
};
