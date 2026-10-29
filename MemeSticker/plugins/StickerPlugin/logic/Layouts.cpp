#include "Layouts.h"
#include "../platform/FileUtil.h"
#include "../store/StickerStore.h"
#include "Display.h"
#include "Editing.h"
#include "Json.h"
#include <shellapi.h>     // ShellExecuteW（開く・フォルダを開く）

// 最近使った物の先頭へ
static void TouchRecent(StickerState* st, const std::string& name) {
	auto& r = st->recent;
	for (size_t i = 0; i < r.size(); ++i) if (r[i] == name) { r.erase(r.begin() + i); break; }
	r.insert(r.begin(), name);
	if ((int)r.size() > kRecentMax) r.resize(kRecentMax);
}

// 出す・隠すの設定を変える。出す時は、初めてなら中身を読み、読んであれば保存した位置へ戻す
//（隠している間も読んだ物は残すので、読み直さない）。サーフェスの出し入れは SyncVisibility で
void SetShown(StickerState* st, Layout& L, bool on) {
	if (L.draft || L.shown == on) return;
	L.shown = on;
	if (!on) return;
	if (!EnsureParsed(st, L)) { L.shown = false; st->message = "レイアウトを読めませんでした：" + L.name; return; }
	bool onScreen = false;
	for (const Item& it : L.items) if (it.hostId) { onScreen = true; break; }
	if (!onScreen && !IsEditing(st, L)) L.items = L.saved;   // 動かした位置などを、保存した状態に戻す
	TouchRecent(st, L.name);
}

Layout* ManagerSelected(StickerState* st) {
	const int i = st->selLayout;
	return (i >= 0 && i < (int)st->layouts.size()) ? &st->layouts[i] : nullptr;
}

void ToggleShown(StickerState* st, int index) {
	if (index < 0 || index >= (int)st->layouts.size()) return;
	Layout& L = st->layouts[index];
	if (L.draft) { st->message = "名前を決めて保存すると、出せるようになります"; return; }
	SetShown(st, L, !L.shown);
	SyncVisibility(st);
	SaveState(st);
}

void SetLayerMode(StickerState* st, int mode) {
	Layout* L = ManagerSelected(st);
	if (!L) { st->message = "レイアウトを選んでください"; return; }
	if (mode < 0 || mode > 2 || L->layerMode == mode) return;
	L->layerMode = mode;
	ReapplyLayout(st, *L);
	SaveState(st);       // 表示の設定なので、レイアウトの中身（編集中の変更）は保存しない
}

// レイアウトの並び（＝重なり順。後ろほど手前）を動かす。選んでいる物・編集中の物は付いていく
void MoveLayoutOrder(StickerState* st, int from, int to) {
	const int n = (int)st->layouts.size();
	if (from == to || from < 0 || to < 0 || from >= n || to >= n) return;
	auto follow = [&](int& i) {
		if (i == from) i = to;
		else if (from < i && i <= to) --i;
		else if (to <= i && i < from) ++i;
	};
	UiMoveItem(st->layouts, from, to);
	follow(st->selLayout);
	follow(st->editLayout);
	ApplyOrderAll(st);
	SaveState(st);
}

void DeleteLayout(StickerState* st) {
	const int i = st->selLayout;
	if (i < 0 || i >= (int)st->layouts.size()) { st->message = "レイアウトを選んでください"; return; }
	Layout& L0 = st->layouts[i];
	const std::string label = L0.draft ? std::string("（名前未定）") : L0.name;
	if (!ArmOrFire(st, st->btnDelLayout, st->managerHostId)) {
		st->message = "もう一度押すと「" + label + "」を消します";
		return;
	}
	if (st->editLayout == i) EndEdit(st);
	Layout& L = st->layouts[i];
	for (Item& it : L.items) HideItem(st, it);
	if (!L.draft) {
		if (L.legacy) DeleteFileW(ToWide(LayoutsRoot(st) + "\\" + L.name + ".json").c_str());
		else RemoveDirTree(LayoutDir(st, L.name));
		for (Sticker& s : st->stickers) if (s.owner == L.name) s.removed = true;   // 同梱の物も一緒に消える
	}
	for (size_t r = 0; r < st->recent.size(); ++r)
		if (st->recent[r] == L.name) { st->recent.erase(st->recent.begin() + r); break; }
	st->layouts.erase(st->layouts.begin() + i);
	if (st->editLayout > i) --st->editLayout;
	st->selLayout = -1;
	SaveState(st);
	st->message = "消しました：" + label;
}

