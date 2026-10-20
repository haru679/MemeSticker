#include "Terminal.h"
#include "../DeviceLook.h"
#include "../desktop/CrackView.h"
#include "../desktop/DesktopPanel.h"
#include "../dive/DiveView.h"
#include "../logic/dive/Loot.h"
#include <cstdio>
#include <algorithm>

//============================================================
// 見た目：縦長の携帯端末（回収屋の持ち歩く機械）の画面に、古いOSの窓が映っている。
//   本体   … 角を落とした暗い樹脂（DeviceLook）。上の縁にランプと刻印・電源（×）、
//            下に4つの物理ボタン（タブ）、一番下に刻印・スピーカーの穴。
//   画面   … 落ち込んだ縁の中に、古いOSの窓（題名の帯・中身・状態の帯）。ボタンは立体の灰色。
//   中身   … 暗い紺に、シアンと白の文字。はみ出す分はスクロール（つまみ・▲▼・ホイール）。
//   大きさの要る画面（露店など）は、ここには詰めず、端末から別の窓として出す（設計メモ 1章）。
// 描く順番：本体と窓を描く → 中身をスクロールした位置に描く → 中身の外へはみ出した所を、
//   上と下の帯を描き直して隠す（描画に切り抜きが無いので、上から塗って隠す）。
//============================================================
namespace {
	using Tab = DDState::TermTab;
	using namespace Look;

	constexpr int kW = 340, kH = 560;
	constexpr int kHeadB = 40;                     // 上の縁（掴んで動かせる所）
	constexpr int kKeysT = 480, kKeysB = 520;      // 物理ボタン（タブ）
	constexpr int kFootT = kKeysB + 2;             // 一番下の縁（ここも掴んで動かせる）
	// 画面（落ち込んだ縁の内側）と、古いOSの窓の各部
	constexpr int kScrL = 18, kScrR = kW - 18, kScrT = 46, kScrB = kKeysT - 16;
	constexpr int kTitleB = kScrT + 24;            // 題名の帯の下
	constexpr int kStatusT = kScrB - 28;           // 状態の帯の上
	constexpr int kBarW = 18;                      // スクロールの帯の幅
	constexpr int kVpL = kScrL + 8, kVpR = kScrR - kBarW - 6;
	constexpr int kVpT = kTitleB + 6, kVpB = kStatusT - 6;   // 中身が見える所
	constexpr int kScrollStep = 40;
	constexpr int kMoreH = 22;                     // 「▼ 続きがあります」の帯の高さ

	enum class Act { None, Close, Tab, Enter, Cancel, Prep, Reserve, Delete, ToggleWidget, ToggleCracks,
	                 ScrollUp, ScrollDown, PageUp, PageDown, Thumb };
	struct Hot { Rc rc; Act act; int arg; };
	std::vector<Hot>& Hots() { static std::vector<Hot> h; return h; }

	std::string FormatHms(int64_t ms) {
		if (ms < 0) ms = 0;
		const long long sec = ms / 1000;
		char buf[48];
		snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld", sec / 3600, (sec / 60) % 60, sec % 60);
		return buf;
	}
	std::string Stars(int n) {
		std::string s;
		for (int i = 0; i < 5; ++i) s += (i < n) ? "★" : "☆";
		return s;
	}
	const char* TabName(Tab t) {
		switch (t) {
		case Tab::Prep: return "準備";
		case Tab::Cracks: return "亀裂";
		case Tab::Stash: return "倉庫";
		default: return "設定";
		}
	}

	//--- 描く道具（Look::Pen に、押せる所の登録を足した物）------------------
	struct Painter : Pen {
		DDState* st = nullptr;
		int hotB = kH;              // ここより下にかかるボタンは押せない（「続きがあります」の帯の下）
		bool addHots = true;

