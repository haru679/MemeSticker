//============================================================
// DeviceLook — 回収屋の機械の見た目（端末とウィジェットで共通）
//
//   暗い樹脂の本体・物理ボタン・落ち込んだ画面の縁・古いOSの立体の縁を描く道具。
//   端末（overlay\Terminal）とデスクトップのウィジェット（desktop\DesktopPanel）が
//   同じ機械の仲間に見えるように、色と描き方をここにまとめる。
//   上下の範囲（clipT〜clipB）の外は描かない。描画に切り抜きが無いので、
//   はみ出した所を上から塗って隠す時に使う。
//============================================================
#pragma once
#include "Plugin.h"
#include <algorithm>

namespace Look {
	// この範囲の文字を、端末のフォント（DDState の fontBody / fontHead）にする。抜ける時に基盤の文字へ戻す。
	// 端末の外に出る文字でも、端末の機能として見せる物（亀裂の小窓・入る時の端末の起動・戻る時の回収の報告）に使う。
	// 潜った先の世界（部屋の表示）や、お店など端末と関係ない物には使わない（区別がつくように）
	struct FontScope {
		const DrawContext* dc;
		FontScope(const DrawContext* d, int font) : dc(d) { if (dc->SetFont) dc->SetFont(dc->impl, font); }
		~FontScope() { if (dc->SetFont) dc->SetFont(dc->impl, 0); }
		FontScope(const FontScope&) = delete;
		FontScope& operator=(const FontScope&) = delete;
	};

	struct Rc {
		int l, t, r, b;
		bool In(int x, int y) const { return x >= l && x < r && y >= t && y < b; }
	};

	// 本体（樹脂）
	inline constexpr float kBody[3]   = { 0.15f, 0.16f, 0.19f };
	inline constexpr float kBodyHi[3] = { 0.30f, 0.32f, 0.36f };
	inline constexpr float kBodyLo[3] = { 0.06f, 0.06f, 0.08f };
	// 古いOSの灰色と立体の縁
	inline constexpr float kChrome[3] = { 0.75f, 0.76f, 0.78f };
	inline constexpr float kWhite[3]  = { 0.97f, 0.97f, 0.97f };
	inline constexpr float kShade[3]  = { 0.45f, 0.46f, 0.48f };
	inline constexpr float kBlack[3]  = { 0.05f, 0.05f, 0.06f };
	// 画面の中身
	inline constexpr float kPage[3]   = { 0.02f, 0.05f, 0.09f };
	inline constexpr float kInk[3]    = { 0.86f, 0.94f, 1.0f };
	inline constexpr float kAccent[3] = { 0.25f, 0.92f, 1.0f };
	inline constexpr float kDim[3]    = { 0.50f, 0.62f, 0.72f };
	inline constexpr float kRed[3]    = { 0.85f, 0.18f, 0.22f };
	inline constexpr float kLampOn[3]  = { 0.3f, 1.0f, 0.55f };
	inline constexpr float kLampOff[3] = { 0.12f, 0.25f, 0.16f };

	struct Pen {
		const DrawContext* dc;
		int mx = -1, my = -1;       // カーソル（サーフェスの中。外なら -1）
		int bodyFont = 0, headFont = 0;   // 本文・見出しの文字（HostApi.asset->LoadFont の番号。0 = 基盤の文字）
		int clipT = 0, clipB = 1 << 30;

		void Fill(Rc r, const float* c, float a = 1.0f) const {
			r.t = (std::max)(r.t, clipT);
			r.b = (std::min)(r.b, clipB);
			if (r.r <= r.l || r.b <= r.t) return;
			RECT rc = { r.l, r.t, r.r, r.b };
			dc->FillRect(dc->impl, rc, c[0], c[1], c[2], a);
		}
		// 文字のフォント（古い基盤では基盤の文字のまま）
		void UseBody() const { if (dc->SetFont) dc->SetFont(dc->impl, bodyFont); }
		void UseHead() const { if (dc->SetFont) dc->SetFont(dc->impl, headFont); }
		int TextH() const { return dc->TextHeight ? dc->TextHeight(dc->impl) : 20; }
		int TextW(const char* s) const { return dc->TextWidth ? dc->TextWidth(dc->impl, s) : 0; }
		int LineH() const { return TextH() + 5; }
		void Text(const char* s, int x, int y, const float* c, float a = 1.0f) const {
			if (y < clipT || y + TextH() > clipB) return;
			if (dc->DrawTextColor) dc->DrawTextColor(dc->impl, s, x, y, c[0], c[1], c[2], a);
			else dc->DrawText(dc->impl, s, x, y);
		}
		void TextCenter(const char* s, const Rc& r, const float* c, float a = 1.0f) const {
			Text(s, (r.l + r.r - TextW(s)) / 2, (r.t + r.b - TextH()) / 2, c, a);
		}
		void TextRight(const char* s, int right, int y, const float* c, float a = 1.0f) const {
			Text(s, right - TextW(s), y, c, a);
		}
		bool Hover(const Rc& r) const { return r.In(mx, my); }

