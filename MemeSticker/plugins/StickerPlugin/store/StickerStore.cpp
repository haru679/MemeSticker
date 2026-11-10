#include "StickerStore.h"
#include "../platform/FileUtil.h"
#include "../logic/Display.h"
#include "JsonWriter.h"
#include "Json.h"
#include <cstdio>

std::string StickersRoot(StickerState* st) { return st->dir + "\\stickers"; }

std::string LayoutsRoot(StickerState* st) { return st->dir + "\\layouts"; }

std::string ExportsRoot(StickerState* st) { return st->dir + "\\exports"; }

std::string LayoutDir(StickerState* st, const std::string& name) { return LayoutsRoot(st) + "\\" + name; }

// ステッカーのフォルダ（保存データの置き場所からの相対）
static std::string StickerRelDir(const Sticker& s) {
	return s.owner.empty() ? "stickers\\" + s.name : "layouts\\" + s.owner + "\\stickers\\" + s.name;
}

std::string StickerDir(StickerState* st, const Sticker& s) { return st->dir + "\\" + StickerRelDir(s); }

int FindSticker(StickerState* st, const std::string& owner, const std::string& name) {
	for (size_t i = 0; i < st->stickers.size(); ++i) {
		const Sticker& s = st->stickers[i];
		if (!s.removed && s.owner == owner && s.name == name) return (int)i;
	}
	return -1;
}

bool WriteStickerJson(const std::string& dir, const Sticker& s, const std::string& name, bool markImported) {
	JsonWriter w;
	w.BeginObject();
	w.Str("name", name);
	w.BeginArray("images");
	w.Str(nullptr, s.image);
	w.EndArray();
	w.Num("scale", s.scale);
	w.Int("srcW", s.srcW);
	w.Int("srcH", s.srcH);
	if (!s.action.empty()) w.Str("action", s.action);
	if (markImported) w.Str("origin", "imported");
	w.EndObject();
	return WriteTextFile(dir + "\\sticker.json", w.Result());
}

bool LoadStickerFrom(StickerState* st, const std::string& folder, const std::string& owner) {
	std::string text;
	if (!ReadTextFile(folder + "\\sticker.json", text)) return false;
	Json j;
	if (!j.Parse(text)) return false;

	Sticker s;
	s.name = BaseName(folder);       // フォルダ名が正（中の name とずれていても迷子にしない）
	s.image = j.GetString("images.0", "");
	s.owner = owner;
	s.action = j.GetString("action", "");
	s.imported = j.GetString("origin", "") == "imported";
	s.scale = Clamp(j.GetFloat("scale", 1.0f), kScaleMin, kScaleMax);
	s.srcW = j.GetInt("srcW", 0);
	s.srcH = j.GetInt("srcH", 0);
	s.legacyInteract = j.GetInt("interact", kDraggable);
	WIN32_FILE_ATTRIBUTE_DATA fa{};
	if (GetFileAttributesExW(ToWide(folder).c_str(), GetFileExInfoStandard, &fa))
		s.created = ((long long)fa.ftCreationTime.dwHighDateTime << 32) | fa.ftCreationTime.dwLowDateTime;
	if (s.image.empty() || FindSticker(st, owner, s.name) >= 0) return false;
	st->stickers.push_back(s);
	return true;
}

// root の下のフォルダを全部見る。sticker.json があるものだけをステッカーとして扱う
int LoadStickersIn(StickerState* st, const std::string& root, const std::string& owner) {
	int added = 0;
	for (const std::string& d : SubDirs(root))
		if (LoadStickerFrom(st, root + "\\" + d, owner)) ++added;
	return added;
}

// 読み終えた画像の大きさとコマを受け取る
static void ReadTextureInfo(StickerState* st, Sticker& s) {
	const MsAssetApi* a = st->host->asset;
	if ((s.srcW <= 0 || s.srcH <= 0) && a->GetImageSize)
		a->GetImageSize(st->host->host, s.tex, &s.srcW, &s.srcH);
	if (a->GetImageFrames) {
		int n = 1;
		int buf[kMaxFrames] = {};
		if (a->GetImageFrames(st->host->host, s.tex, &n, buf, kMaxFrames)) {
			s.frameCount = n;
			s.delays.clear();
			const int take = (n < kMaxFrames) ? n : kMaxFrames;
			for (int i = 0; i < take; ++i) s.delays.push_back(buf[i] > 0 ? buf[i] : kFallbackDelayMs);
		}
	}
}

