#include "RenderManager.h"
#include "SurfaceManager.h"
#include "Renderer.h"
#include "PlacementResolve.h"
#include "AnimationPlayer.h"

// FillRect に渡す文脈（impl の中身）。1サーフェスの描画中だけ有効。
// （SurfaceManager から移設。描画の実体はここに集約する）
struct DrawBridge {
	Renderer* renderer;
	RECT      absOrigin;   // このサーフェスの絶対原点（左上）
};

//------------------------------------------------------------
// DrawContext.FillRect の実体。プラグインからローカル座標で呼ばれる。
static void HostFillRect(void* impl, RECT localRect, float r, float g, float b, float a)
{
	DrawBridge* br = (DrawBridge*)impl;
	// ローカル → 絶対：サーフェスの原点を足す
	RECT abs = {
		br->absOrigin.left + localRect.left,
		br->absOrigin.top + localRect.top,
		br->absOrigin.left + localRect.right,
		br->absOrigin.top + localRect.bottom
	};
	br->renderer->DrawQuad(abs, r, g, b, a);
}

//------------------------------------------------------------
// 台帳の状態を読み取り、Renderer に描く。
// 少数サーフェス前提の全再描画。プラグインがあれば OnDraw に委譲し、
// なければ色版(DrawQuad)でデバッグ描画する。
void RenderManager::Draw(const SurfaceManager& surfaces, Renderer& renderer) const
{
	const RECT& monitorRect = surfaces.MonitorRect();

	// 少数前提の全再描画。
	for (const Surface& s : surfaces.Surfaces()) {
		if (!s.visible) continue;
		RECT abs = resolveToAbsolute(s.placement, monitorRect);

		if (s.textureIndex > 0) {
			// 画像サーフェス。アニメ(frameCount>1)なら今のコマを計算して描く
			int frame = 0;
			if (s.frameCount > 1) {
				frame = FrameAt(s.elapsedMs, s.frameDelaysMs, s.speed, s.loop);
			}
			renderer.DrawTexturedQuad(abs, s.textureIndex, frame);
		}
		else if (s.plugin && s.plugin->OnDraw) {
			// プラグインに委譲。ローカル→絶対の橋渡しを impl に載せる
			DrawBridge bridge{ &renderer, abs };
			DrawContext dc{};
			dc.impl = &bridge;
			dc.width = abs.right - abs.left;
			dc.height = abs.bottom - abs.top;
			dc.FillRect = HostFillRect;
			s.plugin->OnDraw(s.plugin->self, s.pluginSurfaceId, &dc);
		}
		else {
			// 色版（デバッグ用）
			renderer.DrawQuad(abs, s.r, s.g, s.b, s.a);
		}
	}
}
