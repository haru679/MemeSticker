// ============================================================
//  StickerPlugin（ステッカー）— 機能を持ったステッカーを「作る・配置する・飾る」
//
//  3つの段に分ける（基盤の「DLL → サーフェス → ランチャー」と同じ形）。
//    作成     … 画像からステッカーを作る（stickers/<名前>/）。大きさ等、ステッカー単位の設定
//    配置     … ステッカーを画面に置き、レイアウトとして保存する（layouts/<名前>/layout.json）。
//               触れるか・層・基準と位置・倍率・重なり順は、貼った1枚ごとに持つ
//    飾る     … どのレイアウトを出すかを管理する（同時に複数可。state.json に残し、起動時に戻す）
//
//  画面は2つ。
//    管理画面 … 使う時。ホットキーで最初に出る。レイアウトの表示・層・取り込み・削除
//    エディタ … 作る時。「作成」「配置」の2タブ。管理画面と並べて使える
//
//  取り込んだレイアウト（imported/<名前>/）は、使っているステッカーごと自分のフォルダに持つ。
//  自分のステッカーとは混ぜない（抜き差ししやすく、他人の作品を素材に流用させないため）。
//  再編集でできるのは、その中のステッカーの貼り外しと移動だけ。
//
//  このDLLはフォルダ走査と日本語パスのため Windows API に依存する。
// ============================================================
#include "Plugin.h"
#include "InputState.h"
#include "UiWidgets.h"
#include "AnimationPlayer.h"
#include "Json.h"
#include "JsonWriter.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <utility>

namespace {
	// サーフェス番号（このDLLの中の番号）。貼った物は kFirstItemId から
	const int kManager = 0;
	const int kEditor = 1;
	const int kFirstItemId = 100;

	const int kManagerW = 340, kManagerH = 420;
	const int kEditorW = 440, kEditorH = 560;

	// コマ情報の受け取り上限。これを超えるコマ数の画像は先頭ぶんだけ再生する。
	const int kMaxFrames = 256;
	// 遅延が入っていないコマに使う既定値（0のままだと進まないため）。
	const int kFallbackDelayMs = 100;

	// 触り方。貼った1枚ごとに持つ。
	enum Interact { kNoTouch = 0, kClickOnly = 1, kDraggable = 2 };
	const char* kInteractLabel[] = { "触れない", "触れる", "動かせる" };
	const char* kInteractKey[] = { "none", "click", "drag" };

	// レイアウト単位の層。個別＝各自の値、それ以外はまとめて上書き
	enum LayerMode { kLayerEach = 0, kLayerAllOverlay = 1, kLayerAllDesktop = 2 };
	const char* kLayerModeLabel[] = { "層：各自の設定", "層：全部 手前", "層：全部 デスクトップ" };
	const char* kLayerModeKey[] = { "individual", "overlay", "desktop" };

	// 基準（Placement.h の並びと同じ。3x3 の格子で 左上→右下）
	const Anchor kAnchors[9] = {
		Anchor::TopLeft,    Anchor::TopCenter,    Anchor::TopRight,
		Anchor::MiddleLeft, Anchor::Center,       Anchor::MiddleRight,
		Anchor::BottomLeft, Anchor::BottomCenter, Anchor::BottomRight,
	};
	const char* kAnchorKey[9] = {
		"TopLeft", "TopCenter", "TopRight", "MiddleLeft", "Center", "MiddleRight",
		"BottomLeft", "BottomCenter", "BottomRight",
	};
	const char* kAnchorMark[9] = { "↖", "↑", "↗", "←", "・", "→", "↙", "↓", "↘" };

	// 倍率の範囲。極端な値で画面を埋めたり消えたりしないように。
	const float kScaleMin = 0.01f;
	const float kScaleMax = 10.0f;

	int AnchorIndex(Anchor a) {
		for (int i = 0; i < 9; ++i) if (kAnchors[i] == a) return i;
		return 0;
	}
	Anchor AnchorFromKey(const std::string& k) {
		for (int i = 0; i < 9; ++i) if (k == kAnchorKey[i]) return kAnchors[i];
		return Anchor::TopLeft;
	}
	int KeyIndex(const std::string& k, const char* const* keys, int n, int def) {
		for (int i = 0; i < n; ++i) if (k == keys[i]) return i;
		return def;
	}

	// 基準の成分（0=左/上・1=中央・2=右/下）と、画面座標との行き来。
	// 中央の軸は中心からのずれ、右・下の軸は端からの距離（Placement.h の約束）
	int AbsFromOff(int part, int off, int screen, int size) {
		if (part == 0) return off;
		if (part == 1) return (screen - size) / 2 + off;
		return screen - size - off;
	}
	int OffFromAbs(int part, int abs, int screen, int size) {
		if (part == 0) return abs;
		if (part == 1) return abs - (screen - size) / 2;
		return screen - size - abs;
	}

	std::wstring ToWide(const std::string& s) {
		if (s.empty()) return std::wstring();
		const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
		std::wstring w((size_t)n, L'\0');
		MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
		return w;
	}
	std::string ToUtf8(const wchar_t* s) {
		if (!s || !*s) return std::string();
		const int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
		if (n <= 1) return std::string();
		std::string u((size_t)n - 1, '\0');
		WideCharToMultiByte(CP_UTF8, 0, s, -1, &u[0], n, nullptr, nullptr);
		return u;
	}

	std::string BaseName(const std::string& path) {
		size_t s = path.find_last_of("\\/");
		size_t d = path.find_last_of('.');
		const size_t from = (s == std::string::npos) ? 0 : s + 1;
		if (d == std::string::npos || d < from) d = path.size();
		return path.substr(from, d - from);
	}
	std::string DirOf(const std::string& path) {
		const size_t s = path.find_last_of("\\/");
		return (s == std::string::npos) ? std::string(".") : path.substr(0, s);
	}
	std::string ExtOf(const std::string& path) {
		const size_t d = path.find_last_of('.');
		return (d == std::string::npos) ? std::string(".png") : path.substr(d);
	}

	// ファイル操作はワイド版で行う。パスにもファイル名にも日本語が入る場合ANSI版だと化けて開けないため。
	bool CopyFileBytes(const std::string& src, const std::string& dst) {
		FILE* in = nullptr; FILE* out = nullptr;
		if (_wfopen_s(&in, ToWide(src).c_str(), L"rb") != 0 || !in) return false;
		if (_wfopen_s(&out, ToWide(dst).c_str(), L"wb") != 0 || !out) {
			fclose(in);
			return false;
		}
		char buf[8192];
		size_t n;
		while ((n = fread(buf, 1, sizeof(buf), in)) > 0) fwrite(buf, 1, n, out);
		fclose(in); fclose(out);
		return true;
	}
	bool ReadTextFile(const std::string& path, std::string& out) {
		FILE* f = nullptr;
		if (_wfopen_s(&f, ToWide(path).c_str(), L"rb") != 0 || !f) return false;
		char buf[4096]; size_t n;
		out.clear();
		while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
		fclose(f);
		return true;
	}
	bool WriteTextFile(const std::string& path, const std::string& text) {
		FILE* f = nullptr;
		if (_wfopen_s(&f, ToWide(path).c_str(), L"wb") != 0 || !f) return false;
		fwrite(text.data(), 1, text.size(), f);
		fclose(f);
		return true;
	}
	bool Exists(const std::string& path) {
		return GetFileAttributesW(ToWide(path).c_str()) != INVALID_FILE_ATTRIBUTES;
	}
	void MakeDir(const std::string& path) {
		CreateDirectoryW(ToWide(path).c_str(), nullptr);
	}