		void AddHot(const Rc& r, Act act, int arg) const {
			if (addHots) Hots().push_back(Hot{ r, act, arg });
		}
		// 中身の中のボタン（灰色の立体。押せる所として登録する）。face で色を変えられる
		void Button(const Rc& r, const char* label, Act act, int arg = 0, const float* face = nullptr,
		            bool enabled = true) const {
			const bool hot = enabled && Hover(r);
			const float* f = face ? face : kChrome;
			const float lit[3] = { (std::min)(1.0f, f[0] + 0.08f), (std::min)(1.0f, f[1] + 0.08f), (std::min)(1.0f, f[2] + 0.08f) };
			Bevel(r, true, hot ? lit : f);
			TextCenter(label, r, face ? kWhite : kBlack, enabled ? 1.0f : 0.35f);
			if (enabled && r.t >= clipT && r.b <= (std::min)(clipB, hotB)) AddHot(r, act, arg);
		}
		void Divider(int y) const {
			Fill(Rc{ kVpL, y, kVpR, y + 1 }, kShade, 0.6f);
			Fill(Rc{ kVpL, y + 1, kVpR, y + 2 }, kBlack, 0.6f);
		}
	};

	//--- 本体と窓（中身以外） --------------------------------------------
	void DrawChrome(Painter& p, bool firstPass) {
		DDState* st = p.st;
		p.Body(Rc{ 0, 0, kW, kH });
		// 横の握る所の溝
		for (int i = 0; i < 3; ++i) {
			p.Fill(Rc{ 5, 110 + i * 8, 8, 114 + i * 8 }, kBodyLo);
			p.Fill(Rc{ kW - 8, 110 + i * 8, kW - 5, 114 + i * 8 }, kBodyLo);
		}

		// 上の縁：ランプ・刻印・電源（×）
		{
			const bool any = CrackSystem::ActiveCount(st->game.cracks) > 0;
			const bool blink = (st->game.playMs / 600) % 2 == 0;
			p.Lamp(20, 16, any && blink);
			p.Text("DATA DIVER", (kW - p.TextW("DATA DIVER")) / 2, 8, kBodyHi);
			const Rc pw{ kW - 42, 8, kW - 16, 32 };
			const bool hot = p.Hover(pw);
			const float face[3] = { hot ? 0.32f : 0.24f, hot ? 0.18f : 0.13f, hot ? 0.2f : 0.15f };
			p.Bevel(pw, true, face);
			p.TextCenter("×", pw, kWhite, 0.9f);
			if (firstPass) p.AddHot(pw, Act::Close, 0);
		}

		// 画面の縁（落ち込み）と、古いOSの窓
		p.ScreenWell(Rc{ kScrL, kScrT, kScrR, kScrB }, kChrome);
		// 題名の帯（紺から青緑へ）
		for (int i = 0; i < 12; ++i) {
			const float u = i / 11.0f;
			const float c[3] = { 0.0f, 0.12f + 0.3f * u, 0.38f + 0.2f * u };
			const int l = kScrL + (kScrR - kScrL) * i / 12, r = kScrL + (kScrR - kScrL) * (i + 1) / 12;
			p.Fill(Rc{ l, kScrT, r, kTitleB - 2 }, c);
		}
		char title[64];
		snprintf(title, sizeof(title), "回収端末 - %s", TabName(st->termTab));
		p.Text(title, kScrL + 6, kScrT, kWhite);
		// 中身の地
		p.Fill(Rc{ kScrL, kTitleB - 2, kScrR, kStatusT }, kChrome);
		p.Bevel(Rc{ kScrL + 2, kTitleB, kScrR - 2, kStatusT - 2 }, false, kPage);
		// 状態の帯
		p.Fill(Rc{ kScrL, kStatusT, kScrR, kScrB }, kChrome);
		{
			const Rc f{ kScrL + 4, kStatusT + 2, kScrR - 4, kScrB - 2 };
			p.Bevel(f, false, kChrome);
			char line[96];
			snprintf(line, sizeof(line), "所持金 %d　起動 %s", st->game.money, FormatHms(st->game.playMs).c_str());
			p.Text(line, f.l + 6, f.t, kBlack);
		}

		// 物理ボタン（タブ）。今のタブは押し込まれていて、上に小さなランプ
		{
			const Tab tabs[] = { Tab::Prep, Tab::Cracks, Tab::Stash, Tab::Settings };
			const int n = 4, gap = 6, w = (kW - 28 - gap * (n - 1)) / n;
			for (int i = 0; i < n; ++i) {
				const Rc r{ 14 + i * (w + gap), kKeysT, 14 + i * (w + gap) + w, kKeysB };
				const bool enabled = !(tabs[i] == Tab::Prep && st->prepCrackId == 0);
				const bool sel = st->termTab == tabs[i];
				p.Key(r, TabName(tabs[i]), sel, enabled, enabled && p.Hover(r), sel ? kAccent : kInk);
				p.Fill(Rc{ (r.l + r.r) / 2 - 8, r.t - 6, (r.l + r.r) / 2 + 8, r.t - 3 }, sel ? kAccent : kBodyLo, sel ? 0.9f : 1.0f);
				if (firstPass && enabled && !sel) p.AddHot(r, Act::Tab, (int)tabs[i]);
			}
		}

		// 一番下の縁：刻印とスピーカーの穴
		p.Text("DD-01", 22, kH - 32, kBodyHi, 0.9f);
		for (int i = 0; i < 4; ++i) p.Fill(Rc{ kW - 86, kH - 31 + i * 6, kW - 24, kH - 28 + i * 6 }, kBodyLo);
	}

