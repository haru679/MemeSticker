#include "Library.h"
#include "Display.h"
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
	if (st->editSticker < 0) {   // 直している時は「画像を替える」なので、名前はそのまま
		st->nameField.text = BaseName(st->pickedPath);   // 前のが残っていると取り違える
		st->nameField.caret = st->nameField.text.size();
	}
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
	if (st->editSticker == si) CancelEditSticker(st);
	RemoveDirTree(StickerDir(st, s));
	s.removed = true;
	st->selSticker = -1;
	st->message = "消しました：" + s.name;
}

// 上の欄を、何も選んでいない「新しく作る」形に戻す
static void ClearCreateFields(StickerState* st) {
	st->editSticker = -1;
	st->pickedPath.clear();
	st->pickedW = st->pickedH = 0;
	st->nameField.text.clear();
	st->nameField.caret = 0;
	st->scaleField.text = "1.0";
	st->actionField.text.clear();
	st->clickDrop.selected = kClickNone;
}

void BeginEditSticker(StickerState* st, int si) {
	if (si < 0 || si >= (int)st->stickers.size()) return;
	const Sticker& s = st->stickers[si];
	if (s.removed || !s.owner.empty()) { st->message = "直せるのは自分のステッカーだけです"; return; }
	ClearCreateFields(st);   // 直していた物があれば捨てる
	st->editSticker = si;
	st->pickedW = s.srcW;
	st->pickedH = s.srcH;
	st->scaleField.text = FormatScale(s.scale);
	st->nameField.text = s.name;
	st->nameField.caret = st->nameField.text.size();
	st->clickDrop.selected = s.action.empty() ? kClickNone : kClickOpen;
	st->actionField.text = s.action;
	st->message = "「" + s.name + "」を上の欄で直せます";
}

void CancelEditSticker(StickerState* st) {
	ClearCreateFields(st);
}

// 直した物を、出ている貼った物に当て直す（画像を読み直し、大きさを合わせる）
static void RefreshShownSticker(StickerState* st, int si) {
	Sticker& s = st->stickers[si];
	s.tex = 0;
	s.texLoading = false;
	s.frameCount = 1;
	s.delays.clear();
	for (Layout& L : st->layouts) {
		for (Item& it : L.items) {
			if (it.sticker != si || !it.hostId) continue;
			EnsureTexture(st, s);
			SyncItem(st, it);
			ApplySize(st, it);
			if (st->host->surface->MoveSurface) st->host->surface->MoveSurface(st->host->host, it.hostId, it.pl);
		}
	}
	if (st->host->time->RequestRedraw) st->host->time->RequestRedraw(st->host->host);
}

void SaveEditedSticker(StickerState* st) {
	const int si = st->editSticker;
	if (si < 0 || si >= (int)st->stickers.size() || st->stickers[si].removed) { CancelEditSticker(st); return; }
	Sticker& s = st->stickers[si];
	std::string name = Trim(st->nameField.text);
	if (name.empty()) name = s.name;
	const int same = FindSticker(st, "", name);
	if (same >= 0 && same != si) { st->message = "同じ名前があります"; return; }
	float scale = s.scale;
	if (!ParseScale(st->scaleField.text, scale)) { st->message = "倍率が読めません"; return; }
	const bool renamed = name != s.name;
	if (renamed && st->editLayout >= 0) { st->message = "レイアウトの編集を終えてから、名前を変えてください"; return; }

	// 名前はフォルダの名前で、レイアウトの中でもこの名前で引く。変えたら両方を書き直す
	if (renamed) {
		for (Layout& L : st->layouts) EnsureParsed(st, L);   // まだ読んでいないレイアウトも書き直せるように
		const std::string from = StickerDir(st, s);
		const std::string to = StickersRoot(st) + "\\" + name;
		if (!MoveDir(from, to)) { st->message = "名前を変えられませんでした（フォルダを開いていないか確かめてください）"; return; }
		s.name = name;
	}
	const std::string dir = StickerDir(st, s);

	// 画像を替える時は、前と違うファイル名にする（基盤は同じパスの画像を読み直さないため）
	if (!st->pickedPath.empty()) {
		const std::string ext = ExtOf(st->pickedPath);
		std::string image = s.name + ext;
		for (int n = 2; image == s.image || Exists(dir + "\\" + image); ++n) image = s.name + "_" + std::to_string(n) + ext;
		if (!CopyFileBytes(st->pickedPath, dir + "\\" + image)) { st->message = "画像を写せませんでした"; return; }
		DeleteFileW(ToWide(dir + "\\" + s.image).c_str());
		s.image = image;
		s.srcW = st->pickedW;
		s.srcH = st->pickedH;
	}
	s.scale = scale;
	s.action = st->clickDrop.selected == kClickOpen ? Trim(st->actionField.text) : std::string();
	WriteStickerJson(dir, s, s.name, s.imported);

	if (renamed)
		for (Layout& L : st->layouts)
			if (!L.draft) for (const Item& it : L.items) if (it.sticker == si) { SaveLayout(st, L); break; }
	RefreshShownSticker(st, si);

	st->selSticker = si;
	st->message = "保存しました：" + s.name;
	ClearCreateFields(st);
}
