//============================================================
// TextInputCore — 文字入力のうち、OSに依存しない部分
//
//   ・UTF-16（WM_CHAR）→ コードポイント（サロゲートの結合）
//   ・仮想キー → 編集キー（MsEditKey）
//   ・届いた文字・キーを溜める固定長の待ち行列
//
//   IME の操作やクリップボードは TextInput（Windows側）の担当。
//   ここは純粋な計算だけなので、GPUもウィンドウも無しでテストできる。
//============================================================
#pragma once
#include <cstdint>
#include "Plugin.h"   // MsTextEvent / MsEditKey
#include "Utf8.h"     // コードポイント → UTF-8（DLLと共有）

// 文字として受け取るか。制御文字（Backspace・Enter・Ctrl+英字など）は
// WM_CHAR にも来るが、編集キーとして WM_KEYDOWN 側で拾うのでここでは捨てる
// （両方で拾うと二重に効く）。
inline bool TextIsPrintable(uint32_t cp)
{
	if (cp < 0x20 || cp == 0x7F) return false;
	if (cp >= 0x80 && cp < 0xA0) return false;   // C1 制御文字
	return true;
}

//------------------------------------------------------------
// UTF-16 を1単位ずつ受け取り、コードポイントにする。
//   WM_CHAR はサロゲートペアの前半と後半を別々に送ってくるので、
//   前半を控えて後半で結合する。
//------------------------------------------------------------
class Utf16Combiner
{
public:
	// 1文字できたら true を返して cp に入れる。
	bool Feed(uint32_t u, uint32_t& cp)
	{
		if (u >= 0xD800 && u <= 0xDBFF) {          // 前半：控えて待つ
			m_high = u;
			return false;
		}
		if (u >= 0xDC00 && u <= 0xDFFF) {          // 後半：前半があれば結合
			if (m_high == 0) return false;          // 前半の無い後半は捨てる
			cp = 0x10000 + ((m_high - 0xD800) << 10) + (u - 0xDC00);
			m_high = 0;
			return true;
		}
		m_high = 0;                                 // 後半が来なかった前半は捨てる
		cp = u;
		return true;
	}
	void Reset() { m_high = 0; }

private:
	uint32_t m_high = 0;
};

//------------------------------------------------------------
// 仮想キー → 編集キー。対象外は MS_KEY_NONE。
//   windows.h に依存させないため、仮想キーは数値で書く。
//   英字は Ctrl と組の時だけ編集キーになる（Ctrl無しは普通の文字として WM_CHAR で来る）。
//------------------------------------------------------------
inline int TextEditKeyFromVk(int vk, bool ctrl)
{
	switch (vk) {
	case 0x08: return MS_KEY_BACKSPACE;   // VK_BACK
	case 0x2E: return MS_KEY_DELETE;      // VK_DELETE
	case 0x25: return MS_KEY_LEFT;        // VK_LEFT
	case 0x27: return MS_KEY_RIGHT;       // VK_RIGHT
	case 0x24: return MS_KEY_HOME;        // VK_HOME
	case 0x23: return MS_KEY_END;         // VK_END
	case 0x0D: return MS_KEY_ENTER;       // VK_RETURN
	case 0x1B: return MS_KEY_ESCAPE;      // VK_ESCAPE
	default: break;
	}
	if (!ctrl) return MS_KEY_NONE;
	switch (vk) {
	case 'A': return MS_KEY_A;
	case 'C': return MS_KEY_C;
	case 'V': return MS_KEY_V;
	case 'X': return MS_KEY_X;
	case 'Y': return MS_KEY_Y;
	case 'Z': return MS_KEY_Z;
	default:  return MS_KEY_NONE;
	}
}

//------------------------------------------------------------
// 届いた文字・キーの待ち行列（固定長のリング）。
//   確保は構築時の1回だけ（フレーム内で new しない規約）。
//   溢れたら新しい方を捨てる（打った順が崩れるより、取りこぼす方がまし）。
//   1フレームで64件を超える入力は、人の打鍵では起きない。
//------------------------------------------------------------
class TextEventQueue
{
public:
	static const int kCapacity = 64;

	bool Push(const MsTextEvent& e)
	{
		if (m_count >= kCapacity) return false;
		m_buf[(m_head + m_count) % kCapacity] = e;
		++m_count;
		return true;
	}
	bool Pop(MsTextEvent& out)
	{
		if (m_count <= 0) return false;
		out = m_buf[m_head];
		m_head = (m_head + 1) % kCapacity;
		--m_count;
		return true;
	}
	void Clear() { m_head = 0; m_count = 0; }
	int  Count() const { return m_count; }

private:
	MsTextEvent m_buf[kCapacity] = {};
	int m_head = 0;
	int m_count = 0;
};