	//--- 中身（y0 から下へ描き、使った高さを返す） --------------------------
	bool DeleteArmed(const DDState* st, uint32_t id) {
		return st->termDeleteArmId == id && st->termDeleteArmUntilMs >= 0 && st->game.playMs < st->termDeleteArmUntilMs;
	}

	int DrawPrep(Painter& p, int y0) {
		DDState* st = p.st;
		const int lh = p.LineH();
		int y = y0;
		const Crack* c = CrackSystem::Find(st->game.cracks, st->prepCrackId);
		if (!c) {
			p.Text("入る亀裂が選ばれていません。", kVpL, y, kDim); y += lh;
			p.Text("亀裂の小窓の「準備して入る」か、", kVpL, y, kDim); y += lh;
			p.Text("「亀裂」の「準備」から。", kVpL, y, kDim); y += lh;
			return y - y0;
		}
		float ca[3], cb[3];
		CrackView::LookColors(st, *c, ca, cb);
		const int tier = CrackView::TierOf(st, *c);
		const int lootTier = Loot::TierOf(c->depth, st->crackRules.depthMin, st->crackRules.depthMax);
		char line[128];

		// 亀裂の札
		const Rc card{ kVpL, y, kVpR, y + 3 * lh + 8 };
		p.Fill(card, kBlack, 0.6f);
		p.Fill(Rc{ card.l, card.t, card.l + 3, card.b }, ca);
		p.Fill(Rc{ card.r - 3, card.t, card.r, card.b }, cb);
		snprintf(line, sizeof(line), "亀裂 #%04u%s", (unsigned)(c->id % 10000u),
			CrackSystem::IsReserved(st->game.cracks, c->id) ? "（取り置き）" : "");
		p.Text(line, card.l + 10, card.t + 4, ca);
		snprintf(line, sizeof(line), "深さ %d 層　%s", c->depth, Stars(tier + 1).c_str());
		p.Text(line, card.l + 10, card.t + 4 + lh, kInk);
		snprintf(line, sizeof(line), "素材 約%d個（★%dまで）", 4 + lootTier, Loot::MaxRarity(lootTier));
		p.Text(line, card.l + 10, card.t + 4 + 2 * lh, kInk, 0.85f);
		y = card.b + 10;

		p.Text("鞄　　空", kVpL, y, kInk); y += lh;
		p.Text("　拾った物は戻ると倉庫へ", kVpL, y, kDim, 0.85f); y += lh;
		p.Text("装備　まだありません", kVpL, y, kDim); y += lh + 4;
		p.Divider(y); y += 8;
		p.Text("・潜る間は端末を閉じる", kVpL, y, kDim, 0.85f); y += lh;
		p.Text("・他の窓へ移っても続く", kVpL, y, kDim, 0.85f); y += lh;
		p.Text("・止める時は Esc", kVpL, y, kDim, 0.85f); y += lh + 8;

		const float go[3] = { 0.0f, 0.42f, 0.5f };
		p.Button(Rc{ kVpL, y, kVpR - 90, y + 34 }, "潜る", Act::Enter, 0, go);
		p.Button(Rc{ kVpR - 84, y, kVpR, y + 34 }, "やめる", Act::Cancel);
		y += 34 + 6;
		return y - y0;
	}