// レイアウトをステッカーごと取り込む。layouts/<名前>/ に置き、同梱の物は stickers/ に入れる。
// 一番手前（並びの最後）に入る
void ImportLayout(StickerState* st) {
	char path[1024] = {};
	if (!st->host->system->OpenFileDialog) return;
	if (!st->host->system->OpenFileDialog(st->host->host, "レイアウト|layout.json", path, sizeof(path))) return;
	const std::string src = DirOf(path);
	std::string text;
	Json j;
	if (!ReadTextFile(std::string(path), text) || !j.Parse(text)) { st->message = "レイアウトを読めませんでした"; return; }

	std::string base = Trim(j.GetString("name", BaseName(src)));
	if (base.empty()) base = "imported";
	const std::string name = UniqueLayoutName(st, base);
	MakeDir(LayoutsRoot(st));
	const std::string dst = LayoutDir(st, name);
	MakeDir(dst);
	if (Exists(src + "\\stickers")) CopyDirTree(src + "\\stickers", dst + "\\stickers");

	Layout L;
	L.name = name;
	L.imported = true;
	L.edit = KeyIndex(j.GetString("edit", "position"), kEditRuleKey, 2, kEditPosition);
	LoadStickersIn(st, dst + "\\stickers", name);
	ParseItems(st, j, L);            // 書き出された物は、全部が同梱（bundle）になっている
	st->layouts.push_back(L);
	SaveLayout(st, st->layouts.back());   // 受け取った印を付けて、自分の形で書き直す
	SaveState(st);
	st->selLayout = (int)st->layouts.size() - 1;
	st->message = std::string("取り込みました：") + name
		+ (L.edit == kEditFree ? "（自由に使える）" : "（使うだけ）");
}

// 書き出す前の確認。書き出せるなら true
bool CanExport(StickerState* st) {
	Layout* L = ManagerSelected(st);
	if (!L) { st->message = "レイアウトを選んでください"; return false; }
	if (!EnsureParsed(st, *L)) { st->message = "レイアウトを読めませんでした"; return false; }
	if (L->draft || L->dirty) { st->message = "保存してから書き出してください"; return false; }
	if (PositionOnly(*L)) { st->message = "「使うだけ」で受け取ったレイアウトは書き出せません"; return false; }
	if (L->items.empty()) { st->message = "何も貼っていないレイアウトです"; return false; }
	return true;
}

// exports/<名前>/ に layout.json と、使っているステッカー（stickers/<名前>/）を置き、フォルダを開く。
// 受け取った人は、これを丸ごと渡されて「インポート」で取り込む
void ExportLayout(StickerState* st, int rule) {
	Layout* L = ManagerSelected(st);
	if (!L) return;
	for (Item& it : L->items) SyncItem(st, it);

	MakeDir(ExportsRoot(st));
	const std::string dst = ExportsRoot(st) + "\\" + L->name;
	if (Exists(dst)) RemoveDirTree(dst);   // 前に書き出した物は置き換える
	MakeDir(dst);
	MakeDir(dst + "\\stickers");

	// 使っているステッカー（重複なし）と、書き出し先での名前。
	// 同梱の物と自分の物で名前が被った時だけ、後の方に番号を付ける
	std::vector<int> used;
	std::vector<std::string> outNames;
	std::vector<std::string> names;
	for (const Item& it : L->items) {
		int k = -1;
		for (size_t u = 0; u < used.size(); ++u) if (used[u] == it.sticker) { k = (int)u; break; }
		if (k < 0) {
			const Sticker& s = st->stickers[it.sticker];
			std::string out = s.name;
			for (int n = 2; ; ++n) {
				bool clash = false;
				for (const std::string& o : outNames) if (o == out) { clash = true; break; }
				if (!clash) break;
				out = s.name + "_" + std::to_string(n);
			}
			const std::string sdir = dst + "\\stickers\\" + out;
			MakeDir(sdir);
			CopyFileBytes(StickerDir(st, s) + "\\" + s.image, sdir + "\\" + s.image);
			WriteStickerJson(sdir, s, out, false);
			used.push_back(it.sticker);
			outNames.push_back(out);
			k = (int)used.size() - 1;
		}
		names.push_back(outNames[(size_t)k]);
	}
	const std::vector<bool> bundled(L->items.size(), true);
	if (!WriteLayoutJson(dst + "\\layout.json", L->name, false, rule, L->items, names, bundled)) {
		st->message = "書き出せませんでした";
		return;
	}
	ShellExecuteW(nullptr, L"open", ToWide(dst).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
	st->message = "書き出しました：exports\\" + L->name
		+ (rule == kEditFree ? "（自由に使える）" : "（使うだけ）");
}
