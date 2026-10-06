#include "NotificationCenter.h"
#include "SurfaceManager.h"
#include "InputState.h"
#include "PlacementResolve.h"

namespace {
	const int  kMaxItems  = 3;        // 通常の通知
	const int  kSlots     = kMaxItems + 1;   // ＋モード通知の1段
	const int  kWidth     = 520;
	const int  kRowH      = 44;
	const int  kGap       = 6;
	const int  kPad       = 8;
	const int  kCloseW    = 28;
	const int  kButtonW   = 110;
	const long long kShowMs = 2500;   // 文だけの通知を出しておく時間
}

int NotificationCenter::Width()  { return kWidth; }
int NotificationCenter::Height() { return kRowH * kSlots + kGap * (kSlots - 1); }

void NotificationCenter::Create(SurfaceManager& systemLedger, InputState& input,
	const int& cursorX, const int& cursorY)
{
	m_ledger  = &systemLedger;
	m_input   = &input;
	m_cursorX = &cursorX;
	m_cursorY = &cursorY;

	// 置き場所は main が決め直す（既定は下の中央・タスクバーの少し上）
	m_surfaceId = m_ledger->CreateHostDraw(
		Placement{ Anchor::BottomCenter, 0, 60, Width(), Height() },
		[this](const DrawContext* dc) { Draw(dc); },
		[this](const HitTestContext* hc) { return HitTest(hc); });
	// 普段は掴めない（× を押したつもりで動かさないように）。移動モードの間だけ掴める
	m_ledger->SetDraggable(m_surfaceId, false);
}

bool NotificationCenter::FromBottom() const
{
	Placement pl{};
	if (!m_ledger || !m_ledger->GetPlacement(m_surfaceId, pl)) return true;
	return pl.anchor == Anchor::BottomLeft || pl.anchor == Anchor::BottomCenter
		|| pl.anchor == Anchor::BottomRight;
}

RECT NotificationCenter::SlotRect(int slot) const
{
	if (FromBottom()) {
		const LONG bottom = Height() - slot * (kRowH + kGap);
		return RECT{ 0, bottom - kRowH, kWidth, bottom };
	}
	const LONG top = slot * (kRowH + kGap);
	return RECT{ 0, top, kWidth, top + kRowH };
}

void NotificationCenter::LayoutItem(Item& it, const RECT& r)
{
	it.close.rect = RECT{ r.right - kPad - kCloseW, r.top + kPad, r.right - kPad, r.bottom - kPad };
	LONG x = it.close.rect.left - kPad;
	it.btns.resize(it.buttons.size());
	for (size_t b = it.buttons.size(); b-- > 0; ) {
		it.btns[b].rect = RECT{ x - kButtonW, r.top + kPad, x, r.bottom - kPad };
		x -= kButtonW + kPad;
	}
}

// 端から「モード通知 → 通常の通知（新しいものほど端の近く）」の順に並べる。
// モード通知が無い時は、通常の通知が端から詰める
void NotificationCenter::Layout()
{
	int slot = 0;
	if (m_hasMode) LayoutItem(m_mode, SlotRect(slot++));
	const int n = (int)m_items.size();
	for (int i = n - 1; i >= 0; --i) LayoutItem(m_items[(size_t)i], SlotRect(slot++));
}

void NotificationCenter::Push(Item item)
{
	// いっぱいなら古いものから押し出す。ボタン付き（答えを待っている）より先に、
	// 文だけのものを押し出す
	if ((int)m_items.size() >= kMaxItems) {
		size_t drop = 0;
		for (size_t i = 0; i < m_items.size(); ++i)
			if (m_items[i].buttons.empty()) { drop = i; break; }
		Finish(drop, -1);
	}
	m_items.push_back(std::move(item));
	Layout();
	m_ledger->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID);
	m_dirty = true;
}

void NotificationCenter::Show(const std::string& text)
{
	Item it;
	it.text = text;
	it.expireAt = m_nowMs + kShowMs;
	Push(std::move(it));
}

void NotificationCenter::Show(const std::string& text, const std::vector<std::string>& buttons, Result onResult)
{
	Item it;
	it.text = text;
	it.buttons = buttons;
	it.onResult = std::move(onResult);
	it.expireAt = buttons.empty() ? m_nowMs + kShowMs : -1;
	Push(std::move(it));
}

void NotificationCenter::ShowMode(const std::string& text)
{
	// 1段を上書きする（何度切り替えても積まない）
	m_mode = Item();
	m_mode.text = text;
	m_mode.expireAt = m_nowMs + kShowMs;
	m_hasMode = true;
	Layout();
	m_ledger->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID);
	m_dirty = true;
}

void NotificationCenter::FinishMode()
{
	if (!m_hasMode) return;
	m_hasMode = false;
	m_mode = Item();
	Layout();
	m_dirty = true;
}

void NotificationCenter::Finish(size_t index, int result)
{
	if (index >= m_items.size()) return;
	Result cb = m_items[index].onResult;   // 消してから呼ぶ（呼んだ先で通知を出しても壊れないように）
	m_items.erase(m_items.begin() + (std::ptrdiff_t)index);
	Layout();
	m_dirty = true;
	if (cb) cb(result);
}