		// 古いOSの立体の縁。raised=飛び出し（ボタン）／false=落ち込み（画面の縁・入力欄）
		void Bevel(const Rc& r, bool raised, const float* face) const {
			Fill(r, face);
			const float* a = raised ? kWhite : kShade;
			const float* b = raised ? kBlack : kWhite;
			Fill(Rc{ r.l, r.t, r.r, r.t + 1 }, a);
			Fill(Rc{ r.l, r.t, r.l + 1, r.b }, a);
			Fill(Rc{ r.l, r.b - 1, r.r, r.b }, b);
			Fill(Rc{ r.r - 1, r.t, r.r, r.b }, b);
			if (raised) {
				Fill(Rc{ r.l + 1, r.b - 2, r.r - 1, r.b - 1 }, kShade);
				Fill(Rc{ r.r - 2, r.t + 1, r.r - 1, r.b - 1 }, kShade);
			}
		}

		// 本体：角を落とした暗い樹脂。上と左に光、下と右に影、四隅にねじ
		void Body(const Rc& r, int corner = 6) const {
			const int c = corner;
			Fill(Rc{ r.l + c, r.t, r.r - c, r.b }, kBody);
			Fill(Rc{ r.l, r.t + c, r.r, r.b - c }, kBody);
			Fill(Rc{ r.l + 2, r.t + 2, r.r - 2, r.b - 2 }, kBody);
			Fill(Rc{ r.l + c, r.t, r.r - c, r.t + 2 }, kBodyHi);
			Fill(Rc{ r.l, r.t + c, r.l + 2, r.b - c }, kBodyHi);
			Fill(Rc{ r.l + c, r.b - 2, r.r - c, r.b }, kBodyLo);
			Fill(Rc{ r.r - 2, r.t + c, r.r, r.b - c }, kBodyLo);
			const int sx[2] = { r.l + 8, r.r - 13 }, sy[2] = { r.t + 6, r.b - 11 };
			for (int i = 0; i < 2; ++i) for (int j = 0; j < 2; ++j) {
				Fill(Rc{ sx[i], sy[j], sx[i] + 5, sy[j] + 5 }, kBodyLo);
				Fill(Rc{ sx[i] + 1, sy[j] + 2, sx[i] + 4, sy[j] + 3 }, kBodyHi, 0.7f);
			}
		}

		// 画面の縁：本体に彫った溝と、その中の落ち込んだ縁。face が画面の地。
		// osFrame=true は古いOSの白い縁（端末の画面）、false は暗い縁だけ（ウィジェットの小さな液晶）
		void ScreenWell(const Rc& r, const float* face, bool osFrame = true) const {
			Fill(Rc{ r.l - 6, r.t - 6, r.r + 6, r.b + 6 }, kBodyLo);
			if (osFrame) { Bevel(Rc{ r.l - 2, r.t - 2, r.r + 2, r.b + 2 }, false, face); return; }
			Fill(Rc{ r.l - 2, r.t - 2, r.r + 2, r.b + 2 }, kBlack);
			Fill(r, face);
			Fill(Rc{ r.l, r.t, r.r, r.t + 1 }, kShade, 0.35f);   // 液晶の上の縁にわずかな光
		}

		// 本体の物理ボタン。pressed=押し込まれている（今のタブなど）
		void Key(const Rc& r, const char* label, bool pressed, bool enabled, bool hot,
		         const float* textColor = kInk) const {
			if (pressed) {
				Fill(r, kBodyLo);
				Fill(Rc{ r.l + 1, r.t + 1, r.r, r.b }, kBody);
			}
			else {
				const float d = hot ? 0.08f : 0.04f;
				const float face[3] = { kBody[0] + d, kBody[1] + d, kBody[2] + d + 0.01f };
				Fill(r, face);
				Fill(Rc{ r.l, r.t, r.r, r.t + 1 }, kBodyHi);
				Fill(Rc{ r.l, r.b - 2, r.r, r.b }, kBodyLo);
			}
			const int o = pressed ? 1 : 0;
			UseBody();
			TextCenter(label, Rc{ r.l, r.t + o, r.r, r.b + o }, textColor, enabled ? 0.95f : 0.3f);
		}

		// 小さなランプ
		void Lamp(int x, int y, bool on, int size = 8) const {
			Fill(Rc{ x - 1, y - 1, x + size + 1, y + size + 1 }, kBodyLo);
			Fill(Rc{ x, y, x + size, y + size }, on ? kLampOn : kLampOff);
		}
	};
}