	// フォルダの中身を丸ごと写す・消す（取り込んだレイアウトは stickers/<名前>/ まで入れ子になる）
	void CopyDirTree(const std::string& src, const std::string& dst) {
		MakeDir(dst);
		WIN32_FIND_DATAW fd{};
		HANDLE h = FindFirstFileW(ToWide(src + "\\*").c_str(), &fd);
		if (h == INVALID_HANDLE_VALUE) return;
		do {
			if (fd.cFileName[0] == L'.') continue;
			const std::string name = ToUtf8(fd.cFileName);
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) CopyDirTree(src + "\\" + name, dst + "\\" + name);
			else CopyFileBytes(src + "\\" + name, dst + "\\" + name);
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	void RemoveDirTree(const std::string& dir) {
		WIN32_FIND_DATAW fd{};
		HANDLE h = FindFirstFileW(ToWide(dir + "\\*").c_str(), &fd);
		if (h != INVALID_HANDLE_VALUE) {
			do {
				if (fd.cFileName[0] == L'.') continue;
				const std::string full = dir + "\\" + ToUtf8(fd.cFileName);
				if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveDirTree(full);
				else DeleteFileW(ToWide(full).c_str());
			} while (FindNextFileW(h, &fd));
			FindClose(h);
		}
		RemoveDirectoryW(ToWide(dir).c_str());
	}

	float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

	// 位置の欄に入れてよい文字（中央基準ではマイナスもありうる）
	bool AcceptInteger(uint32_t cp) { return (cp >= '0' && cp <= '9') || cp == '-'; }

	bool ParseInt(const std::string& s, int& out) {
		if (s.empty()) return false;
		char* end = nullptr;
		const long v = strtol(s.c_str(), &end, 10);
		if (!end || *end != '\0') return false;
		out = (int)v;
		return true;
	}
	bool ParseScale(const std::string& s, float& out) {
		char* end = nullptr;
		const float v = strtof(s.c_str(), &end);
		if (!end || *end != '\0' || v <= 0.0f) return false;
		out = Clamp(v, kScaleMin, kScaleMax);
		return true;
	}
	std::string FormatScale(float v) {
		char buf[16];
		sprintf_s(buf, "%.4g", (double)v);
		return buf;
	}
}

// 作ったステッカー。貼る前の「型」。
struct Sticker {
	std::string name;        // ユニークID。フォルダ名と一致させる
	std::string image;       // フォルダ内のファイル名
	std::string owner;       // 空＝自分のステッカー。取り込んだレイアウトの物はそのレイアウト名
	float scale = 1.0f;      // 元解像度に対する既定の倍率
	int   srcW = 0, srcH = 0;// 元の解像度
	int   tex = 0;           // 読み込み済みテクスチャ（貼る時に初めて読む）
	int   frameCount = 1;    // 1なら静止画
	std::vector<int> delays; // 各コマの表示時間(ms)
	int   legacyInteract = kDraggable;   // 古い配置データを読む時だけ使う（以前は種類単位で持っていた）
	bool  removed = false;   // 削除済み（添字をずらさないため、配列からは消さない）
};

// 貼った1枚。属性は1枚ごとに持つ。
struct Item {
	int       sticker = -1;
	Placement pl{};                      // 位置と大きさ（基準つき）
	float     scale = 1.0f;              // ステッカーの倍率にさらに掛ける
	int       interact = kDraggable;
	int       layer = MS_LAYER_OVERLAY;
	// 表示中だけ
	int       localId = 0;
	int       hostId = 0;
	double    elapsedMs = 0.0;           // 再生位置は貼った1枚ごと
};

struct Layout {
	std::string name;        // フォルダ名（取り込んだ物は imported/ の下、自分の物は layouts/ の下）
	bool imported = false;
	bool legacy = false;     // 古い形（layouts/<名前>.json）から読んだ。保存すると新しい形になる
	bool shown = false;
	bool dirty = false;      // 保存していない変更がある
	int  layerMode = kLayerEach;
	std::vector<Item> items; // 並び＝重なり順（後ろほど手前）
};

struct StickerState {
	const HostApi* host = nullptr;
	InputState input;
	UiStyle style;

	std::string dir;                 // このプラグインのフォルダ（末尾に \ なし）
	int  nextLocalId = kFirstItemId;

	std::vector<Sticker> stickers;
	std::vector<Layout>  layouts;

	// 画面
	int  managerHostId = 0, editorHostId = 0;
	bool managerVisible = false, editorVisible = false;
	int  tab = 0;                    // 0=作成 / 1=配置
	int  editLayout = -1;            // 編集中のレイアウト（-1=無し）
	int  selItem = -1;               // 編集中に選んでいる1枚
	int  grabItem = -1;              // 画面上で掴んだ1枚（離した時に基準を付け替える）
	Placement grabStart{};           // 掴んだ時の位置（動いたかを離した時に比べる）
	bool autoAnchor = true;
	Placement shownPl{};             // 位置の欄に出している値（動いたら書き直す）
	bool shownValid = false;
	std::string message;

	// 管理画面
	UiList   layoutList;
	UiButton btnShow, btnEdit, btnDelLayout, btnLayerMode, btnNew, btnImportLayout, btnOpenCreate;
	UiTextField newNameField;

	// エディタ共通
	UiButton btnTabCreate, btnTabPlace, btnCloseEditor;

	// 作成タブ
	std::string pickedPath;
	int   pickedW = 0, pickedH = 0;
	UiTextField nameField, scaleField;
	UiButton btnPick, btnCreate, btnImportSticker, btnDeleteSticker, btnRescan;
	UiList   libList;                // 自分のステッカー

	// 配置タブ
	UiList   placeLibList;           // 貼れるステッカー（取り込んだレイアウトなら、その中の物だけ）
	UiList   itemList;               // 貼った物
	UiButton btnAdd, btnRemoveItem, btnSave;
	UiButton btnAnchor[9];
	UiTextField xField, yField, itemScaleField;
	UiButton btnInteract, btnLayer, btnForward, btnBackward, btnAutoAnchor;