	int DrawCracks(Painter& p, int y0) {
		DDState* st = p.st;
		const int lh = p.LineH();
		const CrackState& cs = st->game.cracks;
		int y = y0;
		char line[128];
		if (!st->notice.empty()) { p.Text(st->notice.c_str(), kVpL, y, kAccent); y += lh; }

		const int active = CrackSystem::ActiveCount(cs);
		snprintf(line, sizeof(line), "デスクトップ　%d / %d", active, (int)cs.slots.size());
		p.Text(line, kVpL, y, kInk); y += lh;
		snprintf(line, sizeof(line), "次の亀裂まで %s", FormatHms(cs.nextSpawnMs - st->game.playMs).c_str());
		p.Text(line, kVpL, y, kDim, 0.9f); y += lh;
		if (active >= (int)cs.slots.size() && !cs.slots.empty()) {
			p.Text("満杯：次は一番古い物と交代", kVpL, y, kDim, 0.9f); y += lh;
		}
		y += 4;

		// 1つの亀裂：上の行に番号・深さ・★、下の行にボタン
		auto row = [&](const Crack& c, bool reserved) {
			float ca[3], cb[3];
			CrackView::LookColors(st, c, ca, cb);
			const int h = 2 * lh + 14;
			const Rc r{ kVpL, y, kVpR, y + h };
			p.Fill(r, kBlack, 0.55f);
			p.Fill(Rc{ r.l, r.t, r.l + 3, r.b }, ca);
			const bool old = !reserved && CrackSystem::NextToBeReplaced(cs) == c.id;
			snprintf(line, sizeof(line), "#%04u 深さ%d %s%s", (unsigned)(c.id % 10000u), c.depth,
				Stars(CrackView::TierOf(st, c) + 1).c_str(), old ? " 古" : "");
			p.Text(line, r.l + 8, r.t + 3, kInk);
			const int by = r.t + lh + 4, bh = lh;
			int x = r.l + 8;
			p.Button(Rc{ x, by, x + 54, by + bh }, "準備", Act::Prep, (int)c.id); x += 60;
			if (!reserved) {
				const bool ok = CrackSystem::ReserveFree(cs) > 0;
				p.Button(Rc{ x, by, x + 82, by + bh }, ok ? "取り置き" : "満杯", Act::Reserve, (int)c.id, nullptr, ok);
				x += 88;
			}
			const bool armed = DeleteArmed(st, c.id);
			p.Button(Rc{ x, by, x + 82, by + bh }, armed ? "もう一度" : "削除", Act::Delete, (int)c.id, armed ? kRed : nullptr);
			y += h + 6;
		};
		for (const Crack& c : cs.slots) if (c.active) row(c, false);
		if (active == 0) { p.Text("（まだ開いていません）", kVpL, y, kDim); y += lh; }

		y += 4;
		p.Divider(y); y += 8;
		int kept = 0;
		for (const Crack& c : cs.reserve) if (c.active) ++kept;
		snprintf(line, sizeof(line), "取り置き　%d / %d", kept, (int)cs.reserve.size());
		p.Text(line, kVpL, y, kInk); y += lh + 4;
		for (const Crack& c : cs.reserve) if (c.active) row(c, true);
		if (kept == 0) {
			p.Text("（取り置いた亀裂が並びます）", kVpL, y, kDim); y += lh;
		}
		return y - y0;
	}

	int DrawStash(Painter& p, int y0) {
		DDState* st = p.st;
		const int lh = p.LineH();
		int y = y0;
		char line[160];
		snprintf(line, sizeof(line), "倉庫　%d 個", Inventory::Total(st->game.stash));
		p.Text(line, kVpL, y, kInk); y += lh + 4;
		if (st->game.stash.empty()) {
			p.Text("（拾った素材が入ります）", kVpL, y, kDim); y += lh;
			return y - y0;
		}
		// 種類ごとに2行：名前と分類、★ごとの個数
		for (const ItemDef& d : st->items.defs) {
			if (Inventory::CountKind(st->game.stash, d.id) == 0) continue;
			snprintf(line, sizeof(line), "%s（.%s）", d.name.c_str(), d.id.c_str());
			p.Text(line, kVpL, y, kInk);
			p.TextRight(d.category.c_str(), kVpR, y, kDim, 0.85f);
			y += lh;
			std::string per = "　";
			for (int r = 1; r <= 5; ++r) {
				const int n = Inventory::Count(st->game.stash, d.id, r);
				if (n == 0) continue;
				char one[32];
				snprintf(one, sizeof(one), "★%d×%d　", r, n);
				per += one;
			}
			p.Text(per.c_str(), kVpL, y, kAccent); y += lh;
			p.Divider(y + 2); y += 8;
		}
		return y - y0;
	}

