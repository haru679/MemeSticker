#include "RenderManager.h"
#include "SurfaceManager.h"
#include "Renderer.h"
#include "PlacementResolve.h"
#include "AnimationPlayer.h"

// FillRect / DrawImage に渡す文脈（impl の中身）。1サーフェスの描画中だけ有効。
struct DrawBridge {
	Renderer* renderer;
	RECT      absRect;   // このサーフェスの絶対矩形（ローカルAnchor解決の基準）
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
			DrawBridge bridge{ &renderer, abs };
			DrawContext dc{};
			dc.impl = &bridge;
			dc.width = abs.right - abs.left;
			dc.height = abs.bottom - abs.top;
			dc.FillRect = HostFillRect;
			dc.DrawImage = HostDrawImage;
			s.onDrawHost(&dc);
		}
		else if (s.plugin && s.plugin->OnDraw) {
			// プラグインに委譲。ローカル→絶対の橋渡しを impl に載せる
			DrawBridge bridge{ &renderer, abs };
			DrawContext dc{};
			dc.impl = &bridge;
			dc.width = abs.right - abs.left;
			dc.height = abs.bottom - abs.top;
			dc.FillRect = HostFillRect;
			dc.DrawImage = HostDrawImage;
			s.plugin->OnDraw(s.plugin->self, s.pluginSurfaceId, &dc);
		}
		else {
			// 色版（デバッグ用）
			renderer.DrawQuad(abs, s.r, s.g, s.b, s.a);
		}
	}
}
