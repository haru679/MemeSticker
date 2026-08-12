#include "SurfaceManager.h"
#include "Renderer.h"
#include "PlacementResolve.h"
#include <algorithm>

// FillRect に渡す文脈（impl の中身）。1サーフェスの描画中だけ有効。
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
int SurfaceManager::Create(const Placement& p, float r, float g, float b, float a)
{
	Surface s;
	s.id = m_nextId++;
	s.placement = p;
	s.r = r; s.g = g; s.b = b; s.a = a;
	m_surfaces.push_back(s);
	return s.id;
}

//------------------------------------------------------------
int SurfaceManager::CreateOwned(const Placement& p, const IPlugin* plugin,
	int pluginSurfaceId, const void* owner)
{
	Surface s;
	s.id = m_nextId++;
	s.placement = p;
	s.plugin = plugin;
	s.pluginSurfaceId = pluginSurfaceId;
	s.owner = owner;
	m_surfaces.push_back(s);
	return s.id;
}

//------------------------------------------------------------
void SurfaceManager::DestroyByOwner(const void* owner)
{
	if (IsDragging()) EndDrag();
	m_surfaces.erase(
		std::remove_if(m_surfaces.begin(), m_surfaces.end(),
			[owner](const Surface& s) { return s.owner == owner; }),
		m_surfaces.end());
}

//------------------------------------------------------------
void SurfaceManager::Destroy(int id)
{
	if (IsDragging()) EndDrag();   // 消える対象を掴んでいた場合の保険
	m_surfaces.erase(
		std::remove_if(m_surfaces.begin(), m_surfaces.end(),
			[id](const Surface& s) { return s.id == id; }),
		m_surfaces.end());
}

//------------------------------------------------------------
int SurfaceManager::FindTopmostAt(int x, int y) const
{
	// 手前から線形探索。サーフェスは少数想定のため十分（カーソル移動時のみ呼ばれる）。
	for (int i = (int)m_surfaces.size() - 1; i >= 0; --i) {
		const Surface& s = m_surfaces[i];
		if (!s.visible) continue;
		RECT abs = resolveToAbsolute(s.placement, m_monitorRect);
		POINT pt = { x, y };
		if (PtInRect(&abs, pt)) {
			// 二次判定：プラグインがあれば OnHitTest でピクセル単位の透明判定。
			// 透明(0)なら「このサーフェスではない」として、下のサーフェスを探し続ける。
			if (s.plugin && s.plugin->OnHitTest) {
				HitTestContext hc;
				hc.width = abs.right - abs.left;
				hc.height = abs.bottom - abs.top;
				hc.lx = x - abs.left;
				hc.ly = y - abs.top;
				if (!s.plugin->OnHitTest(s.plugin->self, s.pluginSurfaceId, &hc))
					continue;   // 透明部分 → 次（下）のサーフェスへ
			}
			return i;
		}
	}
	return -1;
}

//------------------------------------------------------------
bool SurfaceManager::HitTest(int x, int y) const
{
	return FindTopmostAt(x, y) >= 0;
}

//------------------------------------------------------------
bool SurfaceManager::BeginDrag(int x, int y)
{
	const int idx = FindTopmostAt(x, y);
	if (idx < 0) return false;

	// 掴んだサーフェスを最前面へ（末尾＝最後に描画＝一番手前）
	Surface grabbed = m_surfaces[idx];
	m_surfaces.erase(m_surfaces.begin() + idx);
	m_surfaces.push_back(grabbed);              // 掴んだものを最前面へ
	m_dragIndex = (int)m_surfaces.size() - 1;

	RECT abs = resolveToAbsolute(grabbed.placement, m_monitorRect);  // ← 掴み位置は絶対で計算
	m_dragGrab.x = x - abs.left;
	m_dragGrab.y = y - abs.top;
	return true;
}

//------------------------------------------------------------
void SurfaceManager::UpdateDrag(int x, int y)
{
	if (m_dragIndex < 0) return;
	Surface& s = m_surfaces[m_dragIndex];

	// 新しい絶対位置（左上＝カーソル−掴み、大きさは placement 由来）
	RECT newAbs;
	newAbs.left = x - m_dragGrab.x;
	newAbs.top = y - m_dragGrab.y;
	newAbs.right = newAbs.left + s.placement.w;
	newAbs.bottom = newAbs.top + s.placement.h;

	// 絶対 → placement へ戻す。アンカーは維持、offset だけ更新
	s.placement = placementFromAbsolute(newAbs, s.placement.anchor, m_monitorRect);
}

//------------------------------------------------------------
void SurfaceManager::EndDrag()
{
	m_dragIndex = -1;
}

//------------------------------------------------------------
void SurfaceManager::Draw(Renderer& renderer) const
{
	// 少数前提の全再描画。
	for (const Surface& s : m_surfaces) {
		if (!s.visible) continue;
		RECT abs = resolveToAbsolute(s.placement, m_monitorRect);

		if (s.plugin && s.plugin->OnDraw) {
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