	int DrawSettings(Painter& p, int y0) {
		DDState* st = p.st;
		const int lh = p.LineH();
		int y = y0;
		// デスクトップに出す物は、亀裂とウィジェットの2つだけ（露店などはウィジェットから出し入れする）
		auto toggle = [&](const char* label, bool on, Act act) {
			p.Text(label, kVpL, y + 4, kInk);
			const float onFace[3] = { 0.0f, 0.42f, 0.5f };
			p.Button(Rc{ kVpR - 76, y, kVpR, y + lh + 4 }, on ? "オン" : "オフ", act, 0, on ? onFace : nullptr);
			y += lh + 12;
		};
		toggle("ウィジェット", st->settings.desktopVisible, Act::ToggleWidget);
		toggle("亀裂", st->settings.cracksVisible, Act::ToggleCracks);
		p.Divider(y); y += 10;

		// ショートカットキー（キー設定で変えられる。割り当て無しも出す）
		p.Text("ショートカットキー", kVpL, y, kInk); y += lh;
		struct K { const char* id; const char* what; };
		const K keys[] = { { "terminal", "端末を開く／閉じる" }, { "desktop", "ウィジェットの表示" },
		                   { "cracks", "亀裂の表示" }, { "dive_front", "潜行の画面を手前に" } };
		for (const K& k : keys) {
			const std::string t = DDKeyText(st, k.id);
			p.Text(k.what, kVpL + 8, y, kDim); y += lh;
			const std::string shown = t.empty() ? "　（割り当て無し）" : "　" + t;
			p.Text(shown.c_str(), kVpL + 8, y, t.empty() ? kDim : kAccent, 0.9f);
			y += lh + 2;
		}
		p.Text("（キー設定で変えられます）", kVpL, y, kDim, 0.8f); y += lh;

		// 開発用のキー（開発者モードの時だけ割り当てが返る）
		const K dev[] = { { "debug_crack", "亀裂を出す" }, { "debug_soon", "次の亀裂を早める" },
		                  { "debug_dive", "入る演出" }, { "debug_money", "お金+100" }, { "debug_reset", "セーブを消す" } };
		bool any = false;
		for (const K& k : dev) {
			const std::string t = DDKeyText(st, k.id);
			if (t.empty()) continue;
			if (!any) { y += 6; p.Divider(y); y += 10; p.Text("開発用", kVpL, y, kDim, 0.8f); y += lh; any = true; }
			char line[128];
			snprintf(line, sizeof(line), "%s %s", t.c_str(), k.what);
			p.Text(line, kVpL + 8, y, kDim, 0.8f); y += lh;
		}
		return y - y0;
	}

	//--- スクロール ---------------------------------------------------------
	int ViewH() { return kVpB - kVpT; }
	int MaxScroll(const DDState* st) { return (std::max)(0, st->termContentH - ViewH()); }
	int& ScrollOf(DDState* st) { return st->termScroll[(int)st->termTab]; }
	void ScrollBy(DDState* st, int dy) {
		int& s = ScrollOf(st);
		s = (std::max)(0, (std::min)(MaxScroll(st), s + dy));
	}
	// スクロールの帯（▲▼の間）と、つまみ
	Rc TrackRc() { return Rc{ kScrR - 2 - kBarW, kTitleB + kBarW, kScrR - 2, kStatusT - 2 - kBarW }; }
	Rc ThumbRc(const DDState* st) {
		const Rc tr = TrackRc();
		const int trackH = tr.b - tr.t;
		const int total = (std::max)(1, st->termContentH);
		const int th = (std::max)(24, trackH * ViewH() / total);
		const int maxS = (std::max)(1, MaxScroll(st));
		const int ty = tr.t + (trackH - th) * st->termScroll[(int)st->termTab] / maxS;
		return Rc{ tr.l, ty, tr.r, ty + th };
	}