long long NotificationCenter::NextExpireAt() const
{
	long long at = m_hasMode ? m_mode.expireAt : -1;
	for (const Item& it : m_items)
		if (it.expireAt >= 0 && (at < 0 || it.expireAt < at)) at = it.expireAt;
	return at;
}

void NotificationCenter::SetMoveMode(bool on)
{
	m_moveMode = on;
	m_ledger->SetDraggable(m_surfaceId, on);
	if (on) m_ledger->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID);
	m_dirty = true;
}

bool NotificationCenter::Update(long long nowMs)
{
	m_nowMs = nowMs;

	// 置き場所の基準が変わっていたら（ドラッグ・Reset）、積む向きを合わせて並べ直す
	{
		Placement pl{};
		if (m_ledger->GetPlacement(m_surfaceId, pl) && pl.anchor != m_layoutAnchor) {
			m_layoutAnchor = pl.anchor;
			Layout();
			m_dirty = true;
		}
	}

	// 時間が来た文だけの通知を消す
	if (m_hasMode && nowMs >= m_mode.expireAt) FinishMode();
	for (size_t i = 0; i < m_items.size(); ) {
		if (m_items[i].expireAt >= 0 && nowMs >= m_items[i].expireAt) Finish(i, -1);
		else ++i;
	}

	// × とボタン。最前面が自分の時だけ受ける（重なり順を尊重する）
	if ((!m_items.empty() || m_hasMode) && !m_moveMode) {
		Placement pl{};
		if (m_ledger->GetPlacement(m_surfaceId, pl)) {
			const RECT abs = resolveToAbsolute(pl, m_ledger->MonitorRect());
			const int mx = *m_cursorX - abs.left;
			const int my = *m_cursorY - abs.top;
			const bool mine = m_ledger->TopmostIdAt(*m_cursorX, *m_cursorY) == m_surfaceId;
			const bool down = mine && m_input->IsDown(VK_LBUTTON);
			const bool pressed = mine && m_input->IsPressed(VK_LBUTTON);
			const bool released = m_input->IsReleased(VK_LBUTTON);

			if (m_hasMode) {
				const bool hm = m_mode.close.hovered;
				if (m_mode.close.Update(mine ? mx : -10000, my, down, pressed, released)) { FinishMode(); return true; }
				if (m_mode.close.hovered != hm) m_dirty = true;
			}
			for (size_t i = 0; i < m_items.size(); ++i) {
				Item& it = m_items[i];
				const bool hc = it.close.hovered;
				if (it.close.Update(mine ? mx : -10000, my, down, pressed, released)) { Finish(i, -1); return true; }
				if (it.close.hovered != hc) m_dirty = true;
				for (size_t b = 0; b < it.btns.size(); ++b) {
					const bool hb = it.btns[b].hovered;
					if (it.btns[b].Update(mine ? mx : -10000, my, down, pressed, released)) { Finish(i, (int)b); return true; }
					if (it.btns[b].hovered != hb) m_dirty = true;
				}
			}
		}
	}

	if (m_dirty) { m_dirty = false; return true; }
	return false;
}

int NotificationCenter::HitTest(const HitTestContext* hc) const
{
	if (m_moveMode) return 1;   // 移動モードは枠全体で掴める
	// × とボタンの所だけ拾う。文の上は下のものへ素通し
	if (m_hasMode && UiHit(m_mode.close.rect, hc->lx, hc->ly)) return 1;
	for (const Item& it : m_items) {
		if (UiHit(it.close.rect, hc->lx, hc->ly)) return 1;
		for (const UiButton& b : it.btns) if (UiHit(b.rect, hc->lx, hc->ly)) return 1;
	}
	return 0;
}

void NotificationCenter::Draw(const DrawContext* dc)
{
	if (m_moveMode) {
		// 見本の枠：今の置き場所が分かるように、4段ぶんの範囲を薄く塗る
		const RECT all{ 0, 0, dc->width, dc->height };
		dc->FillRect(dc->impl, all, m_style.selected.r, m_style.selected.g, m_style.selected.b, 0.35f);
		UiDrawTextClipped(dc, SlotRect(0), "通知の位置（ドラッグで移動・設定画面で終了）", kPad * 2);
		return;
	}

	// 段の矩形は Layout が × の位置から決めているので、そこから枠を求める
	auto drawItem = [&](const Item& it, bool mode) {
		const RECT r{ 0, it.close.rect.top - kPad, kWidth, it.close.rect.bottom + kPad };
		UiDrawPanel(dc, r, m_style);
		if (mode)   // モード通知は帯の色で区別する
			dc->FillRect(dc->impl, RECT{ r.left, r.top, r.left + 6, r.bottom },
				m_style.selected.r, m_style.selected.g, m_style.selected.b, m_style.selected.a);

		// 文はボタンと × の手前まで。長ければ見切る
		LONG textRight = it.close.rect.left - kPad;
		if (!it.btns.empty()) textRight = it.btns.front().rect.left - kPad;
		UiDrawTextClipped(dc, RECT{ r.left, r.top, textRight, r.bottom }, it.text.c_str(), kPad * 2);

		for (size_t b = 0; b < it.btns.size(); ++b)
			UiDrawButton(dc, it.btns[b], it.buttons[b].c_str(), m_style);
		UiDrawButton(dc, it.close, "\xC3\x97", m_style);   // ×
	};

	if (m_hasMode) drawItem(m_mode, true);
	for (const Item& it : m_items) drawItem(it, false);
}