// 読んでいる途中の画像が終わっていれば受け取る。終わっていたら true
static bool TakeTexture(StickerState* st, Sticker& s) {
	const int state = st->host->asset->GetImageState(st->host->host, s.tex);
	if (state == 0) return false;
	s.texLoading = false;
	if (state > 0) ReadTextureInfo(st, s);
	else s.tex = -1;   // 読めなかった。読み直さない
	return true;
}

// 画像は貼る時・一覧に出す時に初めて読む。読むのは基盤の別の作業で、ここはすぐ戻る
//（その場で読むと、起動時に表示中の物を全部読む間、基盤ごとPCの入力まで固まる）。
// 読み終わると基盤が起こしてくれるので、PollTextures で受け取る。二重ロードは基盤が防ぐ
void EnsureTexture(StickerState* st, Sticker& s) {
	if (s.tex != 0) return;
	const MsAssetApi* a = st->host->asset;
	// 基盤は相対パスをプラグインのフォルダから引くので、保存データの置き場所の物は絶対パスで渡す
	const std::string path = StickerDir(st, s) + "\\" + s.image;
	if (a->LoadImageAsync && a->GetImageState) {
		s.tex = a->LoadImageAsync(st->host->host, path.c_str());
		if (s.tex <= 0) { s.tex = -1; return; }
		// 大きさはヘッダだけ読んで先に決める（貼る大きさが、読み終わるのを待たずに決まる）
		if ((s.srcW <= 0 || s.srcH <= 0) && a->GetImageFileInfo)
			a->GetImageFileInfo(st->host->host, path.c_str(), &s.srcW, &s.srcH);
		s.texLoading = true;
		TakeTexture(st, s);   // もう読んである画像なら、ここで受け取れる
		return;
	}
	if (!a->LoadImage) return;
	s.tex = a->LoadImage(st->host->host, path.c_str());
	if (s.tex > 0) ReadTextureInfo(st, s);
	else s.tex = -1;   // 読めなかった。毎フレーム読み直さない
}

// 読んでいる途中の画像を見て、終わった物を受け取る。1枚でも受け取ったら true（描き直しが要る）
bool PollTextures(StickerState* st) {
	bool changed = false;
	for (Sticker& s : st->stickers)
		if (s.texLoading && TakeTexture(st, s)) changed = true;
	return changed;
}

// 表示サイズ ＝ 元解像度 × ステッカーの倍率 × 貼った1枚の倍率
void ApplySize(StickerState* st, Item& it) {
	Sticker& s = st->stickers[it.sticker];
	if (s.srcW <= 0 || s.srcH <= 0) EnsureTexture(st, s);   // 大きさが分からない時だけ読む
	const float k = s.scale * it.scale;
	it.pl.w = (int)(s.srcW * k);
	it.pl.h = (int)(s.srcH * k);
	if (it.pl.w < 1) it.pl.w = 1;
	if (it.pl.h < 1) it.pl.h = 1;
}

// 表示の設定（どれを出すか・層の扱い・並び＝重なり順）。レイアウトの中身とは別に持つ
void SaveState(StickerState* st) {
	JsonWriter w;
	w.BeginObject();
	w.Int("version", 2);
	w.Str("preset", st->activePreset);
	w.BeginArray("layouts");
	for (const Layout& L : st->layouts) {
		if (L.draft) continue;
		w.BeginObject();
		w.Str("name", L.name);
		w.Bool("shown", L.shown);
		w.Str("layer", kLayerModeKey[L.layerMode]);
		w.EndObject();
	}
	w.EndArray();
	w.BeginArray("recent");
	for (const std::string& n : st->recent) w.Str(nullptr, n);
	w.EndArray();
	w.EndObject();
	WriteTextFile(st->dir + "\\state.json", w.Result());
}

void SavePresets(StickerState* st) {
	JsonWriter w;
	w.BeginObject();
	w.BeginArray("presets");
	for (const Preset& p : st->presets) {
		w.BeginObject();
		w.Str("name", p.name);
		w.Int("hk", p.hk);
		w.BeginArray("layouts");
		for (const PresetEntry& e : p.layouts) {
			w.BeginObject();
			w.Str("name", e.name);
			w.Str("layer", kLayerModeKey[e.layerMode]);
			w.EndObject();
		}
		w.EndArray();
		w.EndObject();
	}
	w.EndArray();
	w.EndObject();
	WriteTextFile(st->dir + "\\presets.json", w.Result());
}

