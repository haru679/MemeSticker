//============================================================
// PadCore — ゲームパッドの生の値を MsPadState にそろえる計算
//
//   XInput と DirectInput は、値の範囲・向き・十字キーの持ち方が違う。
//   DLL には同じ形で渡したいので、ここでそろえる。
//     ・スティック：-1〜1、右と下が正（画面と同じ向き）。真ん中の遊びを除いて、外側を伸ばす
//     ・十字キー：ボタンの4つのビット（DirectInput の POV は角度なので、ビットに直す）
//   OS の窓口を呼ばない計算だけなので、GoogleTestで単体検証できる。
//============================================================
#pragma once
#include <cmath>
#include "Plugin.h"

namespace PadCore {

	// 遊び（デッドゾーン）。XInput の推奨値（XINPUT_GAMEPAD_*_THUMB_DEADZONE / 32767）
	constexpr float kLeftDead = 7849.0f / 32767.0f;
	constexpr float kRightDead = 8689.0f / 32767.0f;
	constexpr float kTriggerDead = 30.0f / 255.0f;
	// DirectInput のパッドは安い物ほど真ん中がずれるので、少し広めにとる
	constexpr float kDirectDead = 0.25f;

	// スティックの遊びを円で除き、外側を 0〜1 に伸ばす。斜めも長さ1を超えない。
	// 四角（軸ごと）で除くと、斜めに倒した時に片方の軸だけ 0 になって角ばるため円で除く
	inline void Stick(float x, float y, float dead, float& outX, float& outY) {
		const float len = std::sqrt(x * x + y * y);
		if (len <= dead || len <= 0.0f) { outX = 0.0f; outY = 0.0f; return; }
		float scaled = (len - dead) / (1.0f - dead);
		if (scaled > 1.0f) scaled = 1.0f;
		outX = x / len * scaled;
		outY = y / len * scaled;
	}

	inline float Trigger(unsigned char v) {
		const float t = v / 255.0f;
		if (t <= kTriggerDead) return 0.0f;
		return (t - kTriggerDead) / (1.0f - kTriggerDead);
	}

	// XInput の軸（-32768〜32767）を -1〜1 に
	inline float XAxis(short v) { return v < 0 ? v / 32768.0f : v / 32767.0f; }

	// XInput のボタンのビット（Xinput.h の XINPUT_GAMEPAD_*。ヘッダに頼らずテストできるよう値で持つ）
	inline unsigned int XButtons(unsigned short w) {
		struct Map { unsigned short x; unsigned int ms; };
		static const Map kMap[] = {
			{ 0x0001, MS_PAD_UP }, { 0x0002, MS_PAD_DOWN }, { 0x0004, MS_PAD_LEFT }, { 0x0008, MS_PAD_RIGHT },
			{ 0x0010, MS_PAD_START }, { 0x0020, MS_PAD_BACK }, { 0x0040, MS_PAD_LSTICK }, { 0x0080, MS_PAD_RSTICK },
			{ 0x0100, MS_PAD_LB }, { 0x0200, MS_PAD_RB },
			{ 0x1000, MS_PAD_A }, { 0x2000, MS_PAD_B }, { 0x4000, MS_PAD_X }, { 0x8000, MS_PAD_Y },
		};
		unsigned int b = 0;
		for (const Map& m : kMap) if (w & m.x) b |= m.ms;
		return b;
	}

	// XInput の1台分（XINPUT_GAMEPAD の中身）を MsPadState に。XInput は上が正なので y を返す
	inline MsPadState FromXInput(unsigned short buttons, unsigned char lt, unsigned char rt,
		short lx, short ly, short rx, short ry) {
		MsPadState s{};
		s.size = sizeof(MsPadState);
		s.kind = MS_PAD_XINPUT;
		s.buttons = XButtons(buttons);
		Stick(XAxis(lx), -XAxis(ly), kLeftDead, s.lx, s.ly);
		Stick(XAxis(rx), -XAxis(ry), kRightDead, s.rx, s.ry);
		s.lt = Trigger(lt);
		s.rt = Trigger(rt);
		return s;
	}

	// DirectInput の十字キー（POV：0.01度単位で北から時計回り、離していると下位16bitが 0xFFFF）。
	// 斜め（45度ずつ）は2つのビットを立てる
	inline unsigned int PovButtons(unsigned long pov) {
		if ((pov & 0xFFFF) == 0xFFFF) return 0;
		const int oct = (int)(((pov % 36000) + 2250) / 4500) % 8;   // 0=上 1=右上 … 7=左上
		static const unsigned int kOct[8] = {
			MS_PAD_UP, MS_PAD_UP | MS_PAD_RIGHT, MS_PAD_RIGHT, MS_PAD_RIGHT | MS_PAD_DOWN,
			MS_PAD_DOWN, MS_PAD_DOWN | MS_PAD_LEFT, MS_PAD_LEFT, MS_PAD_LEFT | MS_PAD_UP,
		};
		return kOct[oct];
	}

	// DirectInput のボタンの番号 → MsPadButton（機種で並びが違うので、番号順に当てるだけ）
	inline unsigned int DirectButtons(const unsigned char* pressed, int count) {
		static const unsigned int kOrder[] = {
			MS_PAD_A, MS_PAD_B, MS_PAD_X, MS_PAD_Y, MS_PAD_LB, MS_PAD_RB,
			MS_PAD_BACK, MS_PAD_START, MS_PAD_LSTICK, MS_PAD_RSTICK,
		};
		const int n = count < 10 ? count : 10;
		unsigned int b = 0;
		for (int i = 0; i < n; ++i) if (pressed[i] & 0x80) b |= kOrder[i];
		return b;
	}

	// DirectInput の1台分。軸は -1000〜1000 に揃えてから渡す（DirectInput は下が正なのでそのまま）。
	// 右スティックは Z と Rz に付いている機種が多いので、それを使う
	inline MsPadState FromDirectInput(long x, long y, long z, long rz, unsigned long pov,
		const unsigned char* buttons, int buttonCount) {
		MsPadState s{};
		s.size = sizeof(MsPadState);
		s.kind = MS_PAD_DIRECTINPUT;
		s.buttons = PovButtons(pov) | DirectButtons(buttons, buttonCount);
		auto axis = [](long v) { float f = v / 1000.0f; return f < -1.0f ? -1.0f : (f > 1.0f ? 1.0f : f); };
		Stick(axis(x), axis(y), kDirectDead, s.lx, s.ly);
		Stick(axis(z), axis(rz), kDirectDead, s.rx, s.ry);
		return s;
	}

	// 何台かを1つに合わせる（GetPad の -1）。ボタンはどれかで押していれば押した扱い、
	// スティックとトリガーは一番倒れている物。kind は最初の1台
	inline MsPadState Merge(const MsPadState* pads, int count) {
		MsPadState m{};
		m.size = sizeof(MsPadState);
		for (int i = 0; i < count; ++i) {
			const MsPadState& p = pads[i];
			if (i == 0) m.kind = p.kind;
			m.buttons |= p.buttons;
			if (p.lx * p.lx + p.ly * p.ly > m.lx * m.lx + m.ly * m.ly) { m.lx = p.lx; m.ly = p.ly; }
			if (p.rx * p.rx + p.ry * p.ry > m.rx * m.rx + m.ry * m.ry) { m.rx = p.rx; m.ry = p.ry; }
			if (p.lt > m.lt) m.lt = p.lt;
			if (p.rt > m.rt) m.rt = p.rt;
		}
		return m;
	}
}
