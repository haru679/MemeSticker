#include "SurfaceManager.h"
#include "Renderer.h"
#include <algorithm>

//------------------------------------------------------------
int SurfaceManager::Create(const Placement& p, float r, float g, float b, float a)
{
    Surface s;
    s.id   = m_nextId++;
    s.placement = p;
    s.r = r; s.g = g; s.b = b; s.a = a;
    m_surfaces.push_back(s);
    return s.id;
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
    // 描画順の逆＝手前から調べる
    for (int i = (int)m_surfaces.size() - 1; i >= 0; --i) {
        const Surface& s = m_surfaces[i];
        if (!s.visible) continue;
		RECT abs = resolveToAbsolute(s.placement, m_monitorRect);
        POINT pt = { x, y };
        if (PtInRect(&abs, pt)) {
            //--------------------------------------------------
            //  二次判定の差し込み位置（SDK設計 2.1 の接続点）
            //   int lx = x - ads.left;
            //   int ly = y - ads.top;
            //   if (!s.plugin->OnHitTest(s.pluginSurfaceId, lx, ly))
            //       continue;   // 矩形内でも絵が無ければ下を探し続ける
            //--------------------------------------------------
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
    for (const Surface& s : m_surfaces) {
        if (!s.visible) continue;
        //--------------------------------------------------
        //  将来はここが plugin->OnDraw(surfaceId, ctx) になる。
        //   ctxにはrect分のオフセット/シザーを仕込み、
        //   プラグインはローカル座標で描くだけにする。
        //--------------------------------------------------
        RECT abs = resolveToAbsolute(s.placement, m_monitorRect);
        renderer.DrawQuad(abs, s.r, s.g, s.b, s.a);
    }
}
