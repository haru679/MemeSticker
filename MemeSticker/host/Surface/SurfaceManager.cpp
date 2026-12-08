#include "SurfaceManager.h"
#include "PlacementResolve.h"
#include <algorithm>
// ※Renderer への依存は撤去。描画(Draw)は RenderManager.cpp へ移設した。
//   台帳はもう GPU を知らない ＝ GPU無しで丸ごとテストできる。

//------------------------------------------------------------
int SurfaceManager::Create(const Placement& p, float r, float g, float b, float a)
{
	Surface s;
	s.id = NewId();
	s.layer = m_layer;
	s.placement = p;
	s.r = r; s.g = g; s.b = b; s.a = a;
	m_surfaces.push_back(s);
	++m_revision;
	return s.id;
}

//------------------------------------------------------------
int SurfaceManager::CreateImage(const Placement& p, int textureIndex,
                                int frameCount, const std::vector<int>& delays, bool loop)
{
	// 所有者なし＝基盤自身のサーフェス（DLLアンロードで消えない）
	Surface s;
	s.id = NewId();
	s.layer = m_layer;
	s.placement = p;
	s.textureIndex = textureIndex;   // 描画時にDrawTexturedQuadで使う
	s.frameCount = frameCount;
	s.frameDelaysMs = delays;
	s.loop = loop;
	m_surfaces.push_back(s);
	++m_revision;
	return s.id;
}

//------------------------------------------------------------
int SurfaceManager::CreateImageClip(const Placement& p, int textureIndex, int frameCount, const AnimationClip& clip)
{
	Surface s;
	s.id = NewId();
	s.layer = m_layer;
	s.placement = p;
	s.textureIndex = textureIndex;
	s.frameCount = frameCount;   // AdvanceAnimations が「アニメあり」と判定するため
	s.useClip = true;
	s.clip = clip;
	m_surfaces.push_back(s);
	++m_revision;
	return s.id;
}

//------------------------------------------------------------
int SurfaceManager::CreateHostDraw(const Placement& p, std::function<void(const DrawContext*)> onDraw,
	std::function<int(const HitTestContext*)> onHitTest)
{
	// ホストが中身を描くサーフェス（所有者は基盤自身）
	Surface s;
	s.id = NewId();
	s.layer = m_layer;
	s.placement = p;
	s.onDrawHost = std::move(onDraw);
	s.onHitTestHost = std::move(onHitTest);   // 省略時は矩形全体が不透明
	m_surfaces.push_back(s);
	++m_revision;
	return s.id;
}

//------------------------------------------------------------
bool SurfaceManager::AdvanceAnimations(double deltaMs)
{
	bool anyAnimating = false;
	for (Surface& s : m_surfaces) {
		if (s.frameCount > 1) {           // アニメサーフェスだけ進める
			s.elapsedMs += deltaMs;
			anyAnimating = true;
		}
	}
	return anyAnimating;   // 1つでもアニメがあれば再描画を回し続ける
}

bool SurfaceManager::HasAnimation() const
{
	for (const Surface& s : m_surfaces) {
		if (s.frameCount > 1) return true;
	}
	return false;
}

//------------------------------------------------------------
int SurfaceManager::CreateOwned(const Placement& p, const IPlugin* plugin,
	int pluginSurfaceId, const void* owner, int pluginId)
{
	Surface s;
	s.id = NewId();
	s.layer = m_layer;
	s.placement = p;
	s.plugin = plugin;
	s.pluginSurfaceId = pluginSurfaceId;
	s.owner = owner;
	s.pluginId = pluginId;   // フォーカス識別用（このサーフェスの持ち主）
	m_surfaces.push_back(s);
	++m_revision;
	return s.id;
}

//------------------------------------------------------------
void SurfaceManager::DestroyByOwner(const void* owner)
{
	if (IsDragging()) EndDrag();
	const size_t before = m_surfaces.size();
	m_surfaces.erase(
		std::remove_if(m_surfaces.begin(), m_surfaces.end(),
			[owner](const Surface& s) { return s.owner == owner; }),
		m_surfaces.end());
	if (m_surfaces.size() != before) ++m_revision;
}

//------------------------------------------------------------
// プラグイン単位の表示切替。中身は動いたまま、描画と当たり判定から外れる。
void SurfaceManager::SetVisibleByOwner(const void* owner, bool visible)
{
	for (Surface& s : m_surfaces)
		if (s.owner == owner && s.visible != visible) { s.visible = visible; ++m_revision; }
}

