#include "Library.h"
#include "../platform/FileUtil.h"
#include "../store/StickerStore.h"
#include <shellapi.h>     // ShellExecuteW（開く・フォルダを開く）

static ActionRule RuleFor(const Sticker& s) {
	const bool mine = s.owner.empty() && !s.imported;
	return mine ? ActionRule{ true, true } : ActionRule{ true, false };
}

static bool IsWebUrl(const std::string& a) {
	return StartsWithNoCase(a, "http://") || StartsWithNoCase(a, "https://");
}

void RunAction(StickerState* st, const Sticker& s) {
	if (s.action.empty()) return;
	const ActionRule r = RuleFor(s);
	if (IsWebUrl(s.action) ? !r.web : !r.local) {
		st->message = "他の人が作ったステッカーなので、Webページ以外は開きません";
		return;
	}
	const HINSTANCE h = ShellExecuteW(nullptr, L"open", ToWide(s.action).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
	if ((INT_PTR)h <= 32) st->message = "開けませんでした：" + s.action;
}

void PickImage(StickerState* st) {
	char path[1024] = {};
	if (!st->host->system->OpenFileDialog) return;
	if (!st->host->system->OpenFileDialog(st->host->host, "画像|*.png;*.jpg;*.jpeg;*.gif;*.bmp", path, sizeof(path))) return;
	st->pickedPath = path;
	st->nameField.text = BaseName(st->pickedPath);   // 前のが残っていると取り違える
	st->nameField.caret = st->nameField.text.size();
	st->pickedW = st->pickedH = 0;
	if (st->host->asset->GetImageFileInfo)
		st->host->asset->GetImageFileInfo(st->host->host, st->pickedPath.c_str(), &st->pickedW, &st->pickedH);
	st->message = st->pickedW > 0 ? "読み込みました" : "画像を読めませんでした";
}

void BrowseAction(StickerState* st) {
	char path[1024] = {};
	if (!st->host->system->OpenFileDialog) return;
	if (!st->host->system->OpenFileDialog(st->host->host, "すべて|*.*", path, sizeof(path))) return;
	st->actionField.text = path;
	st->actionField.caret = st->actionField.text.size();
}

void CreateSticker(StickerState* st) {
	if (st->pickedPath.empty()) { st->message = "画像が選ばれていません"; return; }
	std::string name = Trim(st->nameField.text);
	if (name.empty()) name = BaseName(st->pickedPath);
	if (name.empty()) { st->message = "名前がありません"; return; }
	if (FindSticker(st, "", name) >= 0) { st->message = "同じ名前があります"; return; }
	float scale = 1.0f;
	if (!ParseScale(st->scaleField.text, scale)) scale = 1.0f;

	const std::string dir = StickersRoot(st) + "\\" + name;
	MakeDir(StickersRoot(st));
	MakeDir(dir);
	// 画像は元の解像度のまま写す。縮めて保存すると作り直すたびに劣化するため。
	Sticker s;
	s.name = name;
	s.image = name + ExtOf(st->pickedPath);
	s.scale = scale;
	s.srcW = st->pickedW;
	s.srcH = st->pickedH;
	s.action = st->clickDrop.selected == kClickOpen ? Trim(st->actionField.text) : std::string();
	FILETIME now{};
	GetSystemTimeAsFileTime(&now);
	s.created = ((long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
	if (!CopyFileBytes(st->pickedPath, dir + "\\" + s.image)) { st->message = "画像を写せませんでした"; return; }
	WriteStickerJson(dir, s, name, false);
	st->stickers.push_back(s);
	st->selSticker = (int)st->stickers.size() - 1;

	st->pickedPath.clear();
	st->pickedW = st->pickedH = 0;
	st->nameField.text.clear();
	st->actionField.text.clear();
	st->clickDrop.selected = kClickNone;
	st->message = "作りました：" + name;
}

// 自分のステッカー（削除済みを除く）の添字の並び。一覧の行と対応させる
std::vector<int> OwnStickers(StickerState* st) {
	std::vector<int> out;
	for (size_t i = 0; i < st->stickers.size(); ++i)
		if (!st->stickers[i].removed && st->stickers[i].owner.empty()) out.push_back((int)i);
	return out;
}

// ステッカー単体の取り込み。自分の stickers/ に混ぜる（他の人の物として印を付ける）
void ImportSticker(StickerState* st) {
	char path[1024] = {};
	if (!st->host->system->OpenFileDialog) return;
	if (!st->host->system->OpenFileDialog(st->host->host, "ステッカー|sticker.json", path, sizeof(path))) return;
	const std::string src = DirOf(path);
	const std::string name = BaseName(src);
	if (FindSticker(st, "", name) >= 0) { st->message = "同じ名前があります（既にある方を使います）"; return; }
	const std::string dst = StickersRoot(st) + "\\" + name;
	MakeDir(StickersRoot(st));
	CopyDirTree(src, dst);
	if (!LoadStickerFrom(st, dst, "")) { st->message = "取り込めませんでした"; return; }
	Sticker& s = st->stickers.back();
	s.imported = true;
	WriteStickerJson(dst, s, s.name, true);
	st->message = "取り込みました：" + name;
}

void DeleteSticker(StickerState* st) {
	const int si = st->selSticker;
	if (si < 0 || si >= (int)st->stickers.size() || st->stickers[si].removed || !st->stickers[si].owner.empty()) {
		st->message = "消すステッカーを選んでください";
		return;
	}
	for (Layout& L : st->layouts) EnsureParsed(st, L);   // まだ読んでいないレイアウトも使っているか見る
	for (const Layout& L : st->layouts)
		for (const Item& it : L.items)
			if (it.sticker == si) {
				st->message = "使っているレイアウトがあります：" + (L.draft ? std::string("（名前未定）") : L.name);
				return;
			}
	if (!ArmOrFire(st, st->btnDeleteSticker, st->editorHostId)) {
		st->message = "もう一度押すと「" + st->stickers[si].name + "」を消します";
		return;
	}
	Sticker& s = st->stickers[si];
	RemoveDirTree(StickerDir(st, s));
	s.removed = true;
	st->selSticker = -1;
	st->message = "消しました：" + s.name;
}