// layout.json を書く。names[i]・bundled[i] は items[i] のステッカーの名前と、同梱の物か
bool WriteLayoutJson(const std::string& path, const std::string& name, bool imported, int edit,
	const std::vector<Item>& items, const std::vector<std::string>& names, const std::vector<bool>& bundled) {
	JsonWriter w;
	w.BeginObject();
	w.Int("version", 3);
	w.Str("name", name);
	if (imported) w.Bool("imported", true);
	w.Str("edit", kEditRuleKey[edit]);
	w.BeginArray("items");
	for (size_t i = 0; i < items.size(); ++i) {
		const Item& it = items[i];
		w.BeginObject();
		w.Str("sticker", names[i]);
		if (bundled[i]) w.Bool("bundle", true);
		w.Str("anchor", kAnchorKey[AnchorIndex(it.pl.anchor)]);
		w.Int("x", it.pl.offX);
		w.Int("y", it.pl.offY);
		w.Num("scale", it.scale);
		w.Str("interact", kInteractKey[it.interact]);
		w.Str("layer", it.layer == MS_LAYER_DESKTOP ? "desktop" : "overlay");
		w.EndObject();
	}
	w.EndArray();
	w.EndObject();
	return WriteTextFile(path, w.Result());
}

// 今の中身を「保存してある状態」として控える（サーフェスの番号などの表示中の物は持たない）
static void SnapshotSaved(Layout& L) {
	L.saved = L.items;
	for (Item& it : L.saved) { it.hostId = 0; it.localId = 0; it.elapsedMs = 0.0; }
}

bool SaveLayout(StickerState* st, Layout& L) {
	if (L.name.empty()) return false;
	for (Item& it : L.items) SyncItem(st, it);
	MakeDir(LayoutsRoot(st));
	MakeDir(LayoutDir(st, L.name));

	std::vector<std::string> names;
	std::vector<bool> bundled;
	for (const Item& it : L.items) {
		const Sticker& s = st->stickers[it.sticker];
		names.push_back(s.name);
		bundled.push_back(!s.owner.empty());
	}
	if (!WriteLayoutJson(LayoutDir(st, L.name) + "\\layout.json", L.name, L.imported, L.edit, L.items, names, bundled))
		return false;

	// 古い形のファイルは新しい形へ移したので消す
	if (L.legacy) {
		DeleteFileW(ToWide(LayoutsRoot(st) + "\\" + L.name + ".json").c_str());
		L.legacy = false;
	}
	L.dirty = false;
	L.draft = false;
	L.parsed = true;
	SnapshotSaved(L);
	return true;
}

// layout.json（version 2・3）の items を読む。
//   bundle が true の物は同梱（持ち主＝このレイアウト）、それ以外は自分の stickers/ から引く。
//   version 2 の受け取った物は、全部同梱（以前は imported/ の中で完結していたため）
void ParseItems(StickerState* st, const Json& j, Layout& L) {
	const bool oldImported = L.imported && j.GetInt("version", 2) < 3;
	const int n = j.ArrayCount("items");
	for (int i = 0; i < n; ++i) {
		char key[64];
		sprintf_s(key, "items.%d.", i);
		const std::string b = key;
		const bool bundle = j.GetBool(b + "bundle", oldImported);
		Item it;
		it.sticker = FindSticker(st, bundle ? L.name : std::string(), j.GetString(b + "sticker", ""));
		if (it.sticker < 0) continue;   // 消えたステッカーは飛ばす
		it.pl.anchor = AnchorFromKey(j.GetString(b + "anchor", "TopLeft"));
		it.pl.offX = j.GetInt(b + "x", 0);
		it.pl.offY = j.GetInt(b + "y", 0);
		it.scale = Clamp(j.GetFloat(b + "scale", 1.0f), kScaleMin, kScaleMax);
		it.interact = KeyIndex(j.GetString(b + "interact", "click"), kInteractKey, 3, kClickOnly);
		it.layer = (j.GetString(b + "layer", "overlay") == "desktop") ? MS_LAYER_DESKTOP : MS_LAYER_OVERLAY;
		ApplySize(st, it);
		L.items.push_back(it);
	}
}