	void DrawScrollBar(Painter& p) {
		DDState* st = p.st;
		if (MaxScroll(st) <= 0) return;   // はみ出していなければ出さない
		const Rc up{ kScrR - 2 - kBarW, kTitleB, kScrR - 2, kTitleB + kBarW };
		const Rc dn{ kScrR - 2 - kBarW, kStatusT - 2 - kBarW, kScrR - 2, kStatusT - 2 };
		const Rc tr = TrackRc();
		const float track[3] = { 0.36f, 0.37f, 0.40f };
		p.Fill(tr, track);
		for (int y = tr.t; y < tr.b; y += 2)   // 古いOSの網目
			for (int x = tr.l + (y / 2) % 2; x < tr.r; x += 2) p.Fill(Rc{ x, y, x + 1, y + 1 }, kChrome, 0.45f);
		p.Bevel(up, true, kChrome);
		p.TextCenter("▲", up, kBlack, ScrollOf(st) > 0 ? 1.0f : 0.35f);
		p.Bevel(dn, true, kChrome);
		p.TextCenter("▼", dn, kBlack, ScrollOf(st) < MaxScroll(st) ? 1.0f : 0.35f);
		const Rc th = ThumbRc(st);
		p.Bevel(th, true, kChrome);
		p.AddHot(up, Act::ScrollUp, 0);
		p.AddHot(dn, Act::ScrollDown, 0);
		p.AddHot(th, Act::Thumb, 0);
		p.AddHot(Rc{ tr.l, tr.t, tr.r, th.t }, Act::PageUp, 0);
		p.AddHot(Rc{ tr.l, th.b, tr.r, tr.b }, Act::PageDown, 0);
		// まだ下に続く・上に戻れる、を中身の端でも知らせる
		if (ScrollOf(st) < MaxScroll(st)) {
			const Rc more{ kVpL, kVpB - kMoreH, kVpR, kVpB };
			p.Fill(more, kPage, 0.92f);
			p.Fill(Rc{ more.l, more.t, more.r, more.t + 1 }, kDim, 0.4f);
			p.TextCenter("▼ 続きがあります", more, p.Hover(more) ? kAccent : kDim, 0.9f);
			p.AddHot(more, Act::PageDown, 0);
		}
		if (ScrollOf(st) > 0) p.Fill(Rc{ kVpL, kVpT, kVpR, kVpT + 2 }, kAccent, 0.5f);
	}

	//--- 押された時 ---------------------------------------------------------
	void Do(DDState* st, const Hot& h) {
		switch (h.act) {
		case Act::Close:  Terminal::Close(st); break;
		case Act::Tab:    st->termTab = (Tab)h.arg; break;
		case Act::Prep:   Terminal::OpenPrep(st, (uint32_t)h.arg); break;
		case Act::Cancel:
			st->prepCrackId = 0;
			st->termTab = Tab::Cracks;
			CrackView::Deselect(st);
			break;
		case Act::Enter:
			if (const Crack* c = CrackSystem::Find(st->game.cracks, st->prepCrackId)) {
				const Crack copy = *c;
				st->prepCrackId = 0;
				DiveView::Begin(st, &copy, false);   // 端末はここで閉じる。クリックの直後なので前面を取れる
			}
			break;
		case Act::Reserve: {
			const uint32_t id = (uint32_t)h.arg;
			DDAdvanceTime(st);
			if (CrackSystem::MoveToReserve(st->game.cracks, id)) {
				if (CrackView::IsSelected(st, id)) CrackView::Deselect(st);
				st->storeFadeId = id;   // 取り置きへしまわれる演出
				CrackView::Sync(st);
				DDSaveGame(st);
				DDLog(L"terminal", L"亀裂を取り置きへ移した");
			}
			break;
		}
		case Act::Delete: {
			const uint32_t id = (uint32_t)h.arg;
			DDAdvanceTime(st);
			if (DeleteArmed(st, id)) {
				if (CrackView::IsSelected(st, id)) CrackView::Deselect(st);
				if (st->prepCrackId == id) st->prepCrackId = 0;
				CrackSystem::Remove(st->game.cracks, id);
				st->termDeleteArmId = 0;
				CrackView::Sync(st);   // デスクトップにあれば閉じて消える
				DDSaveGame(st);
				DDLog(L"terminal", L"亀裂を削除した");
			}
			else {
				st->termDeleteArmId = id;
				st->termDeleteArmUntilMs = st->game.playMs + 2500;
			}
			break;
		}
		case Act::ToggleWidget:
			st->settings.desktopVisible = !st->settings.desktopVisible;
			DesktopPanel::Show(st, st->settings.desktopVisible);
			DDSaveSettings(st);
			break;
		case Act::ToggleCracks:
			st->settings.cracksVisible = !st->settings.cracksVisible;
			CrackView::Sync(st);
			DDSaveSettings(st);
			break;
		case Act::ScrollUp:   ScrollBy(st, -kScrollStep); break;
		case Act::ScrollDown: ScrollBy(st, kScrollStep); break;
		case Act::PageUp:     ScrollBy(st, -ViewH() + 30); break;
		case Act::PageDown:   ScrollBy(st, ViewH() - 30); break;
		default: break;
		}
	}

