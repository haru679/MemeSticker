#include "RenderManager.h"
#include "SurfaceManager.h"
#include "Renderer.h"
#include "PlacementResolve.h"
#include "AnimationPlayer.h"
#include "FontManager.h"
#include "FontLibrary.h"
#include <string>

// FillRect / DrawImage / DrawText に渡す文脈（impl の中身）。1サーフェスの描画中だけ有効。
struct DrawBridge {
	Renderer*    renderer;
	RECT         absRect;   // このサーフェスの絶対矩形（ローカルAnchor解決の基準）
	FontManager* font;      // 今の文字のフォント（無ければ DrawText は何もしない）
	FontManager* hostFont;  // 基盤の文字（番号 0。サーフェスごとにここから始まる）
	const FontLibrary* fonts;   // DLLが読んだフォント（無ければ基盤の文字だけ）
};

//------------------------------------------------------------
// DrawContext.FillRect の実体。プラグインからローカル座標で呼ばれる。
static void HostFillRect(void* impl, RECT localRect, float r, float g, float b, float a)
{
	DrawBridge* br = (DrawBridge*)impl;
	// ローカル → 絶対：サーフェスの原点を足す
	RECT abs = {
		br->absRect.left + localRect.left,
		br->absRect.top + localRect.top,
		br->absRect.left + localRect.right,
		br->absRect.top + localRect.bottom
	};
	br->renderer->DrawQuad(abs, r, g, b, a);
}

//------------------------------------------------------------
// DrawContext.DrawImage の実体。サーフェス内 Placement を、サーフェス矩形を
// 基準に解決して絶対矩形にし、画像を描く（座標変換はモニタ配置と同じ関数）。
static void HostDrawImage(void* impl, Placement local, int texIndex, int frame)
{
	DrawBridge* br = (DrawBridge*)impl;
	RECT abs = resolveToAbsolute(local, br->absRect);   // reference=サーフェス矩形
	br->renderer->DrawTexturedQuad(abs, texIndex, frame);
}

// DrawContext.DrawImageEx の実体。色と濃さを掛け、重ね方を選べる。
static void HostDrawImageEx(void* impl, Placement local, int texIndex, int frame,
	float r, float g, float b, float a, int blend)
{
	DrawBridge* br = (DrawBridge*)impl;
	RECT abs = resolveToAbsolute(local, br->absRect);
	const float tint[4] = { r, g, b, a };
	br->renderer->DrawTexturedQuad(abs, texIndex, frame, tint, blend == MS_BLEND_ADD);
}

// DrawContext.DrawImageRotated の実体。中心・大きさ・回転を小数で受け、サーフェスの原点を足して描く
static void HostDrawImageRotated(void* impl, float cx, float cy, float w, float h, float rotation,
	int texIndex, int frame, float r, float g, float b, float a, int blend)
{
	DrawBridge* br = (DrawBridge*)impl;
	const float tint[4] = { r, g, b, a };
	br->renderer->DrawTexturedQuadRotated((float)br->absRect.left + cx, (float)br->absRect.top + cy,
		w, h, rotation, texIndex, frame, tint, blend == MS_BLEND_ADD);
}

// DrawContext.TextHeight の実体。UIが文字を縦中央に置く時に使う。
static int HostTextHeight(void* impl)
{
	DrawBridge* br = (DrawBridge*)impl;
	return br->font ? br->font->LineHeight() : 0;
}

// DrawContext.TextWidth の実体。
static int HostTextWidth(void* impl, const char* utf8)
{
	DrawBridge* br = (DrawBridge*)impl;
	if (!br->font || !utf8) return 0;
	int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
	if (wlen <= 1) return 0;
	std::wstring w(wlen - 1, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8, -1, &w[0], wlen);
	return br->font->MeasureWidth(w.c_str());
}

// DrawContext.SetClip の実体。ローカル座標の範囲の外には描かない（nullptr で戻す）
static void HostSetClip(void* impl, const RECT* local)
{
	DrawBridge* br = (DrawBridge*)impl;
	if (!local) { br->renderer->SetDrawClip(nullptr); return; }
	const RECT abs = {
		br->absRect.left + local->left, br->absRect.top + local->top,
		br->absRect.left + local->right, br->absRect.top + local->bottom
	};
	br->renderer->SetDrawClip(&abs);
}

// DrawContext.SetFont の実体。以降の文字の描画・高さ・幅がこのフォントになる。
static void HostSetFont(void* impl, int fontId)
{
	DrawBridge* br = (DrawBridge*)impl;
	FontManager* f = br->fonts ? br->fonts->Get(fontId) : nullptr;
	br->font = f ? f : br->hostFont;
}

