#include "Terminal.h"
#include "../DeviceLook.h"
#include "../desktop/CrackView.h"
#include "../desktop/DesktopPanel.h"
#include "../dive/DiveView.h"
#include "StorageView.h"
#include "../desktop/ShopView.h"
#include "RestockView.h"
#include <cstdio>
#include <algorithm>

//============================================================
// 見た目：縦長の携帯端末（回収屋の持ち歩く機械）の画面に、古いOSの窓が映っている。
//   本体   … 角を落とした暗い樹脂（DeviceLook）。上の縁にランプと刻印・亀裂の印、
//            下に4つの物理ボタン（タブ）、一番下に型番とスピーカーの穴。
//   閉じるのは、画面の古いOSの窓の右上の ×。
//   画面   … 落ち込んだ縁の中に、古いOSの窓（題名の帯・中身・状態の帯）。ボタンは立体の灰色。
//   中身   … 暗い紺に、シアンと白の文字。はみ出す分はスクロール（つまみ・▲▼・ホイール）。
//   大きさの要る画面（お店など）は、ここには詰めず、端末から別の窓として出す（設計メモ 1章）。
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
	constexpr int kTitleB = kScrT + 28;            // 題名の帯の下（右端に閉じるボタン）
	constexpr int kStatusT = kScrB - 28;           // 状態の帯の上
	constexpr int kBarW = 18;                      // スクロールの帯の幅
	constexpr int kVpL = kScrL + 8, kVpR = kScrR - kBarW - 6;
	constexpr int kVpT = kTitleB + 6, kVpB = kStatusT - 6;   // 中身が見える所
	constexpr int kScrollStep = 40;
	constexpr int kMoreH = 22;                     // 「▼ 続きがあります」の帯の高さ

	enum class Act { None, Close, Tab, Enter, Cancel, Prep, Reserve, Delete, ToggleWidget, ToggleCracks, ToggleShop, OpenStorage, OpenRestock,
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
		case Tab::Stash: return "ストレージ";
		case Tab::Shop: return "お店";
		case Tab::Archive: return "アーカイブ";
		default: return "設定";
		}
	}

	//--- 描く道具（Look::Pen に、押せる所の登録を足した物）------------------
	// 文字は小さい方が基本。見出しだけ普通の大きさにして、間を広く取る。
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
			Fill(Rc{ kVpL, y, kVpR, y + 1 }, kShade, 0.5f);
			Fill(Rc{ kVpL, y + 1, kVpR, y + 2 }, kBlack, 0.5f);
		}
		// 見出し：普通の大きさの文字と、右へ伸びる細い線。right は線の右端に小さく添える文字
		void Heading(int& y, const char* label, const char* right = nullptr, const float* color = kInk) const {
			UseHead();
			const int nh = TextH();
			Text(label, kVpL, y, color);
			const int lx = kVpL + TextW(label) + 8;
			UseBody();
			int rx = kVpR;
			if (right) {
				rx = kVpR - TextW(right);
				Text(right, rx, y + (nh - TextH()) / 2, kDim);
				rx -= 8;
			}
			if (rx > lx) Fill(Rc{ lx, y + nh / 2, rx, y + nh / 2 + 1 }, kAccent, 0.25f);
			y += nh + 4;
		}
	};

	//--- 本体と窓（中身以外） --------------------------------------------
	void DrawChrome(Painter& p, bool firstPass) {
		DDState* st = p.st;
		p.UseBody();
		p.Body(Rc{ 0, 0, kW, kH });
		// 横の握る所の溝
		for (int i = 0; i < 3; ++i) {
			p.Fill(Rc{ 5, 110 + i * 8, 8, 114 + i * 8 }, kBodyLo);
			p.Fill(Rc{ kW - 8, 110 + i * 8, kW - 5, 114 + i * 8 }, kBodyLo);
		}

		// 上の縁：ランプ（観測中の亀裂があれば点滅）・刻印・亀裂の印
		{
			const int active = CrackSystem::ActiveCount(st->game.cracks);
			const bool blink = (st->game.playMs / 600) % 2 == 0;
			p.Lamp(20, 16, active > 0 && blink);
			const char* name = "D A T A   D I V E R";
			const int nameX = (kW - p.TextW(name)) / 2;
			p.Text(name, nameX, (kHeadB - p.TextH()) / 2 + 1, kBodyHi);
			// 亀裂の印：アイコンと同じシアン＋マゼンタの小さな割れ目。2px の点で描き（美咲フォントの点とそろえる）、
			// 刻印の文字と同じくらいの高さにする。上下が細く真ん中が太く、少しずつ左右にずれる
			constexpr int kRowsMark = 10;
			static const int kOff[kRowsMark]   = { 0, 0, 1, 0, 0, 1, 0, -1, 0, 0 };   // 2px 単位
			static const int kWidth[kRowsMark] = { 2, 3, 4, 5, 6, 5, 4, 4, 3, 2 };    // 2px 単位（縁を含む）
			const float cyan[3] = { 0.25f, 0.92f, 1.0f }, magenta[3] = { 1.0f, 0.25f, 0.8f };
			const int mx = nameX + p.TextW(name) + 16, my = (kHeadB - kRowsMark * 2) / 2 + 1;
			for (int i = 0; i < kRowsMark; ++i) {
				const int w = kWidth[i] * 2;
				const int l = mx + kOff[i] * 2 - (kWidth[i] / 2) * 2, y = my + i * 2;
				p.Fill(Rc{ l, y, l + w, y + 2 }, kBlack);
				p.Fill(Rc{ l, y, l + 2, y + 2 }, cyan);
				p.Fill(Rc{ l + w - 2, y, l + w, y + 2 }, magenta);
			}
		}

		// 画面の縁（落ち込み）と、古いOSの窓
		p.ScreenWell(Rc{ kScrL, kScrT, kScrR, kScrB }, kChrome);
		// 題名の帯（紺から青緑へ）と、右の飾りの箱（古いOSの窓の右上のボタンの名残）
		for (int i = 0; i < 12; ++i) {
			const float u = i / 11.0f;
			const float c[3] = { 0.0f, 0.12f + 0.3f * u, 0.38f + 0.2f * u };
			const int l = kScrL + (kScrR - kScrL) * i / 12, r = kScrL + (kScrR - kScrL) * (i + 1) / 12;
			p.Fill(Rc{ l, kScrT, r, kTitleB - 2 }, c);
		}
		char title[64];
		snprintf(title, sizeof(title), "回収端末 - %s", TabName(st->termTab));
		p.Text(title, kScrL + 6, kScrT + (kTitleB - 2 - kScrT - p.TextH()) / 2, kWhite);
		// 閉じるボタン（古いOSの窓の右上）。× は文字ではなく点で描く（フォントに左右されず真ん中に収まる）
		{
			const Rc cb{ kScrR - 26, kScrT + 3, kScrR - 4, kTitleB - 5 };
			const bool hot = p.Hover(cb);
			const float lit[3] = { 0.86f, 0.87f, 0.89f };
			p.Bevel(cb, true, hot ? lit : kChrome);
			const int n = 10, x0 = (cb.l + cb.r) / 2 - n / 2, y0 = (cb.t + cb.b) / 2 - n / 2;
			for (int i = 0; i < n; ++i) {
				p.Fill(Rc{ x0 + i, y0 + i, x0 + i + 2, y0 + i + 1 }, kBlack);
				p.Fill(Rc{ x0 + n - 2 - i, y0 + i, x0 + n - i, y0 + i + 1 }, kBlack);
			}
			if (firstPass) p.AddHot(cb, Act::Close, 0);
		}
		// 中身の地
		p.Fill(Rc{ kScrL, kTitleB - 2, kScrR, kStatusT }, kChrome);
		p.Bevel(Rc{ kScrL + 2, kTitleB, kScrR - 2, kStatusT - 2 }, false, kPage);
		// 状態の帯：古いOSの区切られた欄（所持金｜起動時間）
		p.Fill(Rc{ kScrL, kStatusT, kScrR, kScrB }, kChrome);
		{
			const int mid = kScrL + (kScrR - kScrL) * 9 / 20;
			const Rc a{ kScrL + 3, kStatusT + 3, mid - 2, kScrB - 3 };
			const Rc b{ mid + 2, kStatusT + 3, kScrR - 3, kScrB - 3 };
			p.Bevel(a, false, kChrome);
			p.Bevel(b, false, kChrome);
			char line[96];
			snprintf(line, sizeof(line), "所持金 %d", st->game.money);
			p.Text(line, a.l + 6, (a.t + a.b - p.TextH()) / 2, kBlack);
			snprintf(line, sizeof(line), "起動 %s", FormatHms(st->game.playMs).c_str());
			p.Text(line, b.l + 6, (b.t + b.b - p.TextH()) / 2, kBlack);
		}

		// 物理ボタン（タブ）。今のタブは押し込まれていて、上に小さなランプ。
		// 準備は亀裂のボタンの中の画面（準備を見ている間は亀裂のボタンが押し込まれている）
		{
			const Tab tabs[] = { Tab::Cracks, Tab::Stash, Tab::Shop, Tab::Archive };
			// 「ストレージ」「アーカイブ」は文字が長いので広く取り、残りで2つを分ける
			const int n = 4, gap = 6, wide = 96;
			const int w = (kW - 28 - gap * (n - 1) - wide * 2) / 2;
			int kx = 14;
			for (int i = 0; i < n; ++i) {
				const bool isWide = tabs[i] == Tab::Stash || tabs[i] == Tab::Archive;
				const int kw = isWide ? wide : w;
				const Rc r{ kx, kKeysT, kx + kw, kKeysB };
				kx += kw + gap;
				const bool sel = st->termTab == tabs[i] || (tabs[i] == Tab::Cracks && st->termTab == Tab::Prep);
				p.Key(r, TabName(tabs[i]), sel, true, p.Hover(r), sel ? kAccent : kInk);
				p.Fill(Rc{ (r.l + r.r) / 2 - 8, r.t - 6, (r.l + r.r) / 2 + 8, r.t - 3 }, sel ? kAccent : kBodyLo, sel ? 0.9f : 1.0f);
				if (firstPass && st->termTab != tabs[i]) p.AddHot(r, Act::Tab, (int)tabs[i]);
			}
		}

		// 一番下の縁：型番・設定の小さなボタン（あまり使わないので、タブの列には並べない）・スピーカーの穴
		p.Text("DD-01", 22, kH - 29, kBodyHi, 0.9f);
		{
			const Rc r{ 92, kH - 34, 150, kH - 12 };
			const bool sel = st->termTab == Tab::Settings;
			p.Key(r, TabName(Tab::Settings), sel, true, p.Hover(r), sel ? kAccent : kInk);
			if (firstPass && !sel) p.AddHot(r, Act::Tab, (int)Tab::Settings);
		}
		for (int i = 0; i < 4; ++i) p.Fill(Rc{ kW - 86, kH - 31 + i * 6, kW - 24, kH - 28 + i * 6 }, kBodyLo);
	}

	// 中身の地にうっすら走査線（古い画面の感じ。文字は読める濃さ）
	void DrawScanlines(const Painter& p) {
		for (int y = kVpT; y < kVpB; y += 3) p.Fill(Rc{ kScrL + 3, y, kScrR - 3, y + 1 }, kBlack, 0.18f);
	}

	//--- 中身（y0 から下へ描き、使った高さを返す） --------------------------
	bool DeleteArmed(const DDState* st, uint32_t id) {
		return st->termDeleteArmId == id && st->termDeleteArmUntilMs >= 0 && st->game.playMs < st->termDeleteArmUntilMs;
	}

	int DrawPrep(Painter& p, int y0) {
		DDState* st = p.st;
		p.UseBody();
		const int lh = p.LineH();
		int y = y0 + 4;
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
		char line[128];

		// 亀裂の札：番号は見出しの文字、中身は本文の文字
		{
			p.UseHead();
			const int nh = p.TextH();
			p.UseBody();
			const Rc card{ kVpL, y, kVpR, y + nh + lh + 12 };
			p.Fill(card, kBlack, 0.6f);
			p.Fill(Rc{ card.l, card.t, card.l + 3, card.b }, ca);
			p.Fill(Rc{ card.r - 3, card.t, card.r, card.b }, cb);
			p.UseHead();
			p.Text(CrackView::Code(st, *c).c_str(), card.l + 12, card.t + 5, ca);
			p.UseBody();
			if (CrackSystem::IsReserved(st->game.cracks, c->id))
				p.TextRight("保管中", card.r - 12, card.t + 5 + (nh - p.TextH()) / 2, kDim);
			int cy = card.t + 5 + nh + 2;
			snprintf(line, sizeof(line), "深さ　%s", CrackView::DepthName(st, *c));
			p.Text(line, card.l + 12, cy, kInk);
			p.TextRight(Stars(tier + 1).c_str(), card.r - 12, cy, ca);   // ★は亀裂のレア度（落ちている物との関わりは書かない）
			y = card.b + 8;
		}

		p.Heading(y, "持ち物");
		{
			// 携帯メモリ：持ち越している物があれば、その分だけ拾える量が減る
			const StashGrid& m = st->game.memory;
			const int cells = m.w * m.h, freeCells = Grid::FreeCells(m, st->items);
			char mem[64];
			snprintf(mem, sizeof(mem), "空き %d / %d マス", freeCells, cells);
			p.Text("携帯メモリ", kVpL + 8, y, kInk);
			p.TextRight(mem, kVpR, y, freeCells * 4 < cells ? kRed : kDim); y += lh;
		}
		p.Text("装備", kVpL + 8, y, kInk); p.TextRight("まだありません", kVpR, y, kDim); y += lh + 4;

		p.Heading(y, "注意");
		p.Text("・潜る間は端末を閉じます", kVpL + 8, y, kDim); y += lh;
		p.Text("・他の窓へ移っても続きます", kVpL + 8, y, kDim); y += lh;
		p.Text("・拾った物は携帯メモリへ", kVpL + 8, y, kDim); y += lh;
		p.Text("　空きが無ければ拾えない", kVpL + 8, y, kDim); y += lh;
		p.Text("・止める時は Esc", kVpL + 8, y, kDim); y += lh + 6;

		const float go[3] = { 0.0f, 0.42f, 0.5f };
		p.Button(Rc{ kVpL, y, kVpR - 82, y + 28 }, "潜る", Act::Enter, 0, go);
		p.Button(Rc{ kVpR - 74, y, kVpR, y + 28 }, "やめる", Act::Cancel);
		y += 28 + 4;
		return y - y0;
	}

	int DrawCracks(Painter& p, int y0) {
		DDState* st = p.st;
		p.UseBody();
		const int lh = p.LineH();
		const CrackState& cs = st->game.cracks;
		int y = y0 + 4;
		char line[128];
		if (!st->notice.empty()) { p.Text(st->notice.c_str(), kVpL, y, kAccent); y += lh; }

		const int active = CrackSystem::ActiveCount(cs);
		snprintf(line, sizeof(line), "%d / %d", active, (int)cs.slots.size());
		p.Heading(y, "観測中", line);
		snprintf(line, sizeof(line), "次の亀裂まで %s", FormatHms(cs.nextSpawnMs - st->game.playMs).c_str());
		p.Text(line, kVpL, y, kDim); y += lh;
		if (active >= (int)cs.slots.size() && !cs.slots.empty()) {
			p.Text("満杯：上の亀裂から崩れて消えます", kVpL, y, kDim); y += lh;
		}
		y += 6;
		const uint32_t unstableId = CrackSystem::NextToBeReplaced(cs);   // 満杯の時だけ。次に消える亀裂
		const bool blink = (st->game.playMs / 600) % 2 == 0;

		// 1つの亀裂：上の行に識別記号・深さ・★、下の行にボタン
		auto row = [&](const Crack& c, bool reserved) {
			float ca[3], cb[3];
			CrackView::LookColors(st, c, ca, cb);
			const int bh = 24;
			const int h = lh + bh + 16;
			const Rc r{ kVpL, y, kVpR, y + h };
			// 次に消える亀裂は、左の帯がまたたき、「不安定」の札が付く
			const bool unstable = !reserved && c.id == unstableId;
			p.Fill(r, kBlack, 0.5f);
			p.Fill(Rc{ r.l, r.t, r.l + 3, r.b }, ca, unstable && !blink ? 0.3f : 1.0f);
			p.Fill(Rc{ r.l + 3, r.t, r.r, r.t + 1 }, ca, 0.25f);
			// 上の行：識別記号・深さ・（不安定）・★。行の幅に余裕が無いので、間は詰め気味にし、
			// ★は右端にそろえ、札は★のすぐ左に寄せる（深さとの間で伸び縮みする）
			const char* depth = CrackView::DepthName(st, c);
			const std::string stars = Stars(CrackView::TierOf(st, c) + 1);
			p.Text(CrackView::Code(st, c).c_str(), r.l + 10, r.t + 5, ca);
			const int nameX = r.l + 10 + p.TextW("◇wwww") + 4;   // 深さの列をそろえる
			p.Text(depth, nameX, r.t + 5, kInk);
			const int starsR = r.r - 5, starsL = starsR - p.TextW(stars.c_str());
			if (unstable) {
				const int tw = p.TextW("不安定") + 4;
				const int tx = (std::max)(starsL - 5 - tw, nameX + p.TextW(depth) + 3);
				const Rc tag{ tx, r.t + 4, tx + tw, r.t + 6 + p.TextH() };
				p.Fill(tag, kRed, blink ? 0.32f : 0.18f);
				p.TextCenter("不安定", tag, kRed, 0.95f);
			}
			p.TextRight(stars.c_str(), starsR, r.t + 5, ca);
			const int by = r.t + lh + 8;
			int x = r.l + 10;
			p.Button(Rc{ x, by, x + 48, by + bh }, "準備", Act::Prep, (int)c.id); x += 54;
			if (!reserved) {
				const bool ok = CrackSystem::ReserveFree(cs) > 0;
				p.Button(Rc{ x, by, x + 72, by + bh }, ok ? "保管" : "満杯", Act::Reserve, (int)c.id, nullptr, ok);
				x += 78;
			}
			const bool armed = DeleteArmed(st, c.id);
			p.Button(Rc{ x, by, x + 72, by + bh }, armed ? "もう一度" : "削除", Act::Delete, (int)c.id, armed ? kRed : nullptr);

			y += h + 6;
		};
		// 消える順（古い物が上）に並べる。保管中の亀裂は消えないので、しまった順
		auto sorted = [](const std::vector<Crack>& v) {
			std::vector<const Crack*> out;
			for (const Crack& c : v) if (c.active) out.push_back(&c);
			std::sort(out.begin(), out.end(), [](const Crack* a, const Crack* b) { return a->id < b->id; });
			return out;
		};
		for (const Crack* c : sorted(cs.slots)) row(*c, false);
		if (active == 0) { p.Text("（まだ開いていません）", kVpL, y, kDim); y += lh; }

		y += 8;
		int kept = 0;
		for (const Crack& c : cs.reserve) if (c.active) ++kept;
		snprintf(line, sizeof(line), "%d / %d", kept, (int)cs.reserve.size());
		p.Heading(y, "保管中", line);
		y += 2;
		for (const Crack* c : sorted(cs.reserve)) row(*c, true);
		if (kept == 0) {
			p.Text("（保管した亀裂が並びます）", kVpL, y, kDim); y += lh;
		}
		return y - y0;
	}

	int DrawStash(Painter& p, int y0) {
		DDState* st = p.st;
		p.UseBody();
		const int lh = p.LineH();
		int y = y0 + 4;
		char line[160];
		const StashGrid& g = st->game.storage;
		const int cells = g.w * g.h, used = cells - Grid::FreeCells(g, st->items);
		snprintf(line, sizeof(line), "%d / %d マス", used, cells);
		p.Heading(y, "ストレージ", line);
		// 使っているマスの棒
		{
			const Rc bar{ kVpL + 4, y, kVpR - 4, y + 6 };
			p.Fill(bar, kBlack, 0.5f);
			const int fw = cells > 0 ? (bar.r - bar.l) * used / cells : 0;
			p.Fill(Rc{ bar.l, bar.t, bar.l + fw, bar.b }, used * 10 >= cells * 9 ? kRed : kAccent, 0.8f);
			y += 14;
		}
		// 携帯メモリ（次の潜行に持ち出す物。残すほど拾える量が減る）
		if (!st->game.memory.items.empty()) {
			snprintf(line, sizeof(line), "携帯メモリに %d 個入っています", Grid::Total(st->game.memory));
			p.Text(line, kVpL + 4, y, kAccent); y += lh;
		}
		p.Button(Rc{ kVpL, y, kVpR, y + 28 }, StorageView::IsOpen(st) ? "ストレージの窓を手前へ" : "ストレージの窓を開く", Act::OpenStorage);
		y += 28 + 8;
		{
			const int onShop = Grid::Total(st->game.shopStock);
			if (onShop > 0) {
				snprintf(line, sizeof(line), "お店の在庫の %d 個は別", onShop);
				p.Text(line, kVpL, y, kDim, 0.85f); y += lh;
			}
		}
		if (g.items.empty()) {
			p.Text("（持ち帰った素材が入ります）", kVpL, y, kDim); y += lh;
			return y - y0;
		}
		// 種類ごとに2行：名前と分類、レア度（★）ごとの個数
		const std::vector<ItemStack> stacks = Grid::Stacks(g);
		for (const ItemDef& d : st->items.defs) {
			if (Inventory::CountKind(stacks, d.id) == 0) continue;
			snprintf(line, sizeof(line), "%s", d.name.c_str());
			p.Text(line, kVpL + 4, y, kInk);
			snprintf(line, sizeof(line), ".%s", d.id.c_str());
			p.Text(line, kVpL + 4 + p.TextW(d.name.c_str()) + 8, y, kAccent, 0.8f);
			p.TextRight(d.category.c_str(), kVpR, y, kDim);
			y += lh;
			std::string per;
			for (int r = 1; r <= 5; ++r) {
				const int n = Inventory::Count(stacks, d.id, r);
				if (n == 0) continue;
				char one[32];
				snprintf(one, sizeof(one), "★%d×%d　", r, n);
				per += one;
			}
			p.Text(per.c_str(), kVpL + 16, y, kAccent); y += lh;
			p.Divider(y + 2); y += 10;
		}
		return y - y0;
	}

	// 客の反応の文字と色（安い・いいねは売れた、高いは戻した）
	const char* ReactionWord(int r) {
		if (r == (int)StallSim::Reaction::Cheap) return "安い";
		if (r == (int)StallSim::Reaction::High) return "高い";
		return "いいね";
	}
	const float* ReactionColor(int r) {
		static const float cheap[3] = { 0.45f, 0.7f, 1.0f }, fair[3] = { 0.4f, 0.9f, 0.5f };
		if (r == (int)StallSim::Reaction::Cheap) return cheap;
		if (r == (int)StallSim::Reaction::High) return kRed;
		return fair;
	}

	// お店：出し入れ・補充の窓・在庫と値札（お店を出していなくても、ここで様子が分かる）
	int DrawShop(Painter& p, int y0) {
		DDState* st = p.st;
		p.UseBody();
		const int lh = p.LineH();
		int y = y0 + 4;
		char line[128];
		const StashGrid& stock = st->game.shopStock;
		int priced = 0;
		for (const GridItem& it : stock.items) if (it.price > 0) ++priced;
		p.Heading(y, "お店", priced > 0 ? "営業中" : "準備中", priced > 0 ? kAccent : kInk);

		const bool shown = ShopView::IsShown(st);
		const float onFace[3] = { 0.0f, 0.42f, 0.5f };
		const int half = (kVpR - kVpL - 8) / 2;
		p.Button(Rc{ kVpL, y, kVpL + half, y + 28 }, shown ? "お店をしまう" : "お店を出す", Act::ToggleShop, 0, shown ? nullptr : onFace);
		p.Button(Rc{ kVpR - half, y, kVpR, y + 28 }, RestockView::IsOpen(st) ? "補充の窓を手前へ" : "補充する", Act::OpenRestock);
		y += 28 + 8;

		const int cells = stock.w * stock.h, freeCells = Grid::FreeCells(stock, st->items);
		snprintf(line, sizeof(line), "%d 個（値札あり %d）", Grid::Total(stock), priced);
		p.Text("在庫", kVpL + 8, y, kInk); p.TextRight(line, kVpR, y, kDim); y += lh;
		snprintf(line, sizeof(line), "%d / %d マス", freeCells, cells);
		p.Text("空き", kVpL + 8, y, kInk); p.TextRight(line, kVpR, y, kDim); y += lh;
		if (priced > 0 && st->shopRt.nextCustomerMs >= 0) {
			p.Text("次の客", kVpL + 8, y, kInk);
			p.TextRight(FormatHms(st->shopRt.nextCustomerMs - st->game.playMs).c_str(), kVpR, y, kDim); y += lh;
		}
		if (!shown && priced > 0) { p.Text("しまっていても、裏で売れます", kVpL + 8, y, kDim, 0.85f); y += lh; }
		y += 6;

		// 在庫の値札（値札なし・最後に「高い」と言われた物も分かるように）
		p.Heading(y, "値札");
		if (stock.items.empty()) { p.Text("（補充すると並びます）", kVpL + 8, y, kDim); y += lh; }
		for (const GridItem& it : stock.items) {
			snprintf(line, sizeof(line), ".%s ★%d", it.id.c_str(), it.rarity);
			p.Text(line, kVpL + 8, y, kInk);
			if (it.price <= 0) p.TextRight("値札なし", kVpR, y, kDim);
			else {
				snprintf(line, sizeof(line), "%d", it.price);
				const bool high = it.reaction == (int)StallSim::Reaction::High;
				p.TextRight(line, kVpR, y, high ? kRed : kAccent);
				if (high) p.TextRight("高い", kVpR - p.TextW("999999") - 10, y, kRed, 0.85f);
			}
			y += lh;
		}
		y += 8;

		// 最近の客（売れなかった時も。新しい順）
		const auto& v = st->game.visits;
		p.Heading(y, "最近の客");
		if (v.empty()) { p.Text("（客が来ると残ります）", kVpL + 8, y, kDim); y += lh; }
		for (int i = (int)v.size() - 1, n = 0; i >= 0 && n < 8; --i, ++n) {
			const VisitRecord& r = v[(size_t)i];
			snprintf(line, sizeof(line), ".%s ★%d", r.id.c_str(), r.rarity);
			p.Text(line, kVpL + 8, y, kInk);
			const int wordW = p.TextW("いいね");
			p.TextRight(ReactionWord(r.reaction), kVpR, y, ReactionColor(r.reaction));
			snprintf(line, sizeof(line), "%d", r.price);
			p.TextRight(line, kVpR - wordW - 10, y, r.Sold() ? kInk : kDim);
			y += lh;
		}
		return y - y0;
	}

	// 素材の形を小さく描く（1マス = c px）
	void MiniShape(const Painter& p, const ItemDef& d, int x, int y, int c, const float* color) {
		for (size_t r = 0; r < d.shape.size(); ++r)
			for (size_t k = 0; k < d.shape[r].size(); ++k)
				if (d.shape[r][k] != '.') p.Fill(Rc{ x + (int)k * c, y + (int)r * c, x + (int)k * c + c - 1, y + (int)r * c + c - 1 }, color, 0.8f);
	}

	// アーカイブ：素材ごとの値段の記録（★ごとに、安い・いいね・高いと言われた値段の境目）。
	// 列：安い＝「安い」と言われた一番高い値段（ここまでは上げられる）／いいね＝言われた値段の幅／高い＝言われた一番安い値段。
	// 下の棒は左から右へ値段：青が安い、緑がいいね、赤が高い。間の灰色が、まだ分からない所。
	// 大事なのは境目なので、棒は行の一番小さい値段の少し手前から、一番大きい値段の少し先までを広げて見せる（0 からではない）
	int DrawArchive(Painter& p, int y0) {
		DDState* st = p.st;
		p.UseBody();
		const int lh = p.LineH();
		int y = y0 + 4;
		char line[64];
		static const float cheap[3] = { 0.45f, 0.7f, 1.0f }, fair[3] = { 0.4f, 0.9f, 0.5f };
		const int colStar = kVpL + 4, colCheapR = kVpL + 100, colFairR = kVpL + 200, colHighR = kVpR;

		p.Heading(y, "値段の記録");
		p.Text("★ごとに、言われた値段の境目", kVpL + 4, y, kDim, 0.85f);
		y += lh;
		p.Text("安い", colCheapR - p.TextW("安い"), y, cheap);
		p.Text("いいね", colFairR - p.TextW("いいね"), y, fair);
		p.Text("高い", colHighR - p.TextW("高い"), y, kRed);
		y += lh + 2;
		p.Divider(y); y += 8;

		const int c = 5;
		for (const ItemDef& d : st->items.defs) {
			// 素材の行：形・名前・分類
			int sw = 0;
			for (const std::string& r : d.shape) sw = (std::max)(sw, (int)r.size());
			const int shapeH = (int)d.shape.size() * c;
			MiniShape(p, d, kVpL + 4, y + (std::max)(0, (p.TextH() - shapeH) / 2), c, kAccent);
			snprintf(line, sizeof(line), "%s .%s", d.name.c_str(), d.id.c_str());
			p.Text(line, kVpL + 4 + (std::max)(3, sw) * c + 8, y, kInk);
			p.TextRight(d.category.c_str(), kVpR, y, kDim);
			y += (std::max)(lh, shapeH + 4);

			bool any = false;
			for (int rar = 1; rar <= 5; ++rar) {
				const PriceRecord* pr = nullptr;
				for (const PriceRecord& x : st->game.priceRecords) if (x.id == d.id && x.rarity == rar) { pr = &x; break; }
				if (!pr) continue;
				any = true;
				snprintf(line, sizeof(line), "★%d", rar);
				p.Text(line, colStar, y, kAccent);
				auto cell = [&](const char* s, int right, const float* col) { p.TextRight(s, right, y, col); };
				if (pr->cheapMax > 0) { snprintf(line, sizeof(line), "～%d", pr->cheapMax); cell(line, colCheapR, cheap); }
				else cell("―", colCheapR, kDim);
				if (pr->fairMax > 0) {
					if (pr->fairMin > 0 && pr->fairMin < pr->fairMax) snprintf(line, sizeof(line), "%d～%d", pr->fairMin, pr->fairMax);
					else snprintf(line, sizeof(line), "%d", pr->fairMax);
					cell(line, colFairR, fair);
				}
				else cell("―", colFairR, kDim);
				if (pr->highMin > 0) { snprintf(line, sizeof(line), "%d～", pr->highMin); cell(line, colHighR, kRed); }
				else cell("―", colHighR, kDim);
				y += lh;

				// 値段の棒：左の端は一番小さい値段の 85%、右の端は一番大きい値段の 115%（境目の付近を広げて見せる）
				const Rc bar{ colStar + 24, y - 2, kVpR, y + 2 };
				int lowV = 0, topV = 1;
				for (int v : { pr->cheapMax, pr->fairMin, pr->fairMax, pr->highMin }) {
					if (v <= 0) continue;
					if (lowV == 0 || v < lowV) lowV = v;
					if (v > topV) topV = v;
				}
				const long long left = (long long)lowV * 85 / 100;
				const long long span = (std::max)(1LL, (long long)topV * 115 / 100 + 1 - left);
				auto xAt = [&](int v) {
					const long long x = bar.l + (long long)(bar.r - bar.l) * ((long long)v - left) / span;
					return (int)(x < bar.l ? bar.l : (x > bar.r ? bar.r : x));
				};
				p.Fill(bar, kDim, 0.18f);   // まだ分からない所
				if (pr->cheapMax > 0) p.Fill(Rc{ bar.l, bar.t, xAt(pr->cheapMax), bar.b }, cheap, 0.9f);
				if (pr->fairMax > 0) {
					const int l = xAt(pr->fairMin > 0 ? pr->fairMin : pr->fairMax);
					p.Fill(Rc{ l, bar.t - 1, (std::max)(l + 3, xAt(pr->fairMax)), bar.b + 1 }, fair, 0.95f);   // 1つだけでも見える太さ
				}
				if (pr->highMin > 0) p.Fill(Rc{ xAt(pr->highMin), bar.t, bar.r, bar.b }, kRed, 0.8f);
				y += 8;
			}
			if (!any) { p.Text("まだ売っていません", colStar, y, kDim, 0.8f); y += lh; }
			p.Divider(y + 2); y += 10;
		}
		return y - y0;
	}

	int DrawSettings(Painter& p, int y0) {
		DDState* st = p.st;
		p.UseBody();
		const int lh = p.LineH();
		int y = y0 + 4;
		// デスクトップに出す物の出し入れ（お店の出し入れは「お店」のタブ）
		p.Heading(y, "表示");
		auto toggle = [&](const char* label, bool on, Act act) {
			p.Text(label, kVpL + 8, y + 3, kInk);
			const float onFace[3] = { 0.0f, 0.42f, 0.5f };
			p.Button(Rc{ kVpR - 64, y, kVpR, y + lh }, on ? "オン" : "オフ", act, 0, on ? onFace : nullptr);
			y += lh + 8;
		};
		toggle("ウィジェット", st->settings.desktopVisible, Act::ToggleWidget);
		toggle("亀裂", st->settings.cracksVisible, Act::ToggleCracks);
		y += 6;

		// ショートカットキー（キー設定で変えられる。割り当て無しも出す）
		p.Heading(y, "ショートカットキー");
		struct K { const char* id; const char* what; };
		const K keys[] = { { "terminal", "端末" }, { "desktop", "ウィジェット" },
		                   { "cracks", "亀裂の表示" }, { "shop", "お店" }, { "dive_front", "潜行の画面に戻る" } };
		for (const K& k : keys) {
			const std::string t = DDKeyText(st, k.id);
			p.Text(k.what, kVpL + 8, y, kInk);
			p.TextRight(t.empty() ? "なし" : t.c_str(), kVpR, y, t.empty() ? kDim : kAccent);
			y += lh;
		}
		p.Text("キー設定で変えられます", kVpL + 8, y, kDim, 0.8f); y += lh;

		// 開発用のキー（開発者モードの時だけ割り当てが返る）
		const K dev[] = { { "debug_crack", "亀裂を出す" }, { "debug_soon", "次の亀裂を早める" },
		                  { "debug_dive", "入る演出" }, { "debug_customer", "客をすぐ来させる" }, { "debug_memory", "携帯メモリに入れる" }, { "debug_money", "お金 +1000" }, { "debug_reset", "セーブを消す" } };
		bool any = false;
		for (const K& k : dev) {
			const std::string t = DDKeyText(st, k.id);
			if (t.empty()) continue;
			if (!any) { y += 6; p.Heading(y, "開発用", nullptr, kDim); any = true; }
			p.Text(k.what, kVpL + 8, y, kDim);
			p.TextRight(t.c_str(), kVpR, y, kDim);
			y += lh;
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
		p.UseBody();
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
				st->storeFadeId = id;   // 保管へしまわれる演出
				CrackView::Sync(st);
				DDSaveGame(st);
				DDLog(L"terminal", L"亀裂を保管した");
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
		case Act::OpenStorage:
			StorageView::Open(st);
			break;
		case Act::ToggleShop:
			ShopView::Toggle(st);
			break;
		case Act::OpenRestock:
			RestockView::Open(st);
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
		if (st->host->surface->GetScreenSize) st->host->surface->GetScreenSize(st->host->host, &sw, &sh);
		if (st->termX < 0 || st->termY < 0 || st->termX > sw - 40 || st->termY > sh - 40) {
			st->termX = (sw - kW) / 2;
			st->termY = (std::max)(0, (sh - kH) / 2);
		}
	}

	bool CursorInTerminal(DDState* st, int& x, int& y) {
		const HostApi* h = st->host;
		if (st->terminalId < 0 || !h->input->GetCursorLocal) return false;
		const bool in = h->input->GetCursorLocal(h->host, st->terminalId, &x, &y) != 0;
		return in && h->surface->IsTopmostAt && h->surface->IsTopmostAt(h->host, st->terminalId);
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
		st->terminalId = h->surface->CreateSurface(h->host, kSurfTerminal, Placement{ Anchor::TopLeft, st->termX, st->termY, kW, kH });
		h->surface->SetDraggable(h->host, st->terminalId, 0);   // 動かすのは上と下の縁だけ（ボタンを押して動かないように）
	}
	h->surface->BringToFront(h->host, st->terminalId);   // 既にある物の奥に隠れないように
	h->time->RequestUpdateAfter(h->host, 0);
}

