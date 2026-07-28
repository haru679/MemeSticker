#include "SurfaceManager.h"
#include "Renderer.h"
#include <algorithm>

//------------------------------------------------------------
int SurfaceManager::Create(const RECT& rect, float r, float g, float b, float a)
{
    Surface s;
    s.id   = m_nextId++;
    s.rect = rect;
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
        POINT pt = { x, y };
        if (PtInRect(&s.rect, pt)) {
            //--------------------------------------------------
            //  二次判定の差し込み位置（SDK設計 2.1 の接続点）
            //   int lx = x - s.rect.left;
            //   int ly = y - s.rect.top;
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
    m_surfaces.push_back(grabbed);
    m_dragIndex = (int)m_surfaces.size() - 1;

    m_dragGrab.x = x - grabbed.rect.left;
    m_dragGrab.y = y - grabbed.rect.top;
    return true;
}

//------------------------------------------------------------
void SurfaceManager::UpdateDrag(int x, int y)
{
    if (m_dragIndex < 0) return;
    Surface& s = m_surfaces[m_dragIndex];
    const LONG w = s.rect.right - s.rect.left;
    const LONG h = s.rect.bottom - s.rect.top;
    s.rect.left   = x - m_dragGrab.x;
    s.rect.top    = y - m_dragGrab.y;
    s.rect.right  = s.rect.left + w;
    s.rect.bottom = s.rect.top + h;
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
        renderer.DrawQuad(s.rect, s.r, s.g, s.b, s.a);
    }
}