void SurfaceManager::Destroy(int id)
{
	if (IsDragging()) EndDrag();   // 消える対象を掴んでいた場合の保険
	const size_t before = m_surfaces.size();
	m_surfaces.erase(
		std::remove_if(m_surfaces.begin(), m_surfaces.end(),
			[id](const Surface& s) { return s.id == id; }),
		m_surfaces.end());
	if (m_surfaces.size() != before) ++m_revision;
}

void SurfaceManager::SetPlacement(int id, Placement placement)
{
	for (Surface& s : m_surfaces) {
		if (s.id != id) continue;
		const Placement& p = s.placement;
		// 同じ値を毎フレーム渡すDLLもあるので、変わった時だけ数える
		if (p.anchor != placement.anchor || p.offX != placement.offX || p.offY != placement.offY
			|| p.w != placement.w || p.h != placement.h) {
			s.placement = placement;
			++m_revision;
		}
		return;
	}
}

bool SurfaceManager::GetPlacement(int id, Placement& out) const
{
	for (const Surface& s : m_surfaces) {
		if (s.id == id) { out = s.placement; return true; }
	}
	return false;   // 無効ID：out は触らない（呼び側の初期値が残る）
}

void SurfaceManager::SetDraggable(int id, bool draggable)
{
	for (Surface& s : m_surfaces) {
		if (s.id == id) { s.draggable = draggable; return; }
	}
}

//------------------------------------------------------------
bool SurfaceManager::BringToFront(int id, int requiredPluginId)
{
	int i = -1;
	for (size_t k = 0; k < m_surfaces.size(); ++k)
		if (m_surfaces[k].id == id) { i = (int)k; break; }
	if (i < 0) return false;
	if (m_surfaces[i].pluginId != requiredPluginId) return false;   // 他人の物は動かさない
	if (i == (int)m_surfaces.size() - 1) return true;               // 既に手前

	Surface s = m_surfaces[i];
	m_surfaces.erase(m_surfaces.begin() + i);
	m_surfaces.push_back(s);                    // 末尾＝最後に描画＝一番手前
	++m_revision;

	// ドラッグ中の添字は並びで動くので追従させる（掴んでいる物が入れ替わらないように）
	if (m_dragIndex == i)      m_dragIndex = (int)m_surfaces.size() - 1;
	else if (m_dragIndex > i)  --m_dragIndex;
	return true;
}

//------------------------------------------------------------
bool SurfaceManager::BringPluginToFront(int pluginId)
{
	// 掴んでいる物は、並べ直した後も同じ物を掴んでいるようにする（添字は並びで動くため、IDで覚える）
	const int dragId = (m_dragIndex >= 0) ? m_surfaces[m_dragIndex].id : 0;

	// 他の物を前に、このプラグインの物を後ろ（＝手前）へ。それぞれの中の順番は変えない
	auto mid = std::stable_partition(m_surfaces.begin(), m_surfaces.end(),
		[pluginId](const Surface& s) { return s.pluginId != pluginId; });
	if (mid == m_surfaces.end()) return false;   // このプラグインの物が無い
	++m_revision;

	if (dragId) {
		for (size_t k = 0; k < m_surfaces.size(); ++k)
			if (m_surfaces[k].id == dragId) { m_dragIndex = (int)k; break; }
	}
	return true;
}