void Terminal::Close(DDState* st) {
	if (st->terminalId < 0) return;
	st->host->surface->DestroySurface(st->host->host, st->terminalId);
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
	p.bodyFont = st->fontBody;
	p.headFont = st->fontHead;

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
	case Tab::Shop:     h = DrawShop(p, y0); break;
	case Tab::Archive:  h = DrawArchive(p, y0); break;
	}
	st->termContentH = h;
	DrawScanlines(p);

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
	h->surface->BringToFront(h->host, st->terminalId);
	for (const Hot& hot : Hots()) {
		if (!hot.rc.In(x, y)) continue;
		if (hot.act == Act::Thumb) {
			st->termThumbDragging = true;
			st->termThumbGrabY = y;
			st->termThumbGrabScroll = ScrollOf(st);
		}
		else Do(st, hot);
		h->time->RequestUpdateAfter(h->host, 0);
		return true;
	}
	// 上の縁・一番下の縁を掴んだら動かす
	if (y < kHeadB || y >= kFootT) {
		st->termDragging = true;
		st->termGrabX = x;
		st->termGrabY = y;
		h->time->RequestUpdateAfter(h->host, 0);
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
	if (h->input->GetWheel && CursorInTerminal(st, cx, cy)) {
		const int notches = h->input->GetWheel(h->host);
		if (notches != 0) ScrollBy(st, -notches * kScrollStep);
	}

	if (st->termThumbDragging) {
		int x = 0, y = 0;
		h->input->GetCursorLocal(h->host, st->terminalId, &x, &y);
		const Rc tr = TrackRc();
		const Rc th = ThumbRc(st);
		const int room = (std::max)(1, (tr.b - tr.t) - (th.b - th.t));
		ScrollOf(st) = st->termThumbGrabScroll;
		ScrollBy(st, (y - st->termThumbGrabY) * MaxScroll(st) / room);
		return true;
	}
	if (!st->termDragging) return false;
	int x = 0, y = 0;
	h->input->GetCursorLocal(h->host, st->terminalId, &x, &y);   // 外にいても座標は返る
	const int nx = st->termX + (x - st->termGrabX), ny = st->termY + (y - st->termGrabY);
	if (nx != st->termX || ny != st->termY) {
		st->termX = nx;
		st->termY = ny;
		h->surface->MoveSurface(h->host, st->terminalId, Placement{ Anchor::TopLeft, nx, ny, kW, kH });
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