	void PlaceDefault(DDState* st) {
		int sw = 1920, sh = 1080;
		if (st->host->GetScreenSize) st->host->GetScreenSize(st->host->host, &sw, &sh);
		if (st->termX < 0 || st->termY < 0 || st->termX > sw - 40 || st->termY > sh - 40) {
			st->termX = (sw - kW) / 2;
			st->termY = (std::max)(0, (sh - kH) / 2);
		}
	}

	bool CursorInTerminal(DDState* st, int& x, int& y) {
		const HostApi* h = st->host;
		if (st->terminalId < 0 || !h->GetCursorLocal) return false;
		const bool in = h->GetCursorLocal(h->host, st->terminalId, &x, &y) != 0;
		return in && h->IsTopmostAt && h->IsTopmostAt(h->host, st->terminalId);
	}
}

bool Terminal::IsOpen(const DDState* st) { return st->terminalId >= 0; }

bool Terminal::IsPrepFor(const DDState* st, uint32_t crackId) {
	return st->terminalId >= 0 && st->termTab == Tab::Prep && st->prepCrackId == crackId;
}

void Terminal::Open(DDState* st) {
	const HostApi* h = st->host;
	if (st->terminalId < 0) {
		PlaceDefault(st);
		st->terminalId = h->CreateSurface(h->host, kSurfTerminal, Placement{ Anchor::TopLeft, st->termX, st->termY, kW, kH });
		h->SetDraggable(h->host, st->terminalId, 0);   // 動かすのは上と下の縁だけ（ボタンを押して動かないように）
	}
	h->BringToFront(h->host, st->terminalId);   // 既にある物の奥に隠れないように
	h->RequestUpdateAfter(h->host, 0);
}

void Terminal::Close(DDState* st) {
	if (st->terminalId < 0) return;
	st->host->DestroySurface(st->host->host, st->terminalId);
	st->terminalId = -1;
	st->termDragging = false;
	st->termThumbDragging = false;
}

void Terminal::Toggle(DDState* st) {
	if (st->terminalId >= 0) Close(st);
	else Open(st);
}

void Terminal::OpenPrep(DDState* st, uint32_t crackId) {
	st->prepCrackId = crackId;
	st->termTab = Tab::Prep;
	st->termScroll[(int)Tab::Prep] = 0;
	Open(st);
}