// 古い形（layouts/<名前>.json：sticker, x, y, scale だけ）。左上基準・手前・触り方はステッカーの旧設定
static void ParseItemsV1(StickerState* st, const Json& j, Layout& L) {
	const int n = j.ArrayCount("placed");
	for (int i = 0; i < n; ++i) {
		char key[64];
		sprintf_s(key, "placed.%d.", i);
		const std::string b = key;
		Item it;
		it.sticker = FindSticker(st, "", j.GetString(b + "sticker", ""));
		if (it.sticker < 0) continue;
		it.pl.anchor = Anchor::TopLeft;
		it.pl.offX = j.GetInt(b + "x", 0);
		it.pl.offY = j.GetInt(b + "y", 0);
		it.scale = Clamp(j.GetFloat(b + "scale", 1.0f), kScaleMin, kScaleMax);
		it.interact = st->stickers[it.sticker].legacyInteract;
		it.layer = MS_LAYER_OVERLAY;
		ApplySize(st, it);
		L.items.push_back(it);
	}
}

int FindLayout(StickerState* st, const std::string& name) {
	for (size_t i = 0; i < st->layouts.size(); ++i)
		if (!st->layouts[i].draft && st->layouts[i].name == name) return (int)i;
	return -1;
}

// layouts/<名前>/layout.json の決まりだけを読む（中身は EnsureParsed で、使う時に読む）。
// forceImported は以前の imported/ から移した物
static bool ReadLayoutHeader(StickerState* st, const std::string& name, bool forceImported, Layout& out) {
	std::string text;
	Json j;
	if (!ReadTextFile(LayoutDir(st, name) + "\\layout.json", text) || !j.Parse(text)) return false;
	out = Layout();
	out.name = name;
	out.imported = forceImported || j.GetBool("imported", false);
	// 受け取った物で、作者の決まりが書いていなければ「位置だけ」（以前の取り込みの扱い）
	out.edit = KeyIndex(j.GetString("edit", out.imported ? "position" : "free"), kEditRuleKey, 2, kEditPosition);
	out.layerMode = LayerModeFromKey(j.GetString("layer", "default"));   // 以前は layout.json に持っていた
	return true;
}

// 中身（貼った物と、同梱のステッカー）を読む。読んであれば何もしない。画像は出す時に読む
bool EnsureParsed(StickerState* st, Layout& L) {
	if (L.parsed || L.draft) return true;
	std::string text;
	Json j;
	const std::string path = L.legacy ? LayoutsRoot(st) + "\\" + L.name + ".json"
	                                  : LayoutDir(st, L.name) + "\\layout.json";
	if (!ReadTextFile(path, text) || !j.Parse(text)) return false;
	L.items.clear();
	if (L.legacy) ParseItemsV1(st, j, L);
	else {
		if (L.imported) LoadStickersIn(st, LayoutDir(st, L.name) + "\\stickers", L.name);
		ParseItems(st, j, L);
	}
	SnapshotSaved(L);
	L.parsed = true;
	return true;
}

// 中身の画像を、先に読んでおく列に積む
void QueueWarm(StickerState* st, const Layout& L) {
	for (const Item& it : L.items) st->warmQueue.push_back(it.sticker);
}

// 重ならない名前（name, name_2, name_3 ...）。レイアウトの名前とフォルダの両方を見る
std::string UniqueLayoutName(StickerState* st, const std::string& base) {
	std::string name = base;
	for (int n = 2; FindLayout(st, name) >= 0 || Exists(LayoutDir(st, name)); ++n)
		name = base + "_" + std::to_string(n);
	return name;
}

// 以前の取り込み（imported/<名前>/）を layouts/ へ移す。受け取った物の印を付けて書き直す
void MigrateImported(StickerState* st) {
	const std::string root = st->dir + "\\imported";
	const std::vector<std::string> dirs = SubDirs(root);
	if (dirs.empty()) return;
	MakeDir(LayoutsRoot(st));
	for (const std::string& d : dirs) {
		const std::string name = UniqueLayoutName(st, d);
		if (!MoveDir(root + "\\" + d, LayoutDir(st, name))) continue;
		Layout L;
		if (!ReadLayoutHeader(st, name, true, L)) continue;
		st->layouts.push_back(L);
		if (EnsureParsed(st, st->layouts.back())) SaveLayout(st, st->layouts.back());
	}
	RemoveDirectoryW(ToWide(root).c_str());   // 空になっていれば消える
}

