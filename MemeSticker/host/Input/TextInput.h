//============================================================
// TextInput — 文字入力の受付（ホスト側・Windows依存の部分）
//
//   テキスト欄に文字を打つ間だけ、オーバーレイがOSの文字入力を受ける。
//     ・文字：WM_CHAR（IMEの確定文字列もOSが WM_CHAR にして送ってくる）
//     ・編集キー：WM_KEYDOWN（OSのキーリピート込み）
//   IMEの変換中の表示はOSの標準の窓に任せる（欄の中には出さない）。
//   ホストがIMEに触るのは「有効/無効」と「変換窓・候補窓の位置」だけ。
//
//   持ち主は同時に1つだけ（キーボードのフォーカスと同じ考え方）。
//   ホストの都合で終わらせる時（Cancel）は、持ち主の欄が取り消しにする。
//   ホストは文字列を持たない。文字列・上限・受け付ける文字は欄（DLL側）の担当。
//
//   オーバーレイのIMEは既定で無効。ステッカー等を触ってオーバーレイが前面に
//   なった時に、打鍵で変換窓が出ないようにするため。
//
//   デスクトップ層の欄でも、文字を受けるのはオーバーレイ（一番下のウィンドウは前面に
//   しない）。欄がどちらの層にあるかは、変換窓の位置を画面座標に直す時にだけ使う。
//============================================================
#pragma once
#include <windows.h>
#include "TextInputCore.h"

class SurfaceManager;

class TextInput
{
public:
	// 起動時に1回。ここでオーバーレイのIMEを無効にしておく。
	void Init(HWND hwnd, SurfaceManager* surfaces);
	// デスクトップ層の台帳。差しておくと、デスクトップ層の欄でも変換窓が欄に寄る
	void SetDesktopSurfaces(SurfaceManager* desktop) { m_desktop = desktop; }

	// 文字入力を始める／位置を更新する。何度呼んでもよい。
	// 持ち主やサーフェスが変わった時だけ、入力をやり直す（溜まった分は捨てる）。
	// キャレットが動いた時だけ、IMEの窓の位置を合わせ直す（毎フレーム触らない）。
	void Begin(int owner, int surfaceId, int caretX, int caretY, int caretH, bool allowIme);

	// 持ち主が自分で終える（Enter・Esc・欄の外を押した等）。持ち主以外は効かない。
	void End(int owner);

	// ホストの都合で終える（ホットキー・別の物を触った・前面でなくなった等）。
	// 持ち主は IsActive が false になったことで気づき、取り消しにする。
	void Cancel();

	bool IsActive(int owner, int surfaceId) const {
		return m_owner != MEMESTICKER_NO_FOCUS && m_owner == owner && m_surfaceId == surfaceId;
	}
	bool IsAnyActive() const { return m_owner != MEMESTICKER_NO_FOCUS; }
	int  Owner() const { return m_owner; }
	int  SurfaceId() const { return m_surfaceId; }

	// 溜まった文字・キーを1件取り出す。持ち主以外には何も返さない。
	bool Poll(int owner, MsTextEvent& out);

	// WndProc から呼ぶ。戻り値 true = 文字入力として受け取った（呼び側は処理を終える）。
	bool OnChar(WPARAM wParam);
	bool OnKeyDown(WPARAM vk);

	// クリップボード（UTF-8）。持ち主の確認は呼ぶ側（窓口）で行う。
	int  GetClipboardUtf8(char* out, int outSize) const;
	void SetClipboardUtf8(const char* utf8) const;

	// キャレットの点滅の半周期(ms)。OSの設定。0=点滅しない設定。
	static int CaretBlinkMs();

private:
	void Reset();                 // 入力を終えて状態を空にする（IMEも無効に戻す）
	void EnableIme(bool on);
	void PlaceImeWindows();       // 変換窓・候補窓をキャレットに寄せる
	void CancelComposition();     // 変換途中の文字列を捨てる（終えた後に残らないように）
	const SurfaceManager* LedgerOf(int surfaceId) const;   // 欄のサーフェスがいる台帳（無ければ nullptr）

	HWND            m_hwnd = nullptr;
	SurfaceManager* m_surfaces = nullptr;
	SurfaceManager* m_desktop = nullptr;

	int  m_owner = MEMESTICKER_NO_FOCUS;
	int  m_surfaceId = 0;
	int  m_caretX = 0, m_caretY = 0, m_caretH = 0;
	bool m_imeOn = false;

	TextEventQueue m_queue;
	Utf16Combiner  m_utf16;
};