void Terminal::Draw(DDState* st, const DrawContext* dc) {
	Hots().clear();
	int mx = -1, my = -1;
	if (!CursorInTerminal(st, mx, my)) { mx = my = -1; }
	if (st->termTab == Tab::Prep && st->prepCrackId == 0) st->termTab = Tab::Cracks;
	Painter p;
	p.dc = dc;
	p.mx = mx;
	p.my = my;
	p.st = st;

	// 本体と窓
	DrawChrome(p, true);

	// 中身（スクロールした位置。見えている所のボタンだけ押せる）
	ScrollBy(st, 0);   // 中身の高さが変わっていたら、はみ出さないように詰める
	const int y0 = kVpT - ScrollOf(st);
	p.clipT = kVpT;
	p.clipB = kVpB;
	if (ScrollOf(st) < MaxScroll(st)) p.hotB = kVpB - kMoreH;   // 帯の下に隠れたボタンは押せない
	int h = 0;
	switch (st->termTab) {
	case Tab::Prep:     h = DrawPrep(p, y0); break;
	case Tab::Cracks:   h = DrawCracks(p, y0); break;
	case Tab::Stash:    h = DrawStash(p, y0); break;
	case Tab::Settings: h = DrawSettings(p, y0); break;
	}
	st->termContentH = h;

	// はみ出した所を、上と下の帯を描き直して隠す（ボタンの登録はしない）
	p.addHots = false;
	p.hotB = kH;
	p.clipT = 0; p.clipB = kVpT;
	DrawChrome(p, false);
	p.clipT = kVpB; p.clipB = kH;
	DrawChrome(p, false);
	p.clipT = 0; p.clipB = kH;
	p.addHots = true;
	DrawScrollBar(p);
}

bool Terminal::OnMouseDown(DDState* st) {
	int x = 0, y = 0;
	if (!CursorInTerminal(st, x, y)) return false;
	const HostApi* h = st->host;
	h->BringToFront(h->host, st->terminalId);
	for (const Hot& hot : Hots()) {
		if (!hot.rc.In(x, y)) continue;
		if (hot.act == Act::Thumb) {
			st->termThumbDragging = true;
			st->termThumbGrabY = y;
			st->termThumbGrabScroll = ScrollOf(st);
		}
		else Do(st, hot);
		h->RequestUpdateAfter(h->host, 0);
		return true;
	}
	// 上の縁・一番下の縁を掴んだら動かす
	if (y < kHeadB || y >= kFootT) {
		st->termDragging = true;
		st->termGrabX = x;
		st->termGrabY = y;
		h->RequestUpdateAfter(h->host, 0);
	}
	return true;
}

void Terminal::OnMouseUp(DDState* st) {
	st->termDragging = false;
	st->termThumbDragging = false;
}

bool Terminal::Update(DDState* st) {
	if (st->terminalId < 0) return false;
	const HostApi* h = st->host;

	// ホイール（カーソルが端末の上にある時だけ）
	int cx = 0, cy = 0;
	if (h->GetWheel && CursorInTerminal(st, cx, cy)) {
		const int notches = h->GetWheel(h->host);
		if (notches != 0) ScrollBy(st, -notches * kScrollStep);
	}

	if (st->termThumbDragging) {
		int x = 0, y = 0;
		h->GetCursorLocal(h->host, st->terminalId, &x, &y);
		const Rc tr = TrackRc();
		const Rc th = ThumbRc(st);
		const int room = (std::max)(1, (tr.b - tr.t) - (th.b - th.t));
		ScrollOf(st) = st->termThumbGrabScroll;
		ScrollBy(st, (y - st->termThumbGrabY) * MaxScroll(st) / room);
		return true;
	}
	if (!st->termDragging) return false;
	int x = 0, y = 0;
	h->GetCursorLocal(h->host, st->terminalId, &x, &y);   // 外にいても座標は返る
	const int nx = st->termX + (x - st->termGrabX), ny = st->termY + (y - st->termGrabY);
	if (nx != st->termX || ny != st->termY) {
		st->termX = nx;
		st->termY = ny;
		h->MoveSurface(h->host, st->terminalId, Placement{ Anchor::TopLeft, nx, ny, kW, kH });
	}
	return true;
}

int Terminal::NextWakeMs(const DDState* st) {
	if (st->terminalId < 0) return -1;
	if (st->termDragging || st->termThumbDragging) return 16;
	// 「削除」の確認が切れる時・ランプの点滅
	long long best = 600 - (st->game.playMs % 600);
	if (st->termDeleteArmUntilMs >= 0 && st->game.playMs < st->termDeleteArmUntilMs)
		best = (std::min)(best, (long long)(st->termDeleteArmUntilMs - st->game.playMs));
	return (int)best;
}
