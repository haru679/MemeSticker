#include "NotificationCenter.h"
#include "SurfaceManager.h"
#include "InputState.h"
#include "PlacementResolve.h"

namespace {
	const int  kMaxItems  = 3;
	const int  kWidth     = 520;
	const int  kRowH      = 44;
	const int  kGap       = 6;
	const int  kPad       = 8;
	const int  kCloseW    = 28;
	const int  kButtonW   = 110;
	const long long kShowMs = 2500;   // 文だけの通知を出しておく時間
}

int NotificationCenter::Width()  { return kWidth; }
int NotificationCenter::Height() { return kRowH * kMaxItems + kGap * (kMaxItems - 1); }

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

RECT NotificationCenter::SlotRect(int slot) const
{
	const LONG bottom = Height() - slot * (kRowH + kGap);
	return RECT{ 0, bottom - kRowH, kWidth, bottom };
}

void NotificationCenter::Layout()
{
	const int n = (int)m_items.size();
	for (int i = 0; i < n; ++i) {
		Item& it = m_items[(size_t)i];
		const RECT r = SlotRect(n - 1 - i);   // 新しいものが下
		it.close.rect = RECT{ r.right - kPad - kCloseW, r.top + kPad, r.right - kPad, r.bottom - kPad };
		LONG x = it.close.rect.left - kPad;
		it.btns.resize(it.buttons.size());
		for (size_t b = it.buttons.size(); b-- > 0; ) {
			it.btns[b].rect = RECT{ x - kButtonW, r.top + kPad, x, r.bottom - kPad };
			x -= kButtonW + kPad;
		}
	}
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
	long long at = -1;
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

	// 時間が来た文だけの通知を消す
	for (size_t i = 0; i < m_items.size(); ) {
		if (m_items[i].expireAt >= 0 && nowMs >= m_items[i].expireAt) Finish(i, -1);
		else ++i;
	}

	// × とボタン。最前面が自分の時だけ受ける（重なり順を尊重する）
	if (!m_items.empty() && !m_moveMode) {
		Placement pl{};
		if (m_ledger->GetPlacement(m_surfaceId, pl)) {
			const RECT abs = resolveToAbsolute(pl, m_ledger->MonitorRect());
			const int mx = *m_cursorX - abs.left;
			const int my = *m_cursorY - abs.top;
			const bool mine = m_ledger->TopmostIdAt(*m_cursorX, *m_cursorY) == m_surfaceId;
			const bool down = mine && m_input->IsDown(VK_LBUTTON);
			const bool pressed = mine && m_input->IsPressed(VK_LBUTTON);
			const bool released = m_input->IsReleased(VK_LBUTTON);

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
	for (const Item& it : m_items) {
		if (UiHit(it.close.rect, hc->lx, hc->ly)) return 1;
		for (const UiButton& b : it.btns) if (UiHit(b.rect, hc->lx, hc->ly)) return 1;
	}
	return 0;
}

void NotificationCenter::Draw(const DrawContext* dc)
{
	if (m_moveMode) {
		// 見本の枠：今の置き場所が分かるように、3件ぶんの範囲を薄く塗る
		const RECT all{ 0, 0, dc->width, dc->height };
		dc->FillRect(dc->impl, all, m_style.selected.r, m_style.selected.g, m_style.selected.b, 0.35f);
		UiDrawTextClipped(dc, SlotRect(0), "通知の位置（ドラッグで移動）", kPad * 2);
		return;
	}

	const int n = (int)m_items.size();
	for (int i = 0; i < n; ++i) {
		const Item& it = m_items[(size_t)i];
		const RECT r = SlotRect(n - 1 - i);
		UiDrawPanel(dc, r, m_style);

		// 文はボタンと × の手前まで。長ければ見切る
		LONG textRight = it.close.rect.left - kPad;
		if (!it.btns.empty()) textRight = it.btns.front().rect.left - kPad;
		UiDrawTextClipped(dc, RECT{ r.left, r.top, textRight, r.bottom }, it.text.c_str(), kPad * 2);

		for (size_t b = 0; b < it.btns.size(); ++b)
			UiDrawButton(dc, it.btns[b], it.buttons[b].c_str(), m_style);
		UiDrawButton(dc, it.close, "\xC3\x97", m_style);   // ×
	}
}