//------------------------------------------------------------
// 文字を描く本体。UTF-8文字列を1文字ずつグリフ化して並べて描く。
// x,y はサーフェス内ローカル座標。グリフは FontManager がテクスチャ化・キャッシュ。
// tint はグリフ（白）に掛ける色と濃さ。nullptr なら白。
static void DrawTextTinted(DrawBridge* br, const char* utf8, int x, int y, const float* tint)
{
	if (!br->font || !utf8) return;

	// UTF-8 → UTF-16（DirectWriteはwchar_t）
	int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
	if (wlen <= 1) return;
	std::wstring w(wlen - 1, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8, -1, &w[0], wlen);

	// 1文字ずつ、グリフのテクスチャを advance で横に並べて描く
	int penX = br->absRect.left + x;
	int penY = br->absRect.top + y;
	for (wchar_t ch : w) {
		const Glyph* g = br->font->GetGlyph(ch);
		if (!g) continue;
		if (g->texIndex > 0 && g->width > 0 && g->height > 0) {
			RECT dst = { penX, penY, penX + g->width, penY + g->height };
			br->renderer->DrawTexturedQuad(dst, g->texIndex, 0, tint);
		}
		penX += g->advance;   // 次の文字位置へ
	}
}

// DrawContext.DrawText の実体（白）
static void HostDrawText(void* impl, const char* utf8, int x, int y)
{
	DrawTextTinted((DrawBridge*)impl, utf8, x, y, nullptr);
}

// DrawContext.DrawTextColor の実体
static void HostDrawTextColor(void* impl, const char* utf8, int x, int y,
	float r, float g, float b, float a)
{
	const float tint[4] = { r, g, b, a };
	DrawTextTinted((DrawBridge*)impl, utf8, x, y, tint);
}

//------------------------------------------------------------
// 台帳の状態を読み取り、Renderer に描く。
// 少数サーフェス前提の全再描画。プラグインがあれば OnDraw に委譲し、
// なければ色版(DrawQuad)でデバッグ描画する。
void RenderManager::Draw(const SurfaceManager& surfaces, Renderer& renderer, FontManager* font, const FontLibrary* fonts) const
{
	const RECT& monitorRect = surfaces.MonitorRect();

	// 少数前提の全再描画。
	for (const Surface& s : surfaces.Surfaces()) {
		if (!s.visible) continue;
		if (!surfaces.ShouldDraw(s)) continue;   // ポーズ中はkeepDrawing以外描かない
		RECT abs = resolveToAbsolute(s.placement, monitorRect);

		if (s.textureIndex > 0) {
			// 画像サーフェス。clip再生なら範囲内、そうでなければ全コマで今のコマを計算
			int frame = 0;
			if (s.useClip) {
				frame = FrameOfClip(s.clip, s.elapsedMs, s.speed);
			}
			else if (s.frameCount > 1) {
				frame = FrameAt(s.elapsedMs, s.frameDelaysMs, s.speed, s.loop);
			}
			renderer.DrawTexturedQuad(abs, s.textureIndex, frame);
		}
		else if (s.onDrawHost) {
			// ホスト自身のサーフェス内描画（DLLのOnDrawと同じDrawContextを渡す）
			DrawBridge bridge{ &renderer, abs, font, font, fonts };
			DrawContext dc{};
			dc.size = sizeof(DrawContext);
			dc.impl = &bridge;
			dc.width = abs.right - abs.left;
			dc.height = abs.bottom - abs.top;
			dc.FillRect = HostFillRect;
			dc.DrawImage = HostDrawImage;
			dc.DrawText = HostDrawText;
			dc.TextHeight = HostTextHeight;
			dc.TextWidth = HostTextWidth;
			dc.DrawImageEx = HostDrawImageEx;
			dc.DrawTextColor = HostDrawTextColor;
			dc.SetFont = HostSetFont;
			dc.SetClip = HostSetClip;
			dc.DrawImageRotated = HostDrawImageRotated;
			s.onDrawHost(&dc);
			renderer.SetDrawClip(nullptr);   // 絞ったまま返されても、次のサーフェスに残さない
		}
		else if (s.plugin && s.plugin->OnDraw) {
			// プラグインに委譲。ローカル→絶対の橋渡しを impl に載せる
			DrawBridge bridge{ &renderer, abs, font, font, fonts };
			DrawContext dc{};
			dc.size = sizeof(DrawContext);
			dc.impl = &bridge;
			dc.width = abs.right - abs.left;
			dc.height = abs.bottom - abs.top;
			dc.FillRect = HostFillRect;
			dc.DrawImage = HostDrawImage;
			dc.DrawText = HostDrawText;
			dc.TextHeight = HostTextHeight;
			dc.TextWidth = HostTextWidth;
			dc.DrawImageEx = HostDrawImageEx;
			dc.DrawTextColor = HostDrawTextColor;
			dc.SetFont = HostSetFont;
			dc.SetClip = HostSetClip;
			dc.DrawImageRotated = HostDrawImageRotated;
			s.plugin->OnDraw(s.plugin->self, s.pluginSurfaceId, &dc);
			renderer.SetDrawClip(nullptr);
		}
		else {
			// 色版（デバッグ用）
			renderer.DrawQuad(abs, s.r, s.g, s.b, s.a);
		}
	}
}