//------------------------------------------------------------
int SurfaceManager::FindTopmostAt(int x, int y) const
{
	// 上の台帳が拾う場所は、この台帳では「何も無い」
	if (CoveredAbove(x, y)) return -1;

	// 手前から線形探索。サーフェスは少数想定のため十分（カーソル移動時のみ呼ばれる）。
	for (int i = (int)m_surfaces.size() - 1; i >= 0; --i) {
		const Surface& s = m_surfaces[i];
		if (!s.visible) continue;
		RECT abs = resolveToAbsolute(s.placement, m_monitorRect);
		POINT pt = { x, y };
		if (PtInRect(&abs, pt)) {
			// 二次判定：ピクセル単位の透明判定。DLLでもホストでも同じ経路を通す。
			// 透明(0)なら「このサーフェスではない」として、下のサーフェスを探し続ける。
			HitTestContext hc;
			hc.width = abs.right - abs.left;
			hc.height = abs.bottom - abs.top;
			hc.lx = x - abs.left;
			hc.ly = y - abs.top;

			if (s.plugin && s.plugin->OnHitTest) {
				if (!s.plugin->OnHitTest(s.plugin->self, s.pluginSurfaceId, &hc))
					continue;   // 透明部分 → 次（下）のサーフェスへ
			}
			else if (s.onHitTestHost) {          // ホスト版（ランチャーUI等）
				if (!s.onHitTestHost(&hc)) continue;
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

// その座標でクリックを拾う最前面サーフェスのID（無ければ0）。
// 重なり順を無視して操作されないよう、UI側の判定に使う。
int SurfaceManager::TopmostIdAt(int x, int y) const
{
	const int idx = FindTopmostAt(x, y);
	return idx >= 0 ? m_surfaces[idx].id : 0;
}

// フォーカス更新：クリック位置に矩形が重なる最前面サーフェスの持ち主を記録する。
// ここでは OnHitTest（ピクセル透明判定）を使わず矩形だけで見る。理由は、
// クリック透過のゲーム画面でも「その領域を触ったらキー入力の宛先にしたい」ため
// （見た目の透明とキーフォーカスは別。普通のウィンドウの「触ったらアクティブ」に相当）。
void SurfaceManager::UpdateFocus(int x, int y)
{
	// クリック判定と同じ経路で「実際にクリックを拾うサーフェス」を探す。
	// 矩形だけでなく OnHitTest（透明部分の素通し）も見るので、全画面透過の
	// クリック無視部分ではフォーカスを取らず、下のサーフェス／無しに正しく落ちる。
	// 上の台帳（基盤専用）を触ったら、キー入力の宛先は基盤
	if (CoveredAbove(x, y)) { m_focusedPluginId = MEMESTICKER_HOST_PLUGINID; return; }
	int idx = FindTopmostAt(x, y);
	if (idx >= 0) {
		m_focusedPluginId = m_surfaces[idx].pluginId;   // 拾ったサーフェスの持ち主
	} else {
		m_focusedPluginId = MEMESTICKER_NO_FOCUS;       // どこも拾わない＝抜ける
	}
}

int SurfaceManager::TopmostPluginIdAt(int x, int y) const
{
	if (CoveredAbove(x, y)) return MEMESTICKER_HOST_PLUGINID;   // 上の台帳は基盤専用
	const int idx = FindTopmostAt(x, y);
	return idx >= 0 ? m_surfaces[idx].pluginId : MEMESTICKER_NO_FOCUS;
}

int SurfaceManager::PluginIdOf(int id) const
{
	for (const Surface& s : m_surfaces)
		if (s.id == id) return s.pluginId;
	return MEMESTICKER_NO_FOCUS;
}

bool SurfaceManager::Contains(int id) const
{
	for (const Surface& s : m_surfaces)
		if (s.id == id) return true;
	return false;
}

//------------------------------------------------------------
// 台帳の間の移動。取り出して、別の台帳の一番手前に置く（IDも中身もそのまま）。
bool SurfaceManager::Detach(int id, Surface& out)
{
	for (size_t k = 0; k < m_surfaces.size(); ++k) {
		if (m_surfaces[k].id != id) continue;
		const int i = (int)k;
		if (m_dragIndex == i)     EndDrag();        // 掴んでいた物は離す
		else if (m_dragIndex > i) --m_dragIndex;    // 奥の物が抜けると添字が1つ詰まる
		out = std::move(m_surfaces[k]);
		m_surfaces.erase(m_surfaces.begin() + k);
		++m_revision;
		return true;
	}
	return false;
}

bool SurfaceManager::Attach(const Surface& s)
{
	if (s.id <= 0 || Contains(s.id)) return false;
	m_surfaces.push_back(s);              // 末尾＝一番手前（移した物が見えるように）
	m_surfaces.back().layer = m_layer;
	++m_revision;
	return true;
}

bool SurfaceManager::Transfer(SurfaceManager& from, SurfaceManager& to, int id)
{
	if (&from == &to || !from.Contains(id) || to.Contains(id)) return false;
	Surface s;
	if (!from.Detach(id, s)) return false;
	return to.Attach(s);
}

bool SurfaceManager::HasOwner(const void* owner) const
{
	for (const Surface& s : m_surfaces)
		if (s.owner == owner) return true;
	return false;
}

//------------------------------------------------------------
bool SurfaceManager::BeginDrag(int x, int y)
{
	const int idx = FindTopmostAt(x, y);
	if (idx < 0) return false;

	// 基盤のマウスで動かせないサーフェス（全面透過ゲーム等）はドラッグ対象外。
	// クリック判定(FindTopmostAt)には当たっても、位置は基盤に触らせない。
	if (!m_surfaces[idx].draggable) return false;

	// 掴んだサーフェスを最前面へ。ホットキーで前に出すのと同じ処理を通す。
	BringToFront(m_surfaces[idx].id, m_surfaces[idx].pluginId);
	m_dragIndex = (int)m_surfaces.size() - 1;

	const Surface& grabbed = m_surfaces[m_dragIndex];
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
	++m_revision;
}

//------------------------------------------------------------
void SurfaceManager::EndDrag()
{
	m_dragIndex = -1;
}
// ※Draw は RenderManager.cpp へ移設した。