void LoadAllLayouts(StickerState* st) {
	// layouts/<名前>/layout.json（新）と layouts/<名前>.json（旧）。
	// 同じ名前が両方あれば新しい形を使うので、フォルダを先に読む
	for (const std::string& d : SubDirs(LayoutsRoot(st))) {
		if (FindLayout(st, d) >= 0) continue;   // 移したばかりの物
		Layout L;
		if (ReadLayoutHeader(st, d, false, L)) st->layouts.push_back(L);
	}
	WIN32_FIND_DATAW fd{};
	HANDLE h = FindFirstFileW(ToWide(LayoutsRoot(st) + "\\*.json").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
			const std::string f = ToUtf8(fd.cFileName);
			if (FindLayout(st, BaseName(f)) >= 0) continue;
			Layout L;
			L.name = BaseName(f);
			L.legacy = true;          // 中身は使う時に読む
			st->layouts.push_back(L);
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
}

// 前回の表示の設定を戻す
void RestoreState(StickerState* st) {
	std::string text;
	if (!ReadTextFile(st->dir + "\\state.json", text)) return;
	Json j;
	if (!j.Parse(text)) return;
	// 並びは state.json の順（＝重なり順）。書いていない物（手で置いた・初めて見つけた物）は後ろへ
	const int n = j.ArrayCount("layouts");
	std::vector<Layout> ordered;
	for (int i = 0; i < n; ++i) {
		char key[64];
		sprintf_s(key, "layouts.%d.", i);
		const std::string b = key;
		const int li = FindLayout(st, j.GetString(b + "name", ""));
		if (li < 0) continue;
		Layout L = std::move(st->layouts[li]);
		st->layouts.erase(st->layouts.begin() + li);
		L.shown = j.GetBool(b + "shown", false);
		L.layerMode = LayerModeFromKey(j.GetString(b + "layer", "default"));
		ordered.push_back(std::move(L));
	}
	for (Layout& L : st->layouts) ordered.push_back(std::move(L));
	st->layouts = std::move(ordered);
	st->activePreset = j.GetString("preset", "");   // プリセットを読んだ後に、見つからなければ空にする
	st->recent.clear();
	const int r = j.ArrayCount("recent");
	for (int i = 0; i < r && i < kRecentMax; ++i) {
		char key[32];
		sprintf_s(key, "recent.%d", i);
		const std::string name = j.GetString(key, "");
		if (!name.empty()) st->recent.push_back(name);
	}
	// 以前の形（出していた物の名前だけ）
	const int m = j.ArrayCount("shown");
	for (int i = 0; i < m; ++i) {
		char key[64];
		sprintf_s(key, "shown.%d.name", i);
		const int li = FindLayout(st, j.GetString(key, ""));
		if (li >= 0) st->layouts[li].shown = true;
	}
}

void LoadPresets(StickerState* st) {
	st->presets.clear();
	std::string text;
	Json j;
	if (!ReadTextFile(st->dir + "\\presets.json", text) || !j.Parse(text)) return;
	const int n = j.ArrayCount("presets");
	for (int i = 0; i < n && i < kPresetMax; ++i) {
		Preset p;
		char key[64];
		sprintf_s(key, "presets.%d.name", i);
		p.name = Trim(j.GetString(key, ""));
		if (p.name.empty()) p.name = "プリセット " + std::to_string(i + 1);   // 以前の番号だけの物
		sprintf_s(key, "presets.%d.hk", i);
		p.hk = j.GetInt(key, 0);
		sprintf_s(key, "presets.%d.layouts", i);
		const std::string arr = key;
		const int m = j.ArrayCount(arr);
		for (int k = 0; k < m; ++k) {
			const std::string b = arr + "." + std::to_string(k) + ".";
			PresetEntry e;
			e.name = j.GetString(b + "name", "");
			e.layerMode = LayerModeFromKey(j.GetString(b + "layer", "default"));
			if (!e.name.empty()) p.layouts.push_back(e);
		}
		st->presets.push_back(p);
	}
	// ホットキーの番号が無い物（前の形式）・重なった物には、空いている番号を順に振る（並びで決まるので毎回同じ）
	int maxHk = 0;
	for (const Preset& p : st->presets) if (p.hk > maxHk) maxHk = p.hk;
	for (size_t i = 0; i < st->presets.size(); ++i) {
		bool dup = st->presets[i].hk <= 0;
		for (size_t k = 0; k < i && !dup; ++k) dup = st->presets[k].hk == st->presets[i].hk;
		if (dup) st->presets[i].hk = ++maxHk;
	}
	bool found = false;
	for (const Preset& p : st->presets) if (p.name == st->activePreset) { found = true; break; }
	if (!found) st->activePreset.clear();
}