	UiTextInput textInput;           // 全部の欄とホストの文字入力をつなぐ
};

// --- パス -------------------------------------------------------------

static std::string StickersRoot(StickerState* st) { return st->dir + "\\stickers"; }
static std::string LayoutsRoot(StickerState* st) { return st->dir + "\\layouts"; }
static std::string ImportedRoot(StickerState* st) { return st->dir + "\\imported"; }
static std::string LayoutDir(StickerState* st, const Layout& L) {
	return (L.imported ? ImportedRoot(st) : LayoutsRoot(st)) + "\\" + L.name;
}
// ステッカーのフォルダ（プラグインのフォルダからの相対。LoadImage にそのまま渡せる）
static std::string StickerRelDir(const Sticker& s) {
	return s.owner.empty() ? "stickers\\" + s.name : "imported\\" + s.owner + "\\stickers\\" + s.name;
}

// --- ステッカーの読み込み ---------------------------------------------

static int FindSticker(StickerState* st, const std::string& owner, const std::string& name) {
	for (size_t i = 0; i < st->stickers.size(); ++i) {
		const Sticker& s = st->stickers[i];
		if (!s.removed && s.owner == owner && s.name == name) return (int)i;
	}
	return -1;
}

static bool LoadStickerFrom(StickerState* st, const std::string& folder, const std::string& owner) {
	std::string text;
	if (!ReadTextFile(folder + "\\sticker.json", text)) return false;
	Json j;
	if (!j.Parse(text)) return false;

	Sticker s;
	s.name = j.GetString("name", BaseName(folder));
	s.image = j.GetString("images.0", "");
	s.owner = owner;
	s.scale = Clamp(j.GetFloat("scale", 1.0f), kScaleMin, kScaleMax);
	s.srcW = j.GetInt("srcW", 0);
	s.srcH = j.GetInt("srcH", 0);
	s.legacyInteract = j.GetInt("interact", kDraggable);
	if (s.image.empty() || FindSticker(st, owner, s.name) >= 0) return false;
	st->stickers.push_back(s);
	return true;
}

// root の下のフォルダを全部見る。sticker.json があるものだけをステッカーとして扱う
static int LoadStickersIn(StickerState* st, const std::string& root, const std::string& owner) {
	int added = 0;
	WIN32_FIND_DATAW fd{};
	HANDLE h = FindFirstFileW(ToWide(root + "\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return 0;
	do {
		if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
		if (LoadStickerFrom(st, root + "\\" + ToUtf8(fd.cFileName), owner)) ++added;
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	return added;
}

// 画像は貼る時に初めて読む（起動時に全部読むと固まる）。二重ロードはホストが防ぐ
static void EnsureTexture(StickerState* st, Sticker& s) {
	if (s.tex != 0 || !st->host->LoadImage) return;
	const std::string rel = StickerRelDir(s) + "\\" + s.image;
	s.tex = st->host->LoadImage(st->host->host, rel.c_str());
	if (s.tex > 0 && (s.srcW <= 0 || s.srcH <= 0) && st->host->GetImageSize)
		st->host->GetImageSize(st->host->host, s.tex, &s.srcW, &s.srcH);
	if (s.tex > 0 && st->host->GetImageFrames) {
		int n = 1;
		int buf[kMaxFrames] = {};
		if (st->host->GetImageFrames(st->host->host, s.tex, &n, buf, kMaxFrames)) {
			s.frameCount = n;
			s.delays.clear();
			const int take = (n < kMaxFrames) ? n : kMaxFrames;
			for (int i = 0; i < take; ++i) s.delays.push_back(buf[i] > 0 ? buf[i] : kFallbackDelayMs);
		}
	}
}

// 表示サイズ ＝ 元解像度 × ステッカーの倍率 × 貼った1枚の倍率
static void ApplySize(StickerState* st, Item& it) {
	Sticker& s = st->stickers[it.sticker];
	if (s.srcW <= 0 || s.srcH <= 0) EnsureTexture(st, s);   // 大きさが分からない時だけ読む（起動時に全部読むと固まる）
	const float k = s.scale * it.scale;
	it.pl.w = (int)(s.srcW * k);
	it.pl.h = (int)(s.srcH * k);
	if (it.pl.w < 1) it.pl.w = 1;
	if (it.pl.h < 1) it.pl.h = 1;
}

// --- 表示（サーフェスの出し入れ）----------------------------------------

static bool IsEditing(StickerState* st, const Layout& L) {
	return st->editLayout >= 0 && &st->layouts[st->editLayout] == &L;
}

static int EffectiveLayer(const Layout& L, const Item& it) {
	if (L.layerMode == kLayerAllOverlay) return MS_LAYER_OVERLAY;
	if (L.layerMode == kLayerAllDesktop) return MS_LAYER_DESKTOP;
	return it.layer;
}

// 触り方と層をサーフェスに当てる。編集中は触り方に関係なく掴める（触れない物も置けるように）
static void ApplyAttrs(StickerState* st, const Layout& L, const Item& it) {
	if (!it.hostId) return;
	const bool drag = IsEditing(st, L) || it.interact == kDraggable;
	if (st->host->SetDraggable) st->host->SetDraggable(st->host->host, it.hostId, drag ? 1 : 0);
	if (st->host->SetSurfaceLayer) st->host->SetSurfaceLayer(st->host->host, it.hostId, EffectiveLayer(L, it));
}

static void ShowItem(StickerState* st, const Layout& L, Item& it) {
	if (it.hostId) return;
	EnsureTexture(st, st->stickers[it.sticker]);   // 画像は出す時に初めて読む
	ApplySize(st, it);
	it.localId = st->nextLocalId++;
	it.hostId = st->host->CreateSurface(st->host->host, it.localId, it.pl);
	ApplyAttrs(st, L, it);
}

// 基盤の台帳にある今の位置を写し取る（ドラッグで動いた分。位置の真実は台帳）
static void SyncItem(StickerState* st, Item& it) {
	if (!it.hostId || !st->host->GetSurfaceRect) return;
	Placement pl{};
	if (st->host->GetSurfaceRect(st->host->host, it.hostId, &pl)) it.pl = pl;
}

static void HideItem(StickerState* st, Item& it) {
	if (!it.hostId) return;
	SyncItem(st, it);
	if (st->host->DestroySurface) st->host->DestroySurface(st->host->host, it.hostId);
	it.hostId = 0;
	it.localId = 0;
}

static void ShowLayout(StickerState* st, Layout& L) {
	for (Item& it : L.items) ShowItem(st, L, it);
	L.shown = true;
}
static void HideLayout(StickerState* st, Layout& L) {
	for (Item& it : L.items) HideItem(st, it);
	L.shown = false;
}
static void ReapplyLayout(StickerState* st, const Layout& L) {
	for (const Item& it : L.items) ApplyAttrs(st, L, it);
}
// 並び（重なり順）をサーフェスに反映する。手前に出すのを並び順に呼び直すだけでよい
static void ApplyOrder(StickerState* st, const Layout& L) {
	if (!st->host->BringToFront) return;
	for (const Item& it : L.items)
		if (it.hostId) st->host->BringToFront(st->host->host, it.hostId);
}

// --- 保存と読み込み ---------------------------------------------------

static void SaveState(StickerState* st) {
	JsonWriter w;
	w.BeginObject();
	w.BeginArray("shown");
	for (const Layout& L : st->layouts) {
		if (!L.shown) continue;
		w.BeginObject();
		w.Str("name", L.name);
		w.Bool("imported", L.imported);
		w.EndObject();
	}
	w.EndArray();
	w.EndObject();
	WriteTextFile(st->dir + "\\state.json", w.Result());
}

static bool SaveLayout(StickerState* st, Layout& L) {
	for (Item& it : L.items) SyncItem(st, it);
	const std::string dir = LayoutDir(st, L);
	if (!L.imported) MakeDir(LayoutsRoot(st));
	MakeDir(dir);

	JsonWriter w;
	w.BeginObject();
	w.Int("version", 2);
	w.Str("name", L.name);
	w.Str("layer", kLayerModeKey[L.layerMode]);
	w.BeginArray("items");
	for (const Item& it : L.items) {
		w.BeginObject();
		w.Str("sticker", st->stickers[it.sticker].name);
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
	if (!WriteTextFile(dir + "\\layout.json", w.Result())) return false;

	// 古い形のファイルは新しい形へ移したので消す
	if (L.legacy) {
		DeleteFileW(ToWide(LayoutsRoot(st) + "\\" + L.name + ".json").c_str());
		L.legacy = false;
	}
	L.dirty = false;
	return true;
}

// layout.json（新しい形）を読む。ステッカーは owner（自分なら空）から引く
static bool ParseLayoutV2(StickerState* st, const Json& j, Layout& L, const std::string& owner) {
	L.layerMode = KeyIndex(j.GetString("layer", "individual"), kLayerModeKey, 3, kLayerEach);
	const int n = j.ArrayCount("items");
	for (int i = 0; i < n; ++i) {
		char key[64];
		sprintf_s(key, "items.%d.", i);
		const std::string b = key;
		Item it;
		it.sticker = FindSticker(st, owner, j.GetString(b + "sticker", ""));
		if (it.sticker < 0) continue;   // 消えたステッカーは飛ばす
		it.pl.anchor = AnchorFromKey(j.GetString(b + "anchor", "TopLeft"));
		it.pl.offX = j.GetInt(b + "x", 0);
		it.pl.offY = j.GetInt(b + "y", 0);
		it.scale = Clamp(j.GetFloat(b + "scale", 1.0f), kScaleMin, kScaleMax);
		it.interact = KeyIndex(j.GetString(b + "interact", "drag"), kInteractKey, 3, kDraggable);
		it.layer = (j.GetString(b + "layer", "overlay") == "desktop") ? MS_LAYER_DESKTOP : MS_LAYER_OVERLAY;
		ApplySize(st, it);
		L.items.push_back(it);
	}
	return true;
}

// 古い形（layouts/<名前>.json：sticker, x, y, scale だけ）。左上基準・手前・触り方はステッカーの旧設定
static bool ParseLayoutV1(StickerState* st, const Json& j, Layout& L) {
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
	return true;
}

static int FindLayout(StickerState* st, const std::string& name, bool imported) {
	for (size_t i = 0; i < st->layouts.size(); ++i)
		if (st->layouts[i].name == name && st->layouts[i].imported == imported) return (int)i;
	return -1;
}

static void LoadAllLayouts(StickerState* st) {
	// 自分のレイアウト：layouts/<名前>/layout.json（新）と layouts/<名前>.json（旧）。
	// 同じ名前が両方あれば新しい形を使うので、フォルダを先に読む
	std::vector<std::string> dirs, files;
	WIN32_FIND_DATAW fd{};
	HANDLE h = FindFirstFileW(ToWide(LayoutsRoot(st) + "\\*").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			if (fd.cFileName[0] == L'.') continue;
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) dirs.push_back(ToUtf8(fd.cFileName));
			else files.push_back(ToUtf8(fd.cFileName));
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	for (const std::string& d : dirs) {
		std::string text;
		Json j;
		if (!ReadTextFile(LayoutsRoot(st) + "\\" + d + "\\layout.json", text) || !j.Parse(text)) continue;
		Layout L;
		L.name = d;
		ParseLayoutV2(st, j, L, "");
		st->layouts.push_back(L);
	}
	for (const std::string& f : files) {
		if (ExtOf(f) != ".json" || FindLayout(st, BaseName(f), false) >= 0) continue;
		std::string text;
		Json j;
		if (!ReadTextFile(LayoutsRoot(st) + "\\" + f, text) || !j.Parse(text)) continue;
		Layout L;
		L.name = BaseName(f);
		L.legacy = true;
		ParseLayoutV1(st, j, L);
		st->layouts.push_back(L);
	}

	// 取り込んだレイアウト：imported/<名前>/layout.json と、その中の stickers/
	h = FindFirstFileW(ToWide(ImportedRoot(st) + "\\*").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
			const std::string name = ToUtf8(fd.cFileName);
			const std::string dir = ImportedRoot(st) + "\\" + name;
			std::string text;
			Json j;
			if (!ReadTextFile(dir + "\\layout.json", text) || !j.Parse(text)) continue;
			LoadStickersIn(st, dir + "\\stickers", name);
			Layout L;
			L.name = name;
			L.imported = true;
			ParseLayoutV2(st, j, L, name);
			st->layouts.push_back(L);
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
}

// 前回出していたレイアウトを出し直す
static void RestoreState(StickerState* st) {
	std::string text;
	if (!ReadTextFile(st->dir + "\\state.json", text)) return;
	Json j;
	if (!j.Parse(text)) return;
	const int n = j.ArrayCount("shown");
	for (int i = 0; i < n; ++i) {
		char key[64];
		sprintf_s(key, "shown.%d.", i);
		const std::string b = key;
		const int li = FindLayout(st, j.GetString(b + "name", ""), j.GetBool(b + "imported", false));
		if (li >= 0) ShowLayout(st, st->layouts[li]);
	}
}

// --- 作成タブ ---------------------------------------------------------

static void PickImage(StickerState* st) {
	char path[1024] = {};
	if (!st->host->OpenFileDialog) return;
	if (!st->host->OpenFileDialog(st->host->host, "画像|*.png;*.jpg;*.jpeg;*.gif;*.bmp", path, sizeof(path))) return;
	st->pickedPath = path;
	st->nameField.text = BaseName(st->pickedPath);   // 前のが残っていると取り違える
	st->nameField.caret = st->nameField.text.size();
	st->pickedW = st->pickedH = 0;
	if (st->host->GetImageFileInfo)
		st->host->GetImageFileInfo(st->host->host, st->pickedPath.c_str(), &st->pickedW, &st->pickedH);
	st->message = st->pickedW > 0 ? "読み込みました" : "画像を読めませんでした";
}

static void CreateSticker(StickerState* st) {
	if (st->pickedPath.empty()) { st->message = "画像が選ばれていません"; return; }
	std::string name = st->nameField.text;
	if (name.empty()) name = BaseName(st->pickedPath);
	if (name.empty()) { st->message = "名前がありません"; return; }
	if (FindSticker(st, "", name) >= 0) { st->message = "同じ名前があります"; return; }
	float scale = 1.0f;
	if (!ParseScale(st->scaleField.text, scale)) scale = 1.0f;

	const std::string dir = StickersRoot(st) + "\\" + name;
	MakeDir(StickersRoot(st));
	MakeDir(dir);
	// 画像は元の解像度のまま写す。縮めて保存すると作り直すたびに劣化するため。
	const std::string file = name + ExtOf(st->pickedPath);
	if (!CopyFileBytes(st->pickedPath, dir + "\\" + file)) { st->message = "画像を写せませんでした"; return; }

	JsonWriter w;
	w.BeginObject();
	w.Str("name", name);
	w.BeginArray("images");
	w.Str(nullptr, file);
	w.EndArray();
	w.Num("scale", scale);
	w.Int("srcW", st->pickedW);
	w.Int("srcH", st->pickedH);
	w.EndObject();
	WriteTextFile(dir + "\\sticker.json", w.Result());

	Sticker s;
	s.name = name;
	s.image = file;
	s.scale = scale;
	s.srcW = st->pickedW;
	s.srcH = st->pickedH;
	st->stickers.push_back(s);

	st->pickedPath.clear();
	st->pickedW = st->pickedH = 0;
	st->nameField.text.clear();
	st->message = "作りました：" + name;
}

// 自分のステッカー（削除済みを除く）の添字の並び。一覧の行と対応させる
static std::vector<int> OwnStickers(StickerState* st) {
	std::vector<int> out;
	for (size_t i = 0; i < st->stickers.size(); ++i)
		if (!st->stickers[i].removed && st->stickers[i].owner.empty()) out.push_back((int)i);
	return out;
}

static void ImportSticker(StickerState* st) {
	char path[1024] = {};
	if (!st->host->OpenFileDialog) return;
	if (!st->host->OpenFileDialog(st->host->host, "ステッカー|sticker.json", path, sizeof(path))) return;
	const std::string src = DirOf(path);
	std::string text;
	Json j;
	if (!ReadTextFile(std::string(path), text) || !j.Parse(text)) { st->message = "ステッカーを読めませんでした"; return; }
	const std::string name = j.GetString("name", BaseName(src));
	if (FindSticker(st, "", name) >= 0) { st->message = "同じ名前があります（既にある方を使います）"; return; }
	const std::string dst = StickersRoot(st) + "\\" + name;
	MakeDir(StickersRoot(st));
	CopyDirTree(src, dst);
	st->message = LoadStickerFrom(st, dst, "") ? "取り込みました：" + name : "取り込めませんでした";
}

static void DeleteSticker(StickerState* st) {
	const std::vector<int> own = OwnStickers(st);
	const int row = st->libList.selected;
	if (row < 0 || row >= (int)own.size()) { st->message = "選んでください"; return; }
	const int si = own[row];
	for (const Layout& L : st->layouts)
		for (const Item& it : L.items)
			if (it.sticker == si) { st->message = "使っているレイアウトがあります：" + L.name; return; }
	Sticker& s = st->stickers[si];
	RemoveDirTree(StickersRoot(st) + "\\" + s.name);
	s.removed = true;
	st->libList.selected = -1;
	st->message = "消しました：" + s.name;
}

// --- 配置タブ ---------------------------------------------------------

static Layout* Editing(StickerState* st) {
	return (st->editLayout >= 0 && st->editLayout < (int)st->layouts.size()) ? &st->layouts[st->editLayout] : nullptr;
}
static Item* Selected(StickerState* st) {
	Layout* L = Editing(st);
	return (L && st->selItem >= 0 && st->selItem < (int)L->items.size()) ? &L->items[st->selItem] : nullptr;
}

// 配置タブで貼れるステッカー：自分のレイアウトなら自分の物、取り込んだ物ならその中の物
static std::vector<int> PlaceableStickers(StickerState* st) {
	std::vector<int> out;
	const Layout* L = Editing(st);
	if (!L) return out;
	const std::string owner = L->imported ? L->name : std::string();
	for (size_t i = 0; i < st->stickers.size(); ++i)
		if (!st->stickers[i].removed && st->stickers[i].owner == owner) out.push_back((int)i);
	return out;
}

static void BeginEdit(StickerState* st, int layoutIndex) {
	if (layoutIndex < 0 || layoutIndex >= (int)st->layouts.size()) return;
	const int prev = st->editLayout;
	st->editLayout = layoutIndex;
	if (prev >= 0 && prev < (int)st->layouts.size()) ReapplyLayout(st, st->layouts[prev]);   // 前の物は触り方を戻す
	Layout& L = st->layouts[layoutIndex];
	if (!L.shown) { ShowLayout(st, L); SaveState(st); }
	ReapplyLayout(st, L);            // 編集中は全部掴める
	st->selItem = -1;
	st->shownValid = false;
	st->editorVisible = true;
	st->tab = 1;
	if (st->host->BringToFront) st->host->BringToFront(st->host->host, st->editorHostId);
}

static void EndEdit(StickerState* st) {
	Layout* L = Editing(st);
	st->editLayout = -1;
	st->selItem = -1;
	if (L) {
		ReapplyLayout(st, *L);
		if (L->dirty) st->message = "保存していない変更があります（次の起動では保存した状態に戻ります）";
	}
}

static void AddItem(StickerState* st) {
	Layout* L = Editing(st);
	if (!L) return;
	const std::vector<int> list = PlaceableStickers(st);
	const int row = st->placeLibList.selected;
	if (row < 0 || row >= (int)list.size()) { st->message = "貼るステッカーを選んでください"; return; }
	Item it;
	it.sticker = list[row];
	it.pl.anchor = Anchor::Center;   // まず画面の真ん中に出す。あとはマウスや数値で動かす
	it.pl.offX = 0;
	it.pl.offY = 0;
	L->items.push_back(it);
	ShowItem(st, *L, L->items.back());
	st->selItem = (int)L->items.size() - 1;
	st->shownValid = false;
	L->dirty = true;
}

static void RemoveItem(StickerState* st) {
	Layout* L = Editing(st);
	Item* it = Selected(st);
	if (!L || !it) return;
	HideItem(st, *it);
	L->items.erase(L->items.begin() + st->selItem);
	st->selItem = -1;
	L->dirty = true;
}

// 選んでいる1枚を動かす（台帳の値を書き換える。描画と判定が追従する）
static void MoveSelected(StickerState* st, const Placement& pl) {
	Layout* L = Editing(st);
	Item* it = Selected(st);
	if (!L || !it) return;
	it->pl = pl;
	if (it->hostId && st->host->MoveSurface) st->host->MoveSurface(st->host->host, it->hostId, pl);
	st->shownValid = false;
	L->dirty = true;
}

// 見た目の位置は変えずに、基準だけを付け替える
static void ChangeAnchor(StickerState* st, Anchor a) {
	Item* it = Selected(st);
	if (!it) return;
	SyncItem(st, *it);
	int sw = 0, sh = 0;
	if (st->host->GetScreenSize) st->host->GetScreenSize(st->host->host, &sw, &sh);
	const int oldIdx = AnchorIndex(it->pl.anchor), newIdx = AnchorIndex(a);
	const int left = AbsFromOff(oldIdx % 3, it->pl.offX, sw, it->pl.w);
	const int top  = AbsFromOff(oldIdx / 3, it->pl.offY, sh, it->pl.h);
	Placement pl = it->pl;
	pl.anchor = a;
	pl.offX = OffFromAbs(newIdx % 3, left, sw, pl.w);
	pl.offY = OffFromAbs(newIdx / 3, top, sh, pl.h);
	MoveSelected(st, pl);
}

// 近い基準に付け替える（基盤の SnapPlacement。画面座標の計算は基盤の仕事）
static void SnapSelected(StickerState* st) {
	Item* it = Selected(st);
	if (!it || !st->host->SnapPlacement) return;
	SyncItem(st, *it);
	Placement out{};
	if (st->host->SnapPlacement(st->host->host, it->pl, &out)) MoveSelected(st, out);
}

static void ApplyItemScale(StickerState* st) {
	Layout* L = Editing(st);
	Item* it = Selected(st);
	if (!L || !it) return;
	float v = 1.0f;
	if (!ParseScale(st->itemScaleField.text, v)) { st->message = "倍率が読めません"; st->shownValid = false; return; }
	SyncItem(st, *it);
	it->scale = v;
	Placement pl = it->pl;
	ApplySize(st, *it);
	pl.w = it->pl.w;
	pl.h = it->pl.h;
	MoveSelected(st, pl);
}

static void ApplyPositionFields(StickerState* st) {
	Item* it = Selected(st);
	if (!it) return;
	SyncItem(st, *it);
	Placement pl = it->pl;
	int v = 0;
	if (ParseInt(st->xField.text, v)) pl.offX = v;
	if (ParseInt(st->yField.text, v)) pl.offY = v;
	MoveSelected(st, pl);
}

static void SwapItems(StickerState* st, int dir) {
	Layout* L = Editing(st);
	if (!L || !Selected(st)) return;
	const int j = st->selItem + dir;
	if (j < 0 || j >= (int)L->items.size()) return;
	std::swap(L->items[st->selItem], L->items[j]);
	st->selItem = j;
	ApplyOrder(st, *L);
	L->dirty = true;
}

// 位置の欄に、選んでいる1枚の今の値を出す（動いた時だけ書き直す。打っている欄は触らない）
static void RefreshFields(StickerState* st) {
	Item* it = Selected(st);
	if (!it) { st->shownValid = false; return; }
	SyncItem(st, *it);
	const Placement& p = it->pl;
	const bool same = st->shownValid && p.anchor == st->shownPl.anchor && p.offX == st->shownPl.offX
		&& p.offY == st->shownPl.offY && p.w == st->shownPl.w && p.h == st->shownPl.h;
	if (same) return;
	if (!st->xField.focused) st->xField.text = std::to_string(p.offX);
	if (!st->yField.focused) st->yField.text = std::to_string(p.offY);
	if (!st->itemScaleField.focused) st->itemScaleField.text = FormatScale(it->scale);
	st->shownPl = p;
	st->shownValid = true;
}

// 編集中、画面に貼った物をクリックしたら選ぶ。離した時に、必要なら基準を付け替える
static void UpdateCanvas(StickerState* st, bool pressed, bool released) {
	Layout* L = Editing(st);
	if (!L) return;
	if (pressed) {
		st->grabItem = -1;
		for (int i = (int)L->items.size() - 1; i >= 0; --i) {
			const Item& it = L->items[i];
			if (!it.hostId) continue;
			int lx = 0, ly = 0;
			const bool inside = st->host->GetCursorLocal
				&& st->host->GetCursorLocal(st->host->host, it.hostId, &lx, &ly) != 0;
			const bool top = st->host->IsTopmostAt && st->host->IsTopmostAt(st->host->host, it.hostId) != 0;
			if (inside && top) {
				st->selItem = i;
				st->grabItem = i;
				st->grabStart = it.pl;
				st->shownValid = false;
				break;
			}
		}
	}
	if (released && st->grabItem >= 0) {
		Item* it = Selected(st);
		if (it && st->grabItem == st->selItem) {
			SyncItem(st, *it);
			const Placement& a = st->grabStart;
			const bool moved = it->pl.offX != a.offX || it->pl.offY != a.offY || it->pl.anchor != a.anchor;
			if (moved) {
				L->dirty = true;
				if (st->autoAnchor) SnapSelected(st);   // 動かした時だけ、近い基準に付け替える
			}
		}
		st->grabItem = -1;
	}
}

// --- 管理画面 ---------------------------------------------------------

static void ToggleShow(StickerState* st) {
	const int i = st->layoutList.selected;
	if (i < 0 || i >= (int)st->layouts.size()) { st->message = "選んでください"; return; }
	Layout& L = st->layouts[i];
	if (L.shown) {
		if (st->editLayout == i) EndEdit(st);
		HideLayout(st, L);
	}
	else ShowLayout(st, L);
	SaveState(st);
}

static void CycleLayerMode(StickerState* st) {
	const int i = st->layoutList.selected;
	if (i < 0 || i >= (int)st->layouts.size()) { st->message = "選んでください"; return; }
	Layout& L = st->layouts[i];
	L.layerMode = (L.layerMode + 1) % 3;
	ReapplyLayout(st, L);
	SaveLayout(st, L);   // 表示の管理で変えた物は、その場で残す
}

static void NewLayout(StickerState* st) {
	const std::string name = st->newNameField.text;
	if (name.empty()) { st->message = "レイアウトの名前を入れてください"; return; }
	if (FindLayout(st, name, false) >= 0) { st->message = "同じ名前があります"; return; }
	Layout L;
	L.name = name;
	st->layouts.push_back(L);
	SaveLayout(st, st->layouts.back());
	st->newNameField.text.clear();
	st->layoutList.selected = (int)st->layouts.size() - 1;
	BeginEdit(st, st->layoutList.selected);
	st->message = "作りました：" + name;
}

static void DeleteLayout(StickerState* st) {
	const int i = st->layoutList.selected;
	if (i < 0 || i >= (int)st->layouts.size()) { st->message = "選んでください"; return; }
	if (st->editLayout == i) EndEdit(st);
	Layout& L = st->layouts[i];
	HideLayout(st, L);
	const std::string name = L.name;
	if (L.legacy) DeleteFileW(ToWide(LayoutsRoot(st) + "\\" + name + ".json").c_str());
	else RemoveDirTree(LayoutDir(st, L));
	if (L.imported)   // 中のステッカーも一緒に消える
		for (Sticker& s : st->stickers) if (s.owner == name) s.removed = true;
	st->layouts.erase(st->layouts.begin() + i);
	if (st->editLayout > i) --st->editLayout;
	st->layoutList.selected = -1;
	SaveState(st);
	st->message = "消しました：" + name;
}

// レイアウトをステッカーごと取り込む。自分のステッカーとは混ぜず、imported/<名前>/ に丸ごと置く
static void ImportLayout(StickerState* st) {
	char path[1024] = {};
	if (!st->host->OpenFileDialog) return;
	if (!st->host->OpenFileDialog(st->host->host, "レイアウト|layout.json", path, sizeof(path))) return;
	const std::string src = DirOf(path);
	std::string text;
	Json j;
	if (!ReadTextFile(std::string(path), text) || !j.Parse(text)) { st->message = "レイアウトを読めませんでした"; return; }

	std::string name = j.GetString("name", BaseName(src));
	if (name.empty()) name = "imported";
	const std::string base = name;
	for (int n = 2; Exists(ImportedRoot(st) + "\\" + name); ++n) name = base + "_" + std::to_string(n);

	MakeDir(ImportedRoot(st));
	const std::string dst = ImportedRoot(st) + "\\" + name;
	MakeDir(dst);
	CopyFileBytes(path, dst + "\\layout.json");
	if (Exists(src + "\\stickers")) CopyDirTree(src + "\\stickers", dst + "\\stickers");

	LoadStickersIn(st, dst + "\\stickers", name);
	Layout L;
	L.name = name;
	L.imported = true;
	ParseLayoutV2(st, j, L, name);
	st->layouts.push_back(L);
	st->layoutList.selected = (int)st->layouts.size() - 1;
	st->message = "取り込みました：" + name;
}

// --- コールバック -----------------------------------------------------

static void Sticker_OnInit(void* self, const HostApi* host) {
	StickerState* st = (StickerState*)self;
	st->host = host;
	st->stickers.clear();
	st->layouts.clear();
	st->nextLocalId = kFirstItemId;
	st->managerVisible = false;      // ホットキーで出す（出しっぱなしは邪魔）
	st->editorVisible = false;
	st->editLayout = -1;
	st->selItem = -1;

	char buf[1024] = {};
	if (host->GetPluginDir && host->GetPluginDir(host->host, buf, sizeof(buf))) st->dir = buf;

	st->managerHostId = host->CreateSurface(host->host, kManager, Placement{ Anchor::TopLeft, 60, 60, kManagerW, kManagerH });
	st->editorHostId = host->CreateSurface(host->host, kEditor, Placement{ Anchor::TopLeft, 60 + kManagerW + 20, 60, kEditorW, kEditorH });

	// --- 管理画面の配置
	{
		const int W = kManagerW;
		st->layoutList.rect = RECT{ 10, 34, W - 10, 34 + 196 };
		st->layoutList.rowHeight = 28;
		int y = 238;
		st->btnShow.rect = RECT{ 10, y, 110, y + 28 };
		st->btnEdit.rect = RECT{ 115, y, 215, y + 28 };
		st->btnDelLayout.rect = RECT{ 220, y, W - 10, y + 28 };   y += 36;
		st->btnLayerMode.rect = RECT{ 10, y, W - 10, y + 28 };    y += 36;
		st->newNameField.rect = RECT{ 10, y, 220, y + 26 };
		st->btnNew.rect = RECT{ 225, y, W - 10, y + 26 };         y += 34;
		st->btnImportLayout.rect = RECT{ 10, y, 165, y + 28 };
		st->btnOpenCreate.rect = RECT{ 170, y, W - 10, y + 28 };
		st->newNameField.maxChars = 32;
		st->newNameField.accept = UiAcceptFileName;               // フォルダ名になる
	}

	// --- エディタの配置
	{
		const int W = kEditorW;
		st->btnTabCreate.rect = RECT{ 10, 34, 110, 62 };
		st->btnTabPlace.rect = RECT{ 115, 34, 215, 62 };
		st->btnCloseEditor.rect = RECT{ W - 80, 34, W - 10, 62 };

		// 作成タブ
		int y = 72;
		st->btnPick.rect = RECT{ 10, y, W - 10, y + 28 };           y += 34;
		st->scaleField.rect = RECT{ 190, y, W - 10, y + 26 };       y += 32;
		st->nameField.rect = RECT{ 10, y, W - 10, y + 28 };         y += 34;
		st->btnCreate.rect = RECT{ 10, y, W - 10, y + 28 };         y += 38;
		st->libList.rect = RECT{ 10, y, W - 10, y + 196 };
		st->libList.rowHeight = 28;                                 y += 204;
		st->btnImportSticker.rect = RECT{ 10, y, 145, y + 28 };
		st->btnDeleteSticker.rect = RECT{ 150, y, 290, y + 28 };
		st->btnRescan.rect = RECT{ 295, y, W - 10, y + 28 };
		st->scaleField.text = "1.0";
		st->scaleField.maxChars = 8;
		st->scaleField.allowIme = false;
		st->scaleField.accept = UiAcceptNumber;
		st->nameField.maxChars = 32;
		st->nameField.accept = UiAcceptFileName;

		// 配置タブ
		y = 104;
		st->placeLibList.rect = RECT{ 10, y, 215, y + 168 };
		st->placeLibList.rowHeight = 28;
		st->itemList.rect = RECT{ 225, y, W - 10, y + 168 };
		st->itemList.rowHeight = 28;                                y += 174;
		st->btnAdd.rect = RECT{ 10, y, 215, y + 28 };
		st->btnRemoveItem.rect = RECT{ 225, y, W - 10, y + 28 };    y += 38;
		for (int i = 0; i < 9; ++i) {
			const int cx = 10 + (i % 3) * 42, cy = y + (i / 3) * 32;
			st->btnAnchor[i].rect = RECT{ cx, cy, cx + 38, cy + 28 };
		}
		st->xField.rect = RECT{ 190, y, W - 10, y + 26 };
		st->yField.rect = RECT{ 190, y + 32, W - 10, y + 58 };
		st->itemScaleField.rect = RECT{ 190, y + 64, W - 10, y + 90 };   y += 100;
		st->btnInteract.rect = RECT{ 10, y, 215, y + 28 };
		st->btnLayer.rect = RECT{ 225, y, W - 10, y + 28 };         y += 36;
		st->btnForward.rect = RECT{ 10, y, 215, y + 28 };
		st->btnBackward.rect = RECT{ 225, y, W - 10, y + 28 };      y += 36;
		st->btnAutoAnchor.rect = RECT{ W - 110, y, W - 10, y + 28 };
		st->btnSave.rect = RECT{ W - 90, 70, W - 10, 98 };
		for (UiTextField* f : { &st->xField, &st->yField }) {
			f->maxChars = 7;
			f->allowIme = false;
			f->accept = AcceptInteger;
		}
		st->itemScaleField.maxChars = 8;
		st->itemScaleField.allowIme = false;
		st->itemScaleField.accept = UiAcceptNumber;
	}

	MakeDir(StickersRoot(st));
	LoadStickersIn(st, StickersRoot(st), "");
	LoadAllLayouts(st);
	RestoreState(st);
}

static void Sticker_OnShutdown(void* self) {
	StickerState* st = (StickerState*)self;
	st->layouts.clear();     // サーフェスは基盤が片付ける
	st->stickers.clear();
}

// ホットキーは「使う時」の入口＝管理画面を出し入れする
static void Sticker_OnHotkey(void* self, const char* id) {
	StickerState* st = (StickerState*)self;
	if (!id) return;
	st->managerVisible = !st->managerVisible;
	if (st->managerVisible && st->host->BringToFront)
		st->host->BringToFront(st->host->host, st->managerHostId);
}

static void Sticker_OnKey(void* self, int vk, int down) {
	StickerState* st = (StickerState*)self;
	st->input.OnKey(vk, down != 0);
}

// パネルの上のカーソル（ローカル座標）。手前に別の物がある時は false
static bool PanelCursor(StickerState* st, int hostId, int& mx, int& my) {
	const bool inside = st->host->GetCursorLocal && st->host->GetCursorLocal(st->host->host, hostId, &mx, &my) != 0;
	const bool mine = st->host->IsTopmostAt && st->host->IsTopmostAt(st->host->host, hostId) != 0;
	return inside && mine;
}

static void UpdateManager(StickerState* st, int mx, int my, bool down, bool pressed, bool released) {
	st->layoutList.count = (int)st->layouts.size();
	st->layoutList.Update(mx, my, pressed);
	if (st->host->GetWheel && UiHit(st->layoutList.rect, mx, my)) {
		const int n = st->host->GetWheel(st->host->host);
		if (n != 0) st->layoutList.ScrollBy(-n);
	}
	st->newNameField.Update(mx, my, down, pressed, released);
	if (st->btnShow.Update(mx, my, down, pressed, released)) ToggleShow(st);
	if (st->btnEdit.Update(mx, my, down, pressed, released)) {
		if (st->layoutList.selected >= 0) BeginEdit(st, st->layoutList.selected);
		else st->message = "選んでください";
	}
	if (st->btnDelLayout.Update(mx, my, down, pressed, released)) DeleteLayout(st);
	if (st->btnLayerMode.Update(mx, my, down, pressed, released)) CycleLayerMode(st);
	if (st->btnNew.Update(mx, my, down, pressed, released)) NewLayout(st);
	if (st->btnImportLayout.Update(mx, my, down, pressed, released)) ImportLayout(st);
	if (st->btnOpenCreate.Update(mx, my, down, pressed, released)) {
		st->editorVisible = true;
		st->tab = 0;
		if (st->host->BringToFront) st->host->BringToFront(st->host->host, st->editorHostId);
	}
}

static void UpdateCreateTab(StickerState* st, int mx, int my, bool down, bool pressed, bool released) {
	st->scaleField.Update(mx, my, down, pressed, released);
	st->nameField.Update(mx, my, down, pressed, released);
	if (st->btnPick.Update(mx, my, down, pressed, released)) PickImage(st);
	if (st->btnCreate.Update(mx, my, down, pressed, released)) CreateSticker(st);
	st->libList.count = (int)OwnStickers(st).size();
	st->libList.Update(mx, my, pressed);
	if (st->host->GetWheel && UiHit(st->libList.rect, mx, my)) {
		const int n = st->host->GetWheel(st->host->host);
		if (n != 0) st->libList.ScrollBy(-n);
	}
	if (st->btnImportSticker.Update(mx, my, down, pressed, released)) ImportSticker(st);
	if (st->btnDeleteSticker.Update(mx, my, down, pressed, released)) DeleteSticker(st);
	if (st->btnRescan.Update(mx, my, down, pressed, released)) {
		// 増えた物だけ足す（消えた物は「削除」で。添字が変わると貼ってある物が迷子になる）
		const int added = LoadStickersIn(st, StickersRoot(st), "");
		st->message = "取り込み直しました（" + std::to_string(added) + " 件追加）";
	}
}

static void UpdatePlaceTab(StickerState* st, int mx, int my, bool down, bool pressed, bool released) {
	Layout* L = Editing(st);
	if (!L) return;
	const bool full = !L->imported;   // 取り込んだレイアウトは、貼り外しと移動だけ

	st->placeLibList.count = (int)PlaceableStickers(st).size();
	st->placeLibList.Update(mx, my, pressed);
	st->itemList.count = (int)L->items.size();
	st->itemList.selected = st->selItem;
	if (st->itemList.Update(mx, my, pressed) >= 0) { st->selItem = st->itemList.selected; st->shownValid = false; }
	if (st->host->GetWheel) {
		const int n = (UiHit(st->placeLibList.rect, mx, my) || UiHit(st->itemList.rect, mx, my))
			? st->host->GetWheel(st->host->host) : 0;
		if (n != 0) {
			if (UiHit(st->placeLibList.rect, mx, my)) st->placeLibList.ScrollBy(-n);
			else st->itemList.ScrollBy(-n);
		}
	}

	if (st->btnSave.Update(mx, my, down, pressed, released))
		st->message = SaveLayout(st, *L) ? "保存しました：" + L->name : "保存できませんでした";
	if (st->btnAdd.Update(mx, my, down, pressed, released)) AddItem(st);
	if (st->btnRemoveItem.Update(mx, my, down, pressed, released)) RemoveItem(st);

	Item* it = Selected(st);
	if (!it) return;
	for (int i = 0; i < 9; ++i)
		if (st->btnAnchor[i].Update(mx, my, down, pressed, released)) ChangeAnchor(st, kAnchors[i]);
	st->xField.Update(mx, my, down, pressed, released);
	st->yField.Update(mx, my, down, pressed, released);
	if (st->btnAutoAnchor.Update(mx, my, down, pressed, released)) st->autoAnchor = !st->autoAnchor;
	if (st->btnForward.Update(mx, my, down, pressed, released)) SwapItems(st, +1);
	if (st->btnBackward.Update(mx, my, down, pressed, released)) SwapItems(st, -1);
	if (!full) return;
	st->itemScaleField.Update(mx, my, down, pressed, released);
	if (st->btnInteract.Update(mx, my, down, pressed, released)) {
		it->interact = (it->interact + 1) % 3;
		ApplyAttrs(st, *L, *it);
		L->dirty = true;
	}
	if (st->btnLayer.Update(mx, my, down, pressed, released) && L->layerMode == kLayerEach) {
		it->layer = (it->layer == MS_LAYER_DESKTOP) ? MS_LAYER_OVERLAY : MS_LAYER_DESKTOP;
		ApplyAttrs(st, *L, *it);
		L->dirty = true;
	}
}

static void UpdateEditor(StickerState* st, int mx, int my, bool down, bool pressed, bool released) {
	if (st->btnTabCreate.Update(mx, my, down, pressed, released)) st->tab = 0;
	if (st->btnTabPlace.Update(mx, my, down, pressed, released)) st->tab = 1;
	if (st->btnCloseEditor.Update(mx, my, down, pressed, released)) {
		EndEdit(st);
		st->editorVisible = false;
		return;
	}
	if (st->tab == 0) UpdateCreateTab(st, mx, my, down, pressed, released);
	else              UpdatePlaceTab(st, mx, my, down, pressed, released);
}

static void Sticker_OnUpdate(void* self, double deltaMs) {
	StickerState* st = (StickerState*)self;

	// 表示中の物の再生位置を進める。GIFは次にコマが変わる時刻に起こしてもらう
	int wakeMs = -1;
	for (Layout& L : st->layouts) {
		if (!L.shown) continue;
		for (Item& it : L.items) {
			const Sticker& s = st->stickers[it.sticker];
			if (s.frameCount <= 1 || !it.hostId) continue;
			it.elapsedMs += deltaMs;
			long long total = 0;
			for (int d : s.delays) total += (d > 0 ? d : 0);
			if (total > 0 && it.elapsedMs >= (double)total)
				it.elapsedMs -= (double)total * (double)(long long)(it.elapsedMs / (double)total);
			const int ms = MsUntilNextFrame(it.elapsedMs, s.delays, 1.0, true);
			if (ms >= 0 && (wakeMs < 0 || ms < wakeMs)) wakeMs = ms;
		}
	}
	if (wakeMs >= 0 && st->host->RequestUpdateAfter) st->host->RequestUpdateAfter(st->host->host, wakeMs);

	const bool down = st->input.IsDown(VK_LBUTTON);
	const bool pressed = st->input.IsPressed(VK_LBUTTON);
	const bool released = st->input.IsReleased(VK_LBUTTON);

	int mx = 0, my = 0;
	if (st->managerVisible && PanelCursor(st, st->managerHostId, mx, my))
		UpdateManager(st, mx, my, down, pressed, released);
	if (st->editorVisible && PanelCursor(st, st->editorHostId, mx, my))
		UpdateEditor(st, mx, my, down, pressed, released);

	// 編集中：画面に貼った物をクリックで選ぶ。マウスで動かした後の基準の付け替え
	if (st->editLayout >= 0) {
		UpdateCanvas(st, pressed, released);
		if (st->editorVisible && st->tab == 1) RefreshFields(st);
	}

	// 文字入力。全部の欄をまとめて扱い、打っている欄があるパネルを入力の場所にする
	UiTextField* fields[] = { &st->newNameField, &st->scaleField, &st->nameField,
		&st->xField, &st->yField, &st->itemScaleField };
	const int panel = st->newNameField.focused ? st->managerHostId : st->editorHostId;
	st->textInput.Pump(st->host, panel, fields, 6, deltaMs);
	if (st->scaleField.TakeResult() == UiTextField::kCommitted) {
		float v = 1.0f;
		if (!ParseScale(st->scaleField.text, v)) v = 1.0f;
		st->scaleField.text = FormatScale(v);
	}
	st->nameField.TakeResult();
	st->newNameField.TakeResult();
	const UiTextField::Result rx = st->xField.TakeResult();
	const UiTextField::Result ry = st->yField.TakeResult();
	if (rx == UiTextField::kCommitted || ry == UiTextField::kCommitted) ApplyPositionFields(st);
	if (rx == UiTextField::kCanceled || ry == UiTextField::kCanceled) st->shownValid = false;
	const UiTextField::Result rs = st->itemScaleField.TakeResult();
	if (rs == UiTextField::kCommitted) ApplyItemScale(st);
	else if (rs == UiTextField::kCanceled) st->shownValid = false;

	st->input.Update(deltaMs);
}

// --- 描画 -------------------------------------------------------------

static void DrawManager(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	dc->FillRect(dc->impl, RECT{ 0, 0, dc->width, dc->height }, s.panel.r, s.panel.g, s.panel.b, s.panel.a);
	if (dc->DrawText) dc->DrawText(dc->impl, "ステッカー（飾る）", 10, 8);

	dc->FillRect(dc->impl, st->layoutList.rect, s.item.r, s.item.g, s.item.b, s.item.a * 0.5f);
	for (int i = 0; i < (int)st->layouts.size(); ++i) {
		if (!st->layoutList.RowVisible(i)) continue;
		const Layout& L = st->layouts[i];
		std::string label = std::string(L.shown ? "● " : "○ ") + L.name;
		if (L.imported) label += "（取込）";
		if (L.dirty) label += " ＊";
		UiDrawListRow(dc, st->layoutList, i, label.c_str(), s);
	}
	UiDrawScrollbar(dc, st->layoutList.rect, 8, st->layoutList.scroll,
		st->layoutList.VisibleRows(), (int)st->layouts.size(), s);

	UiDrawButton(dc, st->btnShow, "表示切替", s);
	UiDrawButton(dc, st->btnEdit, "編集", s);
	UiDrawButton(dc, st->btnDelLayout, "削除", s);
	const int i = st->layoutList.selected;
	const int mode = (i >= 0 && i < (int)st->layouts.size()) ? st->layouts[i].layerMode : kLayerEach;
	UiDrawButton(dc, st->btnLayerMode, kLayerModeLabel[mode], s);
	UiDrawTextField(dc, st->newNameField, s);
	if (st->newNameField.text.empty() && !st->newNameField.focused && dc->DrawText)
		dc->DrawText(dc->impl, "新しいレイアウトの名前", (int)st->newNameField.rect.left + 8, (int)st->newNameField.rect.top + 4);
	UiDrawButton(dc, st->btnNew, "新規", s);
	UiDrawButton(dc, st->btnImportLayout, "取り込み", s);
	UiDrawButton(dc, st->btnOpenCreate, "作る", s);

	if (!st->message.empty() && dc->DrawText) dc->DrawText(dc->impl, st->message.c_str(), 10, kManagerH - 22);
}

static void DrawCreateTab(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	UiDrawButton(dc, st->btnPick, "画像を選ぶ", s);
	if (dc->DrawText) {
		char buf[64];
		if (st->pickedW > 0) sprintf_s(buf, "%d x %d  ×", st->pickedW, st->pickedH);
		else                 sprintf_s(buf, "画像 未選択  ×");
		dc->DrawText(dc->impl, buf, 12, (int)st->scaleField.rect.top + 4);
	}
	UiDrawTextField(dc, st->scaleField, s);
	UiDrawTextField(dc, st->nameField, s);
	UiDrawButton(dc, st->btnCreate, "作成", s);

	const std::vector<int> own = OwnStickers(st);
	dc->FillRect(dc->impl, st->libList.rect, s.item.r, s.item.g, s.item.b, s.item.a * 0.5f);
	for (int r = 0; r < (int)own.size(); ++r) {
		if (!st->libList.RowVisible(r)) continue;
		UiDrawListRow(dc, st->libList, r, st->stickers[own[r]].name.c_str(), s);
	}
	UiDrawScrollbar(dc, st->libList.rect, 8, st->libList.scroll, st->libList.VisibleRows(), (int)own.size(), s);
	UiDrawButton(dc, st->btnImportSticker, "取り込み", s);
	UiDrawButton(dc, st->btnDeleteSticker, "削除", s);
	UiDrawButton(dc, st->btnRescan, "取り込み直し", s);
}

static void DrawPlaceTab(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	const Layout* L = Editing(st);
	if (!L) {
		if (dc->DrawText) dc->DrawText(dc->impl, "管理画面で「編集」か「新規」を押してください", 10, 80);
		return;
	}
	if (dc->DrawText) {
		std::string title = "編集中：" + L->name + (L->imported ? "（取込）" : "") + (L->dirty ? " ＊" : "");
		dc->DrawText(dc->impl, title.c_str(), 10, 76);
	}
	UiDrawButton(dc, st->btnSave, "保存", s);

	const std::vector<int> lib = PlaceableStickers(st);
	dc->FillRect(dc->impl, st->placeLibList.rect, s.item.r, s.item.g, s.item.b, s.item.a * 0.5f);
	for (int r = 0; r < (int)lib.size(); ++r) {
		if (!st->placeLibList.RowVisible(r)) continue;
		UiDrawListRow(dc, st->placeLibList, r, st->stickers[lib[r]].name.c_str(), s);
	}
	dc->FillRect(dc->impl, st->itemList.rect, s.item.r, s.item.g, s.item.b, s.item.a * 0.5f);
	for (int r = 0; r < (int)L->items.size(); ++r) {
		if (!st->itemList.RowVisible(r)) continue;
		const Item& it = L->items[r];
		std::string label = std::to_string(r + 1) + ". " + st->stickers[it.sticker].name;
		if (EffectiveLayer(*L, it) == MS_LAYER_DESKTOP) label += "（奥）";
		UiDrawListRow(dc, st->itemList, r, label.c_str(), s);
	}
	UiDrawButton(dc, st->btnAdd, "貼る ▶", s);
	UiDrawButton(dc, st->btnRemoveItem, "外す", s);

	const Item* it = Selected(st);
	if (!it) {
		if (dc->DrawText) dc->DrawText(dc->impl, "貼った物を選ぶと、ここで調整できます", 10, (int)st->btnAnchor[0].rect.top + 4);
		return;
	}
	const int cur = AnchorIndex(it->pl.anchor);
	for (int i = 0; i < 9; ++i) {
		const UiButton& b = st->btnAnchor[i];
		const UiColor& c = (i == cur) ? s.selected : (b.pressed ? s.itemActive : (b.hovered ? s.itemHover : s.item));
		dc->FillRect(dc->impl, b.rect, c.r, c.g, c.b, c.a);
		UiDrawTextCentered(dc, b.rect, kAnchorMark[i]);
	}
	if (dc->DrawText) {
		dc->DrawText(dc->impl, "X", 150, (int)st->xField.rect.top + 4);
		dc->DrawText(dc->impl, "Y", 150, (int)st->yField.rect.top + 4);
		dc->DrawText(dc->impl, "倍率", 140, (int)st->itemScaleField.rect.top + 4);
	}
	UiDrawTextField(dc, st->xField, s);
	UiDrawTextField(dc, st->yField, s);
	const bool full = !L->imported;
	if (full) {
		UiDrawTextField(dc, st->itemScaleField, s);
		UiDrawButton(dc, st->btnInteract, kInteractLabel[it->interact], s);
		const char* layerLabel = (L->layerMode != kLayerEach) ? "層：レイアウトで指定中"
			: (it->layer == MS_LAYER_DESKTOP ? "層：デスクトップ" : "層：手前");
		UiDrawButton(dc, st->btnLayer, layerLabel, s);
	}
	else if (dc->DrawText) {
		dc->DrawText(dc->impl, "取り込んだレイアウトは、貼り外しと移動だけ", 10, (int)st->btnInteract.rect.top + 4);
	}
	UiDrawButton(dc, st->btnForward, "前へ", s);
	UiDrawButton(dc, st->btnBackward, "後ろへ", s);
	if (dc->DrawText) dc->DrawText(dc->impl, "マウスで動かしたら基準を自動で調整", 10, (int)st->btnAutoAnchor.rect.top + 4);
	UiDrawToggle(dc, st->btnAutoAnchor, st->autoAnchor, true, s);
}

// タブ（選んでいる方は選択色）
static void DrawTab(const DrawContext* dc, const UiButton& b, bool on, const char* label, const UiStyle& s) {
	const UiColor& c = on ? s.selected : (b.pressed ? s.itemActive : (b.hovered ? s.itemHover : s.item));
	dc->FillRect(dc->impl, b.rect, c.r, c.g, c.b, c.a);
	UiDrawTextCentered(dc, b.rect, label);
}

static void DrawEditor(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	dc->FillRect(dc->impl, RECT{ 0, 0, dc->width, dc->height }, s.panel.r, s.panel.g, s.panel.b, s.panel.a);
	if (dc->DrawText) dc->DrawText(dc->impl, "ステッカー（作る）", 10, 8);
	DrawTab(dc, st->btnTabCreate, st->tab == 0, "作成", s);
	DrawTab(dc, st->btnTabPlace, st->tab == 1, "配置", s);
	UiDrawButton(dc, st->btnCloseEditor, "閉じる", s);
	if (st->tab == 0) DrawCreateTab(st, dc);
	else              DrawPlaceTab(st, dc);
	if (!st->message.empty() && dc->DrawText) dc->DrawText(dc->impl, st->message.c_str(), 10, kEditorH - 22);
}

// 貼った1枚を描く。編集中に選んでいる物は枠で囲む
static void DrawItem(StickerState* st, const Layout& L, const Item& it, const DrawContext* dc) {
	const Sticker& s = st->stickers[it.sticker];
	if (s.tex > 0 && dc->DrawImage) {
		const int frame = (s.frameCount > 1) ? FrameAt(it.elapsedMs, s.delays, 1.0, true) : 0;
		dc->DrawImage(dc->impl, Placement{ Anchor::TopLeft, 0, 0, dc->width, dc->height }, s.tex, frame);
	}
	else {
		dc->FillRect(dc->impl, RECT{ 0, 0, dc->width, dc->height }, 0.7f, 0.5f, 0.3f, 0.8f);
	}
	if (IsEditing(st, L) && Selected(st) == &it) {
		const UiColor& c = st->style.selected;
		const int w = dc->width, h = dc->height, t = 3;
		dc->FillRect(dc->impl, RECT{ 0, 0, w, t }, c.r, c.g, c.b, 1.0f);
		dc->FillRect(dc->impl, RECT{ 0, h - t, w, h }, c.r, c.g, c.b, 1.0f);
		dc->FillRect(dc->impl, RECT{ 0, 0, t, h }, c.r, c.g, c.b, 1.0f);
		dc->FillRect(dc->impl, RECT{ w - t, 0, w, h }, c.r, c.g, c.b, 1.0f);
	}
}

static void Sticker_OnDraw(void* self, int surfaceId, const DrawContext* dc) {
	StickerState* st = (StickerState*)self;
	if (surfaceId == kManager) { if (st->managerVisible) DrawManager(st, dc); return; }
	if (surfaceId == kEditor)  { if (st->editorVisible) DrawEditor(st, dc); return; }
	for (const Layout& L : st->layouts)
		for (const Item& it : L.items)
			if (it.localId == surfaceId) { DrawItem(st, L, it, dc); return; }
}

// 触れない物は、描かれていてもクリックを拾わない（編集中は置けるように拾う）
static int Sticker_OnHitTest(void* self, int surfaceId, const HitTestContext*) {
	StickerState* st = (StickerState*)self;
	if (surfaceId == kManager) return st->managerVisible ? 1 : 0;
	if (surfaceId == kEditor)  return st->editorVisible ? 1 : 0;
	for (const Layout& L : st->layouts)
		for (const Item& it : L.items)
			if (it.localId == surfaceId) return (IsEditing(st, L) || it.interact != kNoTouch) ? 1 : 0;
	return 0;
}

extern "C" __declspec(dllexport)
int MemeStickerCreatePlugin(IPlugin* out) {
	static StickerState state;
	out->self = &state;
	out->OnInit = Sticker_OnInit;
	out->OnShutdown = Sticker_OnShutdown;
	out->OnUpdate = Sticker_OnUpdate;
	out->OnDraw = Sticker_OnDraw;
	out->OnHitTest = Sticker_OnHitTest;
	out->OnKey = Sticker_OnKey;
	out->OnHotkey = Sticker_OnHotkey;
	out->QueryInterface = nullptr;
	return 0;
}

// sdkのverを答える。ホストはこれを見て、合わないDLLは読み込まない。
extern "C" __declspec(dllexport)
const char* MemeStickerAbiVersion() { return MEMESTICKER_ABI_VERSION; }
