#include "Terminal.h"
#include <cstdio>

namespace {
	std::string FormatHms(int64_t ms) {
		if (ms < 0) ms = 0;
		const long long sec = ms / 1000;
		char buf[48];
		snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld", sec / 3600, (sec / 60) % 60, sec % 60);
		return buf;
	}
	std::string KeyHint(const DDState* st, const char* id) {
		const std::string k = DDKeyText(st, id);
		return k.empty() ? std::string() : "（" + k + "）";
	}
}

bool Terminal::IsOpen(const DDState* st) { return st->terminalId >= 0; }

void Terminal::Toggle(DDState* st) {
	const HostApi* h = st->host;
	if (st->terminalId >= 0) {
		h->DestroySurface(h->host, st->terminalId);
		st->terminalId = -1;
		return;
	}
	st->terminalId = h->CreateSurface(h->host, kSurfTerminal, Placement{ Anchor::Center, 0, 0, 560, 340 });
	h->BringToFront(h->host, st->terminalId);   // 既にある物の奥に隠れないように
}

void Terminal::Draw(DDState* st, const DrawContext* dc) {
	RECT full = { 0, 0, dc->width, dc->height };
	dc->FillRect(dc->impl, full, 0.03f, 0.05f, 0.07f, 0.95f);
	RECT bar = { 0, 0, dc->width, 30 };
	dc->FillRect(dc->impl, bar, 0.10f, 0.25f, 0.30f, 1.0f);

	const int lh = (dc->TextHeight ? dc->TextHeight(dc->impl) : 20) + 6;
	dc->DrawText(dc->impl, "DataDiver 端末（仮）", 12, 6);
	int y = 40;
	char line[200];

	snprintf(line, sizeof(line), "所持金：%d", st->game.money);
	dc->DrawText(dc->impl, line, 16, y); y += lh;

	snprintf(line, sizeof(line), "起動時間：%s", FormatHms(st->game.playMs).c_str());
	dc->DrawText(dc->impl, line, 16, y); y += lh;

	// 亀裂：数と上限、次に生まれるまで。満杯なら入れ替わることを知らせる（通知は出さない方針）
	const CrackState& cs = st->game.cracks;
	const int active = CrackSystem::ActiveCount(cs);
	const int slots = (int)cs.slots.size();
	snprintf(line, sizeof(line), "亀裂：%d / %d　次まで %s%s", active, slots,
		FormatHms(cs.nextSpawnMs - st->game.playMs).c_str(),
		(active >= slots && slots > 0) ? "　満杯：次は一番古い亀裂と入れ替わる" : "");
	dc->DrawText(dc->impl, line, 16, y); y += lh;

	// 取り置き（入る画面は端末の亀裂の画面で作る。今は数だけ）
	{
		int kept = 0;
		for (const Crack& c : cs.reserve) if (c.active) ++kept;
		snprintf(line, sizeof(line), "取り置き：%d / %d", kept, (int)cs.reserve.size());
		dc->DrawText(dc->impl, line, 16, y); y += lh;
	}

	// 倉庫：合計と、種類ごとの個数（入りきらない分は「…」）
	{
		snprintf(line, sizeof(line), "倉庫：%d 個（基準の値段の合計 %lld）",
			Inventory::Total(st->game.stash), Inventory::Worth(st->game.stash, st->items));
		dc->DrawText(dc->impl, line, 16, y); y += lh;
		std::string list = "　";
		for (const ItemStack& it : st->game.stash) {
			const ItemDef* def = st->items.Find(it.id);
			char one[64];
			snprintf(one, sizeof(one), "%s★%d×%d　", def ? def->name.c_str() : it.id.c_str(), it.rarity, it.count);
			if (dc->TextWidth && dc->TextWidth(dc->impl, (list + one).c_str()) > dc->width - 40) { list += "…"; break; }
			list += one;
		}
		if (!st->game.stash.empty()) { dc->DrawText(dc->impl, list.c_str(), 16, y); y += lh; }
	}

	snprintf(line, sizeof(line), "デスクトップ表示：%s%s　亀裂の表示：%s%s",
		st->settings.desktopVisible ? "オン" : "オフ", KeyHint(st, "desktop").c_str(),
		st->settings.cracksVisible ? "オン" : "オフ", KeyHint(st, "cracks").c_str());
	dc->DrawText(dc->impl, line, 16, y); y += lh;

	if (!st->notice.empty()) { dc->DrawText(dc->impl, st->notice.c_str(), 16, y); y += lh; }

	// 開発用のキー（開発者モードの時だけ割り当てが返る）
	const std::string kReset = DDKeyText(st, "debug_reset");
	const std::string kMoney = DDKeyText(st, "debug_money");
	const std::string kCrack = DDKeyText(st, "debug_crack");
	const std::string kSoon  = DDKeyText(st, "debug_soon");
	if (!kReset.empty() || !kMoney.empty() || !kCrack.empty()) {
		snprintf(line, sizeof(line), "開発：消す %s／お金 %s／亀裂 %s／次を3秒後 %s",
			kReset.c_str(), kMoney.c_str(), kCrack.c_str(), kSoon.c_str());
		dc->DrawText(dc->impl, line, 16, dc->height - 2 * lh);
	}

	const std::string kTerm = DDKeyText(st, "terminal");
	snprintf(line, sizeof(line), "閉じる：%s", kTerm.empty() ? "（キー未設定）" : kTerm.c_str());
	dc->DrawText(dc->impl, line, 16, dc->height - lh);
}
