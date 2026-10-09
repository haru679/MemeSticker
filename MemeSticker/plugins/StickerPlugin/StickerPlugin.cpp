// ============================================================
//  StickerPlugin（ステッカー）— 機能を持ったステッカーを「作る・配置する・飾る」
//
//  3つの段に分ける（基盤の「DLL → サーフェス → ランチャー」と同じ形）。
//    作成     … 画像からステッカーを作る（stickers/<名前>/）。大きさ・クリックで開く物
//    配置     … ステッカーを画面に置き、レイアウトとして保存する（layouts/<名前>/layout.json）。
//               触り方・層・基準と位置・倍率・重なり順は、貼った1枚ごとに持つ
//    飾る     … どのレイアウトを出すか・層をどう扱うか（同時に複数可。state.json）。
//               出す組み合わせはプリセットに番号で残せる（presets.json）
//
//  画面は2つ。
//    ステッカー管理 … 使う時。ホットキーで最初に出る。レイアウトの表示・層・取り込み・書き出し・プリセット
//    ステッカー作成 … 作る時。「作成」「配置」の2タブ。管理画面と並べて使える
//
//  レイアウトは使う時に読む。起動時は名前と決まりだけ読み、中身（貼った物）は初めて出す時・
//  編集する時に読む。隠しても読んだ物は残し、出し直す時は保存した位置に戻す。
//  起動時は、表示中の物と最近使った物を合わせて kKeepLoaded 個まで先に読んでおき、
//  画像は1フレームに1枚ずつ温めておく（起動を待たせないため）。
//
//  レイアウトはすべて layouts/<名前>/ に置く。取り込んだ物は、使っているステッカーを
//  layouts/<名前>/stickers/ に同梱して持つ（同梱の物は、そのレイアウトの中でしか使わない）。
//  作者が書き出す時に、受け取った人がどこまで変えてよいかを決める（layout.json の edit）。
//    free     … 自分のレイアウトと同じように編集できる。自分のステッカーも足せる
//    position … 同梱のステッカーの貼り外しと移動（基準・位置・重なり順）だけ
//  ※ 守るかは受け取った側の作り次第（申告。ファイルを直接書き換えれば変えられる）
//
//  このDLLはフォルダ走査・日本語パス・クリックで開く物のため Windows API に依存する。
// ============================================================
#include "Plugin.h"
#include "InputState.h"
#include "UiWidgets.h"
#include "AnimationPlayer.h"
#include "Json.h"
#include "JsonWriter.h"
#include <windows.h>
#include <shellapi.h>     // ShellExecuteW（クリックで開く・書き出したフォルダを開く）
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <utility>

#pragma comment(lib, "shell32.lib")

namespace {
	// サーフェス番号（このDLLの中の番号）。貼った物は kFirstItemId から
	const int kManager = 0;
	const int kEditor = 1;
	const int kFirstItemId = 100;

	const int kManagerW = 340, kManagerH = 470;
	const int kEditorW = 480, kEditorH = 650;

	// コマ情報の受け取り上限。これを超えるコマ数の画像は先頭ぶんだけ再生する。
	const int kMaxFrames = 256;
	// 遅延が入っていないコマに使う既定値（0のままだと進まないため）。
	const int kFallbackDelayMs = 100;

	// 触り方。貼った1枚ごとに持つ。
	//   クリック無視 … 描かれていてもクリックは下へ抜ける
	//   通常         … クリックできる（クリックで開く物があれば開く）。動かせない
	//   動かせる     … 通常に加えて、マウスで動かせる
	enum Interact { kNoTouch = 0, kClickOnly = 1, kDraggable = 2 };
	const char* kInteractLabel[] = { "クリック無視", "通常", "動かせる" };
	const char* kInteractKey[] = { "none", "click", "drag" };
	// ボタンを押した時の順番：通常 → クリック無視 → 動かせる
	int NextInteract(int v) { return v == kClickOnly ? kNoTouch : (v == kNoTouch ? kDraggable : kClickOnly); }

	// レイアウト単位の層（表示の設定。state.json に持つ）。規定＝1枚ごとの設定のまま
	enum LayerMode { kLayerDefault = 0, kLayerAllOverlay = 1, kLayerAllDesktop = 2 };
	const char* kLayerModeLabel[] = { "層：規定", "層：Overlay", "層：Desktop" };
	const char* kLayerModeKey[] = { "default", "overlay", "desktop" };
	const char* kLayerModeShort[] = { "規定", "Overlay", "Desktop" };

	// 受け取った人がどこまで変えてよいか（書き出す時に作者が決める）
	enum EditRule { kEditFree = 0, kEditPosition = 1 };
	const char* kEditRuleKey[] = { "free", "position" };

	// 基準。並びは Placement.h の Anchor と同じ（左上から右下へ）
	const char* kAnchorKey[9] = {
		"TopLeft", "TopCenter", "TopRight", "MiddleLeft", "Center", "MiddleRight",
		"BottomLeft", "BottomCenter", "BottomRight",
	};
	const char* kAnchorLabel[9] = {
		"LeftUp", "Up", "RightUp", "Left", "Center", "Right", "LeftDown", "Down", "RightDown",
	};

	// 倍率の範囲。極端な値で画面を埋めたり消えたりしないように。
	const float kScaleMin = 0.01f;
	const float kScaleMax = 10.0f;

	// 起動時に中身を読んでおくレイアウトの数（表示中の物を含む。表示中が多ければ、それは全部読む）
	const int kKeepLoaded = 8;
	// 最近使ったレイアウトとして覚えておく数
	const int kRecentMax = 32;

	// プリセット。番号で持ち、増やしたり消したりできる。ホットキーは先頭の5つだけ
	const int kPresetMax = 32;
	const int kPresetHotkeys = 5;

	int AnchorIndex(Anchor a) {
		const int i = (int)a;
		return (i >= 0 && i < 9) ? i : 0;
	}
	Anchor AnchorAt(int i) { return (Anchor)((i >= 0 && i < 9) ? i : 0); }
	Anchor AnchorFromKey(const std::string& k) {
		for (int i = 0; i < 9; ++i) if (k == kAnchorKey[i]) return AnchorAt(i);
		return Anchor::TopLeft;
	}
	int KeyIndex(const std::string& k, const char* const* keys, int n, int def) {
		for (int i = 0; i < n; ++i) if (k == keys[i]) return i;
		return def;
	}
	int LayerModeFromKey(const std::string& k) {
		if (k == "individual") return kLayerDefault;   // 以前の呼び方
		return KeyIndex(k, kLayerModeKey, 3, kLayerDefault);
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
	// 前後の空白を落とす（名前の欄。空白だけの名前を作らせない）
	std::string Trim(const std::string& s) {
		size_t a = 0, b = s.size();
		while (a < b && s[a] == ' ') ++a;
		while (b > a && s[b - 1] == ' ') --b;
		return s.substr(a, b - a);
	}
	bool StartsWithNoCase(const std::string& s, const char* prefix) {
		for (size_t i = 0; prefix[i]; ++i) {
			if (i >= s.size()) return false;
			char c = s[i];
			if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
			if (c != prefix[i]) return false;
		}
		return true;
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
	bool MoveDir(const std::string& from, const std::string& to) {
		return MoveFileW(ToWide(from).c_str(), ToWide(to).c_str()) != 0;
	}

	// フォルダの中身を丸ごと写す・消す（レイアウトは stickers/<名前>/ まで入れ子になる）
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
	// フォルダの直下のフォルダ名を集める
	std::vector<std::string> SubDirs(const std::string& root) {
		std::vector<std::string> out;
		WIN32_FIND_DATAW fd{};
		HANDLE h = FindFirstFileW(ToWide(root + "\\*").c_str(), &fd);
		if (h == INVALID_HANDLE_VALUE) return out;
		do {
			if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.')
				out.push_back(ToUtf8(fd.cFileName));
		} while (FindNextFileW(h, &fd));
		FindClose(h);
		return out;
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
	std::string name;        // ユニークID（持ち主の中で）。フォルダ名と一致させる
	std::string image;       // フォルダ内のファイル名
	std::string owner;       // 空＝自分の stickers/。それ以外は同梱しているレイアウトの名前
	std::string action;      // クリックで開く物（URL・ファイル・アプリ。空＝何もしない）
	bool  imported = false;  // 単体で取り込んだ（他の人が作った）。同梱の物も他の人の物として扱う
	float scale = 1.0f;      // 元解像度に対する既定の倍率
	int   srcW = 0, srcH = 0;// 元の解像度
	int   tex = 0;           // 読み込み済みテクスチャ（貼る時・一覧に出す時に初めて読む）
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
	int       interact = kClickOnly;
	int       layer = MS_LAYER_OVERLAY;
	// 表示中だけ
	int       localId = 0;
	int       hostId = 0;
	double    elapsedMs = 0.0;           // 再生位置は貼った1枚ごと
};

struct Layout {
	std::string name;        // フォルダ名（layouts/<名前>/）。下書きは空
	bool imported = false;   // 他の人から受け取った（同梱のステッカーを持つ）
	int  edit = kEditFree;   // 受け取った物をどこまで変えてよいか
	bool legacy = false;     // 古い形（layouts/<名前>.json）から読んだ。保存すると新しい形になる
	bool draft = false;      // まだ一度も保存していない（名前未定）
	bool dirty = false;      // 保存していない変更がある
	// 表示の設定（state.json）
	bool shown = false;      // 出すか（編集中は、これに関係なく出る）
	int  layerMode = kLayerDefault;
	bool parsed = false;     // 中身を読んだか（起動時は名前と決まりだけ）
	std::vector<Item> items; // 並び＝重なり順（後ろほど手前）
	std::vector<Item> saved; // 保存してある状態（出し直す時・保存せずに閉じた時に戻す）
};

// プリセット：どのレイアウトを、どの層の扱いで出すか
struct PresetEntry { std::string name; int layerMode = kLayerDefault; };
struct Preset { std::vector<PresetEntry> layouts; };

struct StickerState {
	const HostApi* host = nullptr;
	InputState input;
	UiStyle style;

	std::string dir;                 // このプラグインのフォルダ（末尾に \ なし）
	int  nextLocalId = kFirstItemId;

	std::vector<Sticker> stickers;
	std::vector<Layout>  layouts;
	std::vector<Preset>  presets;
	std::vector<std::string> recent;   // 最近出したレイアウトの名前（新しい順。state.json に残す）
	std::vector<int>     warmQueue;    // 先に読んでおく画像（ステッカーの添字。1フレームに1枚）

	// 画面
	int  managerHostId = 0, editorHostId = 0;
	bool managerVisible = false, editorVisible = false;
	int  topPanel = kManager;        // 最後に前へ出したパネル（重なり順を戻す時に上にする）
	int  tab = 0;                    // 0=作成 / 1=配置
	int  editLayout = -1;            // 編集中のレイアウト（-1=無し）
	int  selItem = -1;               // 編集中に選んでいる1枚（items の添字）
	bool hideOthers = false;         // 編集中、他のレイアウトを隠す
	bool autoAnchor = true;
	Placement shownPl{};             // 位置の欄に出している値（動いたら書き直す）
	bool shownValid = false;
	std::string message;             // 直前の操作の結果
	std::string managerHint, editorHint;   // カーソルを乗せている物の説明

	// 画面上の貼った物を押した時（離した時に、クリック・移動・基準の付け替えを判断する）
	int       pressHostId = 0;
	Placement pressPl{};

	// 「もう一度押すと実行」（消す・保存せずに閉じる）
	const UiButton* armed = nullptr;
	int             armedPanel = 0;

	// ステッカー管理
	UiList   layoutList;
	UiButton btnLayerMode, btnEdit, btnDelLayout, btnImportLayout, btnExport, btnOpenEditor;
	bool     exportPicking = false;  // 書き出し方を選んでいる
	UiButton btnExportFree, btnExportPosition, btnExportCancel;
	int      selPreset = -1;
	int      presetScroll = 0;
	int      hoverPreset = -1;
	std::vector<UiButton> presetSlots;   // 見えている枠の数だけ
	UiButton btnPresetAdd, btnPresetRecall, btnPresetSave, btnPresetDelete;
	RECT     presetStrip = {};

	// ステッカー作成（共通）
	UiButton btnTabCreate, btnTabPlace, btnCloseEditor;

	// 作成タブ
	std::string pickedPath;
	int   pickedW = 0, pickedH = 0;
	UiTextField nameField, scaleField, actionField;
	UiButton btnPick, btnBrowseAction, btnCreate, btnDeleteSticker, btnImportSticker, btnRescan;
	UiList   libList;                // 自分のステッカー

	// 配置タブ
	UiTextField layoutNameField, searchField;
	UiButton btnOthers, btnSave;
	UiList   placeLibList;           // 貼れるステッカー（検索で絞った物）
	UiList   itemList;               // 貼った物（上ほど手前）
	UiListReorder itemReorder;       // 長押しで並べ替え
	UiButton btnAdd, btnRemoveItem, btnFront, btnBack;
	UiDropdown anchorDrop;
	UiTextField xField, yField, itemScaleField;
	UiButton btnAutoAnchor, btnInteract, btnLayer;

	UiTextInput textInput;           // 全部の欄とホストの文字入力をつなぐ
};

// --- パス -------------------------------------------------------------

static std::string StickersRoot(StickerState* st) { return st->dir + "\\stickers"; }
static std::string LayoutsRoot(StickerState* st) { return st->dir + "\\layouts"; }
static std::string ExportsRoot(StickerState* st) { return st->dir + "\\exports"; }
static std::string LayoutDir(StickerState* st, const std::string& name) { return LayoutsRoot(st) + "\\" + name; }
// ステッカーのフォルダ（プラグインのフォルダからの相対。LoadImage にそのまま渡せる）
static std::string StickerRelDir(const Sticker& s) {
	return s.owner.empty() ? "stickers\\" + s.name : "layouts\\" + s.owner + "\\stickers\\" + s.name;
}
static std::string StickerDir(StickerState* st, const Sticker& s) { return st->dir + "\\" + StickerRelDir(s); }

// --- クリックで開く物の規則（ここだけで決める）---------------------------
//   自分で作った物     … Webページ（http/https）も、ファイル・フォルダ・アプリも開く
//   他の人が作った物   … Webページだけ（同梱・単体の取り込み。知らない人のファイルを開かせない）
struct ActionRule { bool web; bool local; };

static ActionRule RuleFor(const Sticker& s) {
	const bool mine = s.owner.empty() && !s.imported;
	return mine ? ActionRule{ true, true } : ActionRule{ true, false };
}
static bool IsWebUrl(const std::string& a) {
	return StartsWithNoCase(a, "http://") || StartsWithNoCase(a, "https://");
}
static void RunAction(StickerState* st, const Sticker& s) {
	if (s.action.empty()) return;
	const ActionRule r = RuleFor(s);
	if (IsWebUrl(s.action) ? !r.web : !r.local) {
		st->message = "他の人が作ったステッカーなので、Webページ以外は開きません";
		return;
	}
	const HINSTANCE h = ShellExecuteW(nullptr, L"open", ToWide(s.action).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
	if ((INT_PTR)h <= 32) st->message = "開けませんでした：" + s.action;
}

// --- ステッカーの読み込み ---------------------------------------------

static int FindSticker(StickerState* st, const std::string& owner, const std::string& name) {
	for (size_t i = 0; i < st->stickers.size(); ++i) {
		const Sticker& s = st->stickers[i];
		if (!s.removed && s.owner == owner && s.name == name) return (int)i;
	}
	return -1;
}

static bool WriteStickerJson(const std::string& dir, const Sticker& s, const std::string& name, bool markImported) {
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

static bool LoadStickerFrom(StickerState* st, const std::string& folder, const std::string& owner) {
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
	if (s.image.empty() || FindSticker(st, owner, s.name) >= 0) return false;
	st->stickers.push_back(s);
	return true;
}

// root の下のフォルダを全部見る。sticker.json があるものだけをステッカーとして扱う
static int LoadStickersIn(StickerState* st, const std::string& root, const std::string& owner) {
	int added = 0;
	for (const std::string& d : SubDirs(root))
		if (LoadStickerFrom(st, root + "\\" + d, owner)) ++added;
	return added;
}

// 画像は貼る時・一覧に出す時に初めて読む（起動時に全部読むと固まる）。二重ロードはホストが防ぐ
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
	if (s.tex <= 0) s.tex = -1;   // 読めなかった。毎フレーム読み直さない
}

// 表示サイズ ＝ 元解像度 × ステッカーの倍率 × 貼った1枚の倍率
static void ApplySize(StickerState* st, Item& it) {
	Sticker& s = st->stickers[it.sticker];
	if (s.srcW <= 0 || s.srcH <= 0) EnsureTexture(st, s);   // 大きさが分からない時だけ読む
	const float k = s.scale * it.scale;
	it.pl.w = (int)(s.srcW * k);
	it.pl.h = (int)(s.srcH * k);
	if (it.pl.w < 1) it.pl.w = 1;
	if (it.pl.h < 1) it.pl.h = 1;
}

// --- 編集中のレイアウト ------------------------------------------------

static Layout* Editing(StickerState* st) {
	return (st->editLayout >= 0 && st->editLayout < (int)st->layouts.size()) ? &st->layouts[st->editLayout] : nullptr;
}
static bool IsEditing(StickerState* st, const Layout& L) {
	const Layout* e = Editing(st);
	return e == &L;
}
static Item* Selected(StickerState* st) {
	Layout* L = Editing(st);
	return (L && st->selItem >= 0 && st->selItem < (int)L->items.size()) ? &L->items[st->selItem] : nullptr;
}
// 受け取った「位置の調整だけ」のレイアウトか（倍率・触り方・層を変えられない）
static bool PositionOnly(const Layout& L) { return L.imported && L.edit == kEditPosition; }

// --- 表示（サーフェスの出し入れ）----------------------------------------

static int EffectiveLayer(const Layout& L, const Item& it) {
	if (L.layerMode == kLayerAllOverlay) return MS_LAYER_OVERLAY;
	if (L.layerMode == kLayerAllDesktop) return MS_LAYER_DESKTOP;
	return it.layer;
}

// 触り方と層をサーフェスに当てる。編集中は触り方に関係なく掴める（クリック無視の物も置けるように）
static void ApplyAttrs(StickerState* st, const Layout& L, const Item& it) {
	if (!it.hostId) return;
	const bool drag = IsEditing(st, L) || it.interact == kDraggable;
	if (st->host->SetDraggable) st->host->SetDraggable(st->host->host, it.hostId, drag ? 1 : 0);
	if (st->host->SetSurfaceLayer) st->host->SetSurfaceLayer(st->host->host, it.hostId, EffectiveLayer(L, it));
}
static void ReapplyLayout(StickerState* st, const Layout& L) {
	for (const Item& it : L.items) ApplyAttrs(st, L, it);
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

static void BringPanel(StickerState* st, int panel) {
	if (!st->host->BringToFront) return;
	st->host->BringToFront(st->host->host, panel == kManager ? st->managerHostId : st->editorHostId);
	st->topPanel = panel;
}

// 重なり順を並びどおりに戻す。並び（レイアウトの順 → 各レイアウトの items の順）が正で、
// 基盤で掴んで手前に出た分・新しく出した分を、手前に出すのを順に呼び直して揃える。
// パネルは最後に出し、ステッカーの下に隠れないようにする。
static void ApplyOrderAll(StickerState* st) {
	if (!st->host->BringToFront) return;
	for (const Layout& L : st->layouts)
		for (const Item& it : L.items)
			if (it.hostId) st->host->BringToFront(st->host->host, it.hostId);
	const int top = st->topPanel;
	const int other = (top == kManager) ? kEditor : kManager;
	if (other == kManager ? st->managerVisible : st->editorVisible) BringPanel(st, other);
	if (top == kManager ? st->managerVisible : st->editorVisible) BringPanel(st, top);
}

// 出すべきか：編集中の物は必ず出す。「その他を隠す」の間は、編集中の物以外を出さない
static bool WantVisible(StickerState* st, const Layout& L) {
	if (IsEditing(st, L)) return true;
	if (st->editLayout >= 0 && st->hideOthers) return false;
	return L.shown;
}

// 表示の設定に合わせて、サーフェスを出し入れする（表示が変わる操作の後は必ずここを通す）
static void SyncVisibility(StickerState* st) {
	bool created = false;
	for (Layout& L : st->layouts) {
		const bool want = WantVisible(st, L);
		for (Item& it : L.items) {
			if (want && !it.hostId) { ShowItem(st, L, it); created = true; }
			else if (!want && it.hostId) HideItem(st, it);
		}
	}
	if (created) ApplyOrderAll(st);
}

// --- 保存と読み込み ---------------------------------------------------

// 表示の設定（どれを出すか・層の扱い）。レイアウトの中身とは別に持つ
static void SaveState(StickerState* st) {
	JsonWriter w;
	w.BeginObject();
	w.Int("version", 2);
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

static void SavePresets(StickerState* st) {
	JsonWriter w;
	w.BeginObject();
	w.BeginArray("presets");
	for (const Preset& p : st->presets) {
		w.BeginObject();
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
static bool WriteLayoutJson(const std::string& path, const std::string& name, bool imported, int edit,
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

static bool SaveLayout(StickerState* st, Layout& L) {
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
static void ParseItems(StickerState* st, const Json& j, Layout& L) {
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

static int FindLayout(StickerState* st, const std::string& name) {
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
static bool EnsureParsed(StickerState* st, Layout& L) {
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
static void QueueWarm(StickerState* st, const Layout& L) {
	for (const Item& it : L.items) st->warmQueue.push_back(it.sticker);
}

// 重ならない名前（name, name_2, name_3 ...）。レイアウトの名前とフォルダの両方を見る
static std::string UniqueLayoutName(StickerState* st, const std::string& base) {
	std::string name = base;
	for (int n = 2; FindLayout(st, name) >= 0 || Exists(LayoutDir(st, name)); ++n)
		name = base + "_" + std::to_string(n);
	return name;
}

// 以前の取り込み（imported/<名前>/）を layouts/ へ移す。受け取った物の印を付けて書き直す
static void MigrateImported(StickerState* st) {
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

static void LoadAllLayouts(StickerState* st) {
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
static void RestoreState(StickerState* st) {
	std::string text;
	if (!ReadTextFile(st->dir + "\\state.json", text)) return;
	Json j;
	if (!j.Parse(text)) return;
	const int n = j.ArrayCount("layouts");
	for (int i = 0; i < n; ++i) {
		char key[64];
		sprintf_s(key, "layouts.%d.", i);
		const std::string b = key;
		const int li = FindLayout(st, j.GetString(b + "name", ""));
		if (li < 0) continue;
		st->layouts[li].shown = j.GetBool(b + "shown", false);
		st->layouts[li].layerMode = LayerModeFromKey(j.GetString(b + "layer", "default"));
	}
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

static void LoadPresets(StickerState* st) {
	st->presets.clear();
	std::string text;
	Json j;
	if (!ReadTextFile(st->dir + "\\presets.json", text) || !j.Parse(text)) return;
	const int n = j.ArrayCount("presets");
	for (int i = 0; i < n && i < kPresetMax; ++i) {
		Preset p;
		char key[64];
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
}

// --- 「もう一度押すと実行」 --------------------------------------------

static void Disarm(StickerState* st) { st->armed = nullptr; }
// 1回目は構えるだけ（false）。同じボタンをもう一度押したら true
static bool ArmOrFire(StickerState* st, const UiButton& b, int panelHostId) {
	if (st->armed == &b) { Disarm(st); return true; }
	st->armed = &b;
	st->armedPanel = panelHostId;
	return false;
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

static void BrowseAction(StickerState* st) {
	char path[1024] = {};
	if (!st->host->OpenFileDialog) return;
	if (!st->host->OpenFileDialog(st->host->host, "すべて|*.*", path, sizeof(path))) return;
	st->actionField.text = path;
	st->actionField.caret = st->actionField.text.size();
}

static void CreateSticker(StickerState* st) {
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
	s.action = Trim(st->actionField.text);
	if (!CopyFileBytes(st->pickedPath, dir + "\\" + s.image)) { st->message = "画像を写せませんでした"; return; }
	WriteStickerJson(dir, s, name, false);
	st->stickers.push_back(s);

	st->pickedPath.clear();
	st->pickedW = st->pickedH = 0;
	st->nameField.text.clear();
	st->actionField.text.clear();
	st->message = "作りました：" + name;
}

// 自分のステッカー（削除済みを除く）の添字の並び。一覧の行と対応させる
static std::vector<int> OwnStickers(StickerState* st) {
	std::vector<int> out;
	for (size_t i = 0; i < st->stickers.size(); ++i)
		if (!st->stickers[i].removed && st->stickers[i].owner.empty()) out.push_back((int)i);
	return out;
}

// ステッカー単体の取り込み。自分の stickers/ に混ぜる（他の人の物として印を付ける）
static void ImportSticker(StickerState* st) {
	char path[1024] = {};
	if (!st->host->OpenFileDialog) return;
	if (!st->host->OpenFileDialog(st->host->host, "ステッカー|sticker.json", path, sizeof(path))) return;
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

static void DeleteSticker(StickerState* st) {
	const std::vector<int> own = OwnStickers(st);
	const int row = st->libList.selected;
	if (row < 0 || row >= (int)own.size()) { st->message = "選んでください"; return; }
	const int si = own[row];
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
	st->libList.selected = -1;
	st->message = "消しました：" + s.name;
}

// --- 配置タブ ---------------------------------------------------------

// 配置タブで貼れるステッカー（検索で絞る前）
//   自分のレイアウト               … 自分の stickers/
//   受け取った（自由に編集してよい） … 同梱の物 ＋ 自分の stickers/
//   受け取った（位置の調整だけ）     … 同梱の物だけ
//   他のレイアウトに同梱の物は、どこにも出さない
static std::vector<int> PlaceableStickers(StickerState* st) {
	std::vector<int> out;
	const Layout* L = Editing(st);
	if (!L) return out;
	for (size_t i = 0; i < st->stickers.size(); ++i) {
		const Sticker& s = st->stickers[i];
		if (s.removed) continue;
		const bool bundled = L->imported && !L->name.empty() && s.owner == L->name;
		const bool own = s.owner.empty() && !PositionOnly(*L);
		if (bundled || own) out.push_back((int)i);
	}
	return out;
}
static std::vector<int> FilteredStickers(StickerState* st) {
	std::vector<int> out;
	for (int i : PlaceableStickers(st))
		if (UiTextContains(st->stickers[i].name.c_str(), st->searchField.text.c_str())) out.push_back(i);
	return out;
}

// 配置レイヤーの行 ↔ items の添字（上の行ほど手前＝items の後ろ）
static int RowToItem(const Layout& L, int row) { return (int)L.items.size() - 1 - row; }
static int ItemToRow(const Layout& L, int item) { return item < 0 ? -1 : (int)L.items.size() - 1 - item; }

static void SelectItem(StickerState* st, int item) {
	st->selItem = item;
	st->shownValid = false;
	st->anchorDrop.Close();
}

static bool BeginEdit(StickerState* st, int layoutIndex) {
	if (layoutIndex < 0 || layoutIndex >= (int)st->layouts.size()) return false;
	if (!EnsureParsed(st, st->layouts[layoutIndex])) { st->message = "レイアウトを読めませんでした"; return false; }
	Layout* cur = Editing(st);
	if (cur && st->editLayout != layoutIndex && cur->dirty) {
		st->message = "編集中のレイアウトに保存していない変更があります。保存するか、閉じてから選んでください";
		return false;
	}
	// 何も貼っていない下書きから別の物へ移る時は、下書きを捨てる
	if (cur && st->editLayout != layoutIndex && cur->draft && cur->items.empty()) {
		const int d = st->editLayout;
		st->layouts.erase(st->layouts.begin() + d);
		st->editLayout = -1;
		if (layoutIndex > d) --layoutIndex;
		if (st->layoutList.selected == d) st->layoutList.selected = -1;
		else if (st->layoutList.selected > d) --st->layoutList.selected;
	}
	const int prev = st->editLayout;
	st->editLayout = layoutIndex;
	if (prev >= 0 && prev < (int)st->layouts.size() && prev != layoutIndex)
		ReapplyLayout(st, st->layouts[prev]);   // 前の物は触り方を戻す
	Layout& L = st->layouts[layoutIndex];
	SyncVisibility(st);
	ReapplyLayout(st, L);            // 編集中は全部掴める
	SelectItem(st, -1);
	st->layoutNameField.text = L.name;
	st->itemList.scroll = 0;
	st->editorVisible = true;
	st->tab = 1;
	Disarm(st);
	BringPanel(st, kEditor);
	return true;
}

// 新しいレイアウト（下書き）。名前は保存する時に決める
static void BeginDraft(StickerState* st) {
	Layout L;
	L.draft = true;
	L.parsed = true;
	L.shown = true;                  // 保存したら、そのまま飾られている状態にする
	st->layouts.push_back(L);
	BeginEdit(st, (int)st->layouts.size() - 1);
	st->message = "新しいレイアウトです。貼って、名前を決めて保存してください";
}

static void EndEdit(StickerState* st) {
	Layout* L = Editing(st);
	st->editLayout = -1;
	SelectItem(st, -1);
	st->itemReorder.Reset();
	if (L) ReapplyLayout(st, *L);
	SyncVisibility(st);              // 「その他を隠す」で隠していた物も戻る
}

// 保存した状態に戻す（下書きなら捨てる）。編集は終える
static void RevertEditing(StickerState* st) {
	Layout* L = Editing(st);
	if (!L) return;
	const int index = st->editLayout;
	EndEdit(st);
	Layout& R = st->layouts[index];
	for (Item& it : R.items) HideItem(st, it);
	if (R.draft) {
		st->layouts.erase(st->layouts.begin() + index);
		st->layoutList.selected = -1;
		return;
	}
	R.items = R.saved;               // 控えておいた保存の状態へ（読み直さない）
	R.dirty = false;
	SyncVisibility(st);
}

// 名前を変える（フォルダ・同梱のステッカーの持ち主・プリセットの中の名前も揃える）
static bool RenameLayout(StickerState* st, Layout& L, const std::string& name) {
	if (L.legacy) {   // 古い形はファイル1つ。新しい名前のフォルダへ保存し直すので、古い方は消す
		DeleteFileW(ToWide(LayoutsRoot(st) + "\\" + L.name + ".json").c_str());
		L.legacy = false;
	}
	if (!L.draft && !L.name.empty() && Exists(LayoutDir(st, L.name))) {
		if (!MoveDir(LayoutDir(st, L.name), LayoutDir(st, name))) return false;
	}
	if (!L.name.empty()) {
		for (Sticker& s : st->stickers) if (s.owner == L.name) s.owner = name;
		bool presetChanged = false;
		for (Preset& p : st->presets)
			for (PresetEntry& e : p.layouts)
				if (e.name == L.name) { e.name = name; presetChanged = true; }
		if (presetChanged) SavePresets(st);
		for (std::string& r : st->recent) if (r == L.name) r = name;
	}
	L.name = name;
	return true;
}

static void SaveEditing(StickerState* st) {
	Layout* L = Editing(st);
	if (!L) return;
	const std::string name = Trim(st->layoutNameField.text);
	if (name.empty()) { st->message = "レイアウトの名前を入れてください"; return; }
	if (name != L->name) {
		const int other = FindLayout(st, name);
		if ((other >= 0 && &st->layouts[other] != L) || Exists(LayoutDir(st, name))) {
			st->message = "同じ名前のレイアウトがあります";
			return;
		}
		if (!RenameLayout(st, *L, name)) { st->message = "名前を変えられませんでした（フォルダを開いていませんか）"; return; }
	}
	st->layoutNameField.text = L->name;
	st->message = SaveLayout(st, *L) ? "保存しました：" + L->name : "保存できませんでした";
	SaveState(st);
	Disarm(st);
}

static void AddItem(StickerState* st) {
	Layout* L = Editing(st);
	if (!L) return;
	const std::vector<int> list = FilteredStickers(st);
	const int row = st->placeLibList.selected;
	if (row < 0 || row >= (int)list.size()) { st->message = "貼るステッカーを選んでください"; return; }
	Item it;
	it.sticker = list[row];
	it.pl.anchor = Anchor::Center;   // まず画面の真ん中に出す。あとはマウスや数値で動かす
	L->items.push_back(it);
	ShowItem(st, *L, L->items.back());
	ApplyOrderAll(st);
	SelectItem(st, (int)L->items.size() - 1);
	st->itemList.scroll = 0;         // 一番上（一番手前）に入る
	L->dirty = true;
}

static void RemoveItem(StickerState* st) {
	Layout* L = Editing(st);
	Item* it = Selected(st);
	if (!L || !it) { st->message = "外す物を選んでください"; return; }
	HideItem(st, *it);
	L->items.erase(L->items.begin() + st->selItem);
	SelectItem(st, -1);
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
	if (!L || !it || PositionOnly(*L)) return;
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

// 重なり順を動かす（items の添字 from → to）。選んでいる物は付いていく
static void MoveItemOrder(StickerState* st, int from, int to) {
	Layout* L = Editing(st);
	if (!L || from == to) return;
	const int n = (int)L->items.size();
	if (from < 0 || to < 0 || from >= n || to >= n) return;
	UiMoveItem(L->items, from, to);
	int sel = st->selItem;
	if (sel == from) sel = to;
	else if (from < sel && sel <= to) --sel;
	else if (to <= sel && sel < from) ++sel;
	st->selItem = sel;
	ApplyOrderAll(st);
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
	if (!st->anchorDrop.open) st->anchorDrop.selected = AnchorIndex(p.anchor);
	st->shownPl = p;
	st->shownValid = true;
}

// --- 画面に貼った物を押した・離した -------------------------------------
//   編集中のレイアウトの物 … 押したら選ぶ。動かして離したら、必要なら基準を付け替える
//   それ以外の物           … 動かさずに離したらクリック（開く物があれば開く）
//   どちらも、離した後に重なり順を並びどおりに戻す（基盤で掴むと手前に出るため）

// カーソルの下の一番手前の物
static bool ItemUnderCursor(StickerState* st, int& li, int& ii) {
	for (int l = (int)st->layouts.size() - 1; l >= 0; --l) {
		const Layout& L = st->layouts[l];
		for (int i = (int)L.items.size() - 1; i >= 0; --i) {
			const Item& it = L.items[i];
			if (!it.hostId) continue;
			int lx = 0, ly = 0;
			const bool inside = st->host->GetCursorLocal
				&& st->host->GetCursorLocal(st->host->host, it.hostId, &lx, &ly) != 0;
			if (!inside) continue;
			if (st->host->IsTopmostAt && st->host->IsTopmostAt(st->host->host, it.hostId) == 0) continue;
			li = l; ii = i;
			return true;
		}
	}
	return false;
}
static bool FindByHostId(StickerState* st, int hostId, int& li, int& ii) {
	for (int l = 0; l < (int)st->layouts.size(); ++l)
		for (int i = 0; i < (int)st->layouts[l].items.size(); ++i)
			if (st->layouts[l].items[i].hostId == hostId) { li = l; ii = i; return true; }
	return false;
}

static void UpdateCanvas(StickerState* st, bool pressed, bool released) {
	if (pressed) {
		st->pressHostId = 0;
		int li = -1, ii = -1;
		if (ItemUnderCursor(st, li, ii)) {
			Item& it = st->layouts[li].items[ii];
			SyncItem(st, it);
			st->pressHostId = it.hostId;
			st->pressPl = it.pl;
			if (li == st->editLayout) {
				SelectItem(st, ii);
				st->itemList.scroll = 0;
				const int row = ItemToRow(st->layouts[li], ii);
				const int vis = st->itemList.VisibleRows();
				if (row >= vis) st->itemList.scroll = row - vis + 1;   // 選んだ行が見えるように
			}
		}
	}
	if (!released || !st->pressHostId) return;

	int li = -1, ii = -1;
	const int pressed_ = st->pressHostId;
	st->pressHostId = 0;
	if (!FindByHostId(st, pressed_, li, ii)) return;
	Layout& L = st->layouts[li];
	Item& it = L.items[ii];
	SyncItem(st, it);
	const Placement& a = st->pressPl;
	const bool moved = it.pl.offX != a.offX || it.pl.offY != a.offY || it.pl.anchor != a.anchor;
	if (IsEditing(st, L)) {
		if (moved) {
			L.dirty = true;
			if (st->autoAnchor && st->selItem == ii) SnapSelected(st);   // 動かした時だけ、近い基準に付け替える
		}
	}
	else if (!moved && it.interact != kNoTouch) {
		int l2 = -1, i2 = -1;   // 離した時もその物の上にいる時だけ（外へ逃がせばやめられる）
		if (ItemUnderCursor(st, l2, i2) && l2 == li && i2 == ii) RunAction(st, st->stickers[it.sticker]);
	}
	ApplyOrderAll(st);
}

// --- ステッカー管理 ----------------------------------------------------

// 最近使った物の先頭へ
static void TouchRecent(StickerState* st, const std::string& name) {
	auto& r = st->recent;
	for (size_t i = 0; i < r.size(); ++i) if (r[i] == name) { r.erase(r.begin() + i); break; }
	r.insert(r.begin(), name);
	if ((int)r.size() > kRecentMax) r.resize(kRecentMax);
}

// 出す・隠すの設定を変える。出す時は、初めてなら中身を読み、読んであれば保存した位置へ戻す
//（隠している間も読んだ物は残すので、読み直さない）。サーフェスの出し入れは SyncVisibility で
static void SetShown(StickerState* st, Layout& L, bool on) {
	if (L.draft || L.shown == on) return;
	L.shown = on;
	if (!on) return;
	if (!EnsureParsed(st, L)) { L.shown = false; st->message = "レイアウトを読めませんでした：" + L.name; return; }
	bool onScreen = false;
	for (const Item& it : L.items) if (it.hostId) { onScreen = true; break; }
	if (!onScreen && !IsEditing(st, L)) L.items = L.saved;   // 動かした位置などを、保存した状態に戻す
	TouchRecent(st, L.name);
}

static Layout* ManagerSelected(StickerState* st) {
	const int i = st->layoutList.selected;
	return (i >= 0 && i < (int)st->layouts.size()) ? &st->layouts[i] : nullptr;
}

static void ToggleShown(StickerState* st, int index) {
	if (index < 0 || index >= (int)st->layouts.size()) return;
	Layout& L = st->layouts[index];
	if (L.draft) { st->message = "名前を決めて保存すると、飾れるようになります"; return; }
	SetShown(st, L, !L.shown);
	SyncVisibility(st);
	SaveState(st);
}

static void CycleLayerMode(StickerState* st) {
	Layout* L = ManagerSelected(st);
	if (!L) { st->message = "レイアウトを選んでください"; return; }
	L->layerMode = (L->layerMode + 1) % 3;
	ReapplyLayout(st, *L);
	SaveState(st);       // 表示の設定なので、レイアウトの中身（編集中の変更）は保存しない
}

static void DeleteLayout(StickerState* st) {
	const int i = st->layoutList.selected;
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
	st->layoutList.selected = -1;
	SaveState(st);
	st->message = "消しました：" + label;
}

// レイアウトをステッカーごと取り込む。layouts/<名前>/ に置き、同梱の物は stickers/ に入れる
static void ImportLayout(StickerState* st) {
	char path[1024] = {};
	if (!st->host->OpenFileDialog) return;
	if (!st->host->OpenFileDialog(st->host->host, "レイアウト|layout.json", path, sizeof(path))) return;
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
	st->layoutList.selected = (int)st->layouts.size() - 1;
	st->message = std::string("取り込みました：") + name
		+ (L.edit == kEditFree ? "（自由に編集できます）" : "（位置の調整だけできます）");
}

// 書き出す前の確認。書き出せるなら true
static bool CanExport(StickerState* st) {
	Layout* L = ManagerSelected(st);
	if (!L) { st->message = "レイアウトを選んでください"; return false; }
	if (!EnsureParsed(st, *L)) { st->message = "レイアウトを読めませんでした"; return false; }
	if (L->draft || L->dirty) { st->message = "保存してから書き出してください"; return false; }
	if (PositionOnly(*L)) { st->message = "「位置の調整だけ」で受け取ったレイアウトは書き出せません"; return false; }
	if (L->items.empty()) { st->message = "何も貼っていないレイアウトです"; return false; }
	return true;
}

// exports/<名前>/ に layout.json と、使っているステッカー（stickers/<名前>/）を置き、フォルダを開く。
// 受け取った人は、これを丸ごと渡されて「インポート」で取り込む
static void ExportLayout(StickerState* st, int rule) {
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
		+ (rule == kEditFree ? "（自由に編集してよい）" : "（位置の調整だけ）");
}

// --- プリセット ---------------------------------------------------------

static Preset CaptureShown(StickerState* st) {
	Preset p;
	for (const Layout& L : st->layouts)
		if (!L.draft && L.shown) p.layouts.push_back(PresetEntry{ L.name, L.layerMode });
	return p;
}

static void AddPreset(StickerState* st) {
	if ((int)st->presets.size() >= kPresetMax) { st->message = "プリセットは " + std::to_string(kPresetMax) + " 個までです"; return; }
	st->presets.push_back(CaptureShown(st));
	st->selPreset = (int)st->presets.size() - 1;
	SavePresets(st);
	st->message = "今の表示を " + std::to_string(st->selPreset + 1) + " 番に残しました";
}

static void OverwritePreset(StickerState* st) {
	if (st->selPreset < 0 || st->selPreset >= (int)st->presets.size()) { st->message = "番号を選んでください"; return; }
	st->presets[st->selPreset] = CaptureShown(st);
	SavePresets(st);
	st->message = "今の表示で " + std::to_string(st->selPreset + 1) + " 番を上書きしました";
}

static void DeletePreset(StickerState* st) {
	if (st->selPreset < 0 || st->selPreset >= (int)st->presets.size()) { st->message = "番号を選んでください"; return; }
	if (!ArmOrFire(st, st->btnPresetDelete, st->managerHostId)) {
		st->message = "もう一度押すと " + std::to_string(st->selPreset + 1) + " 番を消します（後ろの番号が1つずつ詰まります）";
		return;
	}
	st->presets.erase(st->presets.begin() + st->selPreset);
	st->message = std::to_string(st->selPreset + 1) + " 番を消しました";
	st->selPreset = -1;
	SavePresets(st);
}

// 呼び出し：プリセットの物だけを出す（他は隠す）
static void RecallPreset(StickerState* st, int index) {
	if (index < 0 || index >= (int)st->presets.size()) { st->message = "番号を選んでください"; return; }
	const Preset& p = st->presets[index];
	for (Layout& L : st->layouts) {
		if (L.draft) continue;
		bool on = false;
		for (const PresetEntry& e : p.layouts)
			if (e.name == L.name) { on = true; L.layerMode = e.layerMode; }
		SetShown(st, L, on);
		ReapplyLayout(st, L);
	}
	SyncVisibility(st);
	SaveState(st);
	st->message = std::to_string(index + 1) + " 番を呼び出しました";
}

// ホットキー：プリセットの物を出す／隠す（他のレイアウトには触らない）。
// 全部出ていれば隠し、1つでも出ていなければ全部出す
static void TogglePreset(StickerState* st, int index) {
	if (index < 0 || index >= (int)st->presets.size()) return;
	const Preset& p = st->presets[index];
	bool allShown = true, any = false;
	for (const PresetEntry& e : p.layouts) {
		const int li = FindLayout(st, e.name);
		if (li < 0) continue;
		any = true;
		if (!st->layouts[li].shown) allShown = false;
	}
	if (!any) return;
	for (const PresetEntry& e : p.layouts) {
		const int li = FindLayout(st, e.name);
		if (li < 0) continue;
		Layout& L = st->layouts[li];
		if (!allShown) L.layerMode = e.layerMode;
		SetShown(st, L, !allShown);
		ReapplyLayout(st, L);
	}
	SyncVisibility(st);
	SaveState(st);
}

static std::string PresetSummary(StickerState* st, int index) {
	if (index < 0 || index >= (int)st->presets.size()) return std::string();
	const Preset& p = st->presets[index];
	std::string s = std::to_string(index + 1) + " 番：";
	if (p.layouts.empty()) return s + "（何も出さない）";
	for (size_t i = 0; i < p.layouts.size(); ++i) {
		if (i) s += "、";
		s += p.layouts[i].name;
		if (p.layouts[i].layerMode != kLayerDefault) s += std::string("（") + kLayerModeShort[p.layouts[i].layerMode] + "）";
		if (FindLayout(st, p.layouts[i].name) < 0) s += "（見つからない）";
	}
	return s;
}

// --- コールバック -----------------------------------------------------

// 作成タブの「Size W × H px  × [倍率]  ＝ …」の欄の位置。文字の幅に合わせて詰める（描く時に決まる）
static const int kSizeRowY = 108;

static void Sticker_OnInit(void* self, const HostApi* host) {
	StickerState* st = (StickerState*)self;
	st->host = host;
	st->stickers.clear();
	st->layouts.clear();
	st->presets.clear();
	st->recent.clear();
	st->warmQueue.clear();
	st->nextLocalId = kFirstItemId;
	st->managerVisible = false;      // ホットキーで出す（出しっぱなしは邪魔）
	st->editorVisible = false;
	st->editLayout = -1;
	st->selItem = -1;
	st->armed = nullptr;

	char buf[1024] = {};
	if (host->GetPluginDir && host->GetPluginDir(host->host, buf, sizeof(buf))) st->dir = buf;

	st->managerHostId = host->CreateSurface(host->host, kManager, Placement{ Anchor::TopLeft, 60, 60, kManagerW, kManagerH });
	st->editorHostId = host->CreateSurface(host->host, kEditor, Placement{ Anchor::TopLeft, 60 + kManagerW + 20, 60, kEditorW, kEditorH });

	// --- ステッカー管理の配置
	{
		const int W = kManagerW;
		st->layoutList.rect = RECT{ 10, 34, W - 10, 34 + 28 * 6 };
		st->layoutList.rowHeight = 28;
		int y = 210;
		st->btnLayerMode.rect = RECT{ 10, y, 150, y + 28 };
		st->btnEdit.rect = RECT{ 155, y, 240, y + 28 };
		st->btnDelLayout.rect = RECT{ 245, y, W - 10, y + 28 };   y += 36;
		st->btnImportLayout.rect = RECT{ 10, y, 165, y + 28 };
		st->btnExport.rect = RECT{ 175, y, W - 10, y + 28 };
		st->btnExportFree.rect = RECT{ 10, y, 130, y + 28 };
		st->btnExportPosition.rect = RECT{ 135, y, 255, y + 28 };
		st->btnExportCancel.rect = RECT{ 260, y, W - 10, y + 28 }; y += 36;
		st->btnOpenEditor.rect = RECT{ 130, y, W - 10, y + 28 };  y += 40;
		// プリセット：「プリセット」の文字の右に番号の枠、右端に＋
		st->presetStrip = RECT{ 96, y, W - 10 - 34, y + 28 };
		st->btnPresetAdd.rect = RECT{ W - 10 - 30, y, W - 10, y + 28 }; y += 34;
		st->btnPresetRecall.rect = RECT{ 10, y, 110, y + 28 };
		st->btnPresetSave.rect = RECT{ 115, y, 225, y + 28 };
		st->btnPresetDelete.rect = RECT{ 230, y, W - 10, y + 28 };
		const int slotW = 30, gap = 4;
		const int slots = (int)(st->presetStrip.right - st->presetStrip.left + gap) / (slotW + gap);
		st->presetSlots.assign((size_t)(slots > 0 ? slots : 1), UiButton{});
		for (int i = 0; i < (int)st->presetSlots.size(); ++i) {
			const int x = (int)st->presetStrip.left + i * (slotW + gap);
			st->presetSlots[i].rect = RECT{ x, y - 34, x + slotW, y - 34 + 28 };
		}
	}

	// --- ステッカー作成の配置
	{
		const int W = kEditorW;
		st->btnTabCreate.rect = RECT{ 10, 34, 110, 62 };
		st->btnTabPlace.rect = RECT{ 115, 34, 215, 62 };
		st->btnCloseEditor.rect = RECT{ W - 90, 34, W - 10, 62 };

		// 作成タブ
		int y = 72;
		st->btnPick.rect = RECT{ 10, y, W - 10, y + 28 };           y = kSizeRowY;
		st->scaleField.rect = RECT{ 200, y, 264, y + 26 };          y += 34;   // 横の位置は描く時に詰める
		st->nameField.rect = RECT{ 10, y, W - 10, y + 28 };         y += 34;
		st->actionField.rect = RECT{ 10, y, W - 90, y + 28 };
		st->btnBrowseAction.rect = RECT{ W - 84, y, W - 10, y + 28 }; y += 36;
		st->btnCreate.rect = RECT{ 10, y, 235, y + 28 };
		st->btnDeleteSticker.rect = RECT{ 245, y, W - 10, y + 28 }; y += 38;
		st->libList.rect = RECT{ 10, y, W - 10, y + 36 * 8 };
		st->libList.rowHeight = 36;                                 y += 36 * 8 + 8;
		st->btnImportSticker.rect = RECT{ 10, y, 235, y + 28 };
		st->btnRescan.rect = RECT{ 245, y, W - 10, y + 28 };
		st->scaleField.text = "1.0";
		st->scaleField.maxChars = 8;
		st->scaleField.allowIme = false;
		st->scaleField.accept = UiAcceptNumber;
		st->nameField.maxChars = 32;
		st->nameField.accept = UiAcceptFileName;
		st->actionField.maxChars = 260;

		// 配置タブ
		y = 70;
		st->layoutNameField.rect = RECT{ 56, y, 250, y + 28 };
		st->btnOthers.rect = RECT{ 256, y, 366, y + 28 };
		st->btnSave.rect = RECT{ 372, y, W - 10, y + 28 };          y = 128;
		st->searchField.rect = RECT{ 10, y, 235, y + 26 };
		st->itemList.rect = RECT{ 250, y, W - 10, y + 28 * 6 };
		st->itemList.rowHeight = 28;
		st->placeLibList.rect = RECT{ 10, y + 32, 235, y + 32 + 34 * 4 };
		st->placeLibList.rowHeight = 34;                            y += 28 * 6 + 8;
		st->btnAdd.rect = RECT{ 10, y, 235, y + 28 };
		st->btnRemoveItem.rect = RECT{ 250, y, W - 10, y + 28 };    y += 34;
		st->btnFront.rect = RECT{ 10, y, 235, y + 28 };
		st->btnBack.rect = RECT{ 250, y, W - 10, y + 28 };          y += 42;
		st->anchorDrop.rect = RECT{ 10, y, 235, y + 28 };
		st->anchorDrop.count = 9;
		st->anchorDrop.rowHeight = 24;
		st->anchorDrop.limitBottom = kEditorH;
		st->xField.rect = RECT{ 280, y, 360, y + 28 };
		st->yField.rect = RECT{ 390, y, W - 10, y + 28 };           y += 34;
		st->btnAutoAnchor.rect = RECT{ 160, y, 235, y + 28 };
		st->itemScaleField.rect = RECT{ 340, y, W - 10, y + 28 };   y += 50;
		st->btnInteract.rect = RECT{ 10, y, 235, y + 28 };
		st->btnLayer.rect = RECT{ 250, y, W - 10, y + 28 };
		st->layoutNameField.maxChars = 32;
		st->layoutNameField.accept = UiAcceptFileName;              // フォルダ名になる
		st->searchField.maxChars = 32;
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
	MigrateImported(st);
	LoadAllLayouts(st);
	RestoreState(st);
	LoadPresets(st);

	// 表示中の物は中身を読む。残りは最近使った順に、合わせて kKeepLoaded 個まで先に読んでおく
	// （画像は OnUpdate で1枚ずつ温める）。それ以外は使う時に読む
	int loaded = 0;
	for (Layout& L : st->layouts) {
		if (!L.shown) continue;
		if (EnsureParsed(st, L)) ++loaded;
		else L.shown = false;
	}
	for (const std::string& name : st->recent) {
		if (loaded >= kKeepLoaded) break;
		const int li = FindLayout(st, name);
		if (li < 0 || st->layouts[li].parsed) continue;
		if (EnsureParsed(st, st->layouts[li])) { QueueWarm(st, st->layouts[li]); ++loaded; }
	}
	SyncVisibility(st);
	SaveState(st);       // 以前の形の state.json を新しい形にしておく
}

static void Sticker_OnShutdown(void* self) {
	StickerState* st = (StickerState*)self;
	st->layouts.clear();     // サーフェスは基盤が片付ける
	st->stickers.clear();
	st->presets.clear();
}

// ホットキー：preset1〜5 はプリセットの出し入れ。それ以外は「使う時」の入口＝管理画面の出し入れ
static void Sticker_OnHotkey(void* self, const char* id) {
	StickerState* st = (StickerState*)self;
	if (!id) return;
	const std::string s = id;
	if (s.size() == 7 && s.compare(0, 6, "preset") == 0 && s[6] >= '1' && s[6] <= '0' + kPresetHotkeys) {
		TogglePreset(st, s[6] - '1');
		return;
	}
	st->managerVisible = !st->managerVisible;
	if (st->managerVisible) BringPanel(st, kManager);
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

// カーソルを乗せた物の説明を控える
static void Hint(std::string& out, const UiButton& b, const char* text) { if (b.hovered) out = text; }

static void WheelList(StickerState* st, UiList& l, int mx, int my) {
	if (!st->host->GetWheel || !UiHit(l.rect, mx, my)) return;
	const int n = st->host->GetWheel(st->host->host);
	if (n != 0) l.ScrollBy(-n);
}

static void UpdateManager(StickerState* st, int mx, int my, bool down, bool pressed, bool released) {
	std::string& hint = st->managerHint;
	hint.clear();

	st->layoutList.count = (int)st->layouts.size();
	const int row = st->layoutList.Update(mx, my, pressed);
	if (row >= 0) st->exportPicking = false;                                  // 選び直したら書き出しはやめる
	if (row >= 0 && mx < st->layoutList.rect.left + 28) ToggleShown(st, row);   // 左の●○を押した
	WheelList(st, st->layoutList, mx, my);
	if (UiHit(st->layoutList.rect, mx, my)) hint = "左の●○で 出す／隠す。行を選んで、下のボタンで操作します";

	if (st->btnLayerMode.Update(mx, my, down, pressed, released)) CycleLayerMode(st);
	Hint(hint, st->btnLayerMode, "層の扱い。規定＝1枚ごとの設定のまま／Overlay＝全部手前／Desktop＝全部デスクトップ");
	if (st->btnEdit.Update(mx, my, down, pressed, released)) {
		if (st->layoutList.selected >= 0) BeginEdit(st, st->layoutList.selected);
		else st->message = "レイアウトを選んでください";
	}
	Hint(hint, st->btnEdit, "選んだレイアウトを「ステッカー作成」の配置タブで編集します");
	if (st->btnDelLayout.Update(mx, my, down, pressed, released)) DeleteLayout(st);
	Hint(hint, st->btnDelLayout, "選んだレイアウトを消します（2回押し）");

	if (st->exportPicking) {
		if (st->btnExportFree.Update(mx, my, down, pressed, released)) { st->exportPicking = false; ExportLayout(st, kEditFree); }
		Hint(hint, st->btnExportFree, "受け取った人は、自分のレイアウトと同じように編集でき、自分のステッカーも足せます");
		if (st->btnExportPosition.Update(mx, my, down, pressed, released)) { st->exportPicking = false; ExportLayout(st, kEditPosition); }
		Hint(hint, st->btnExportPosition, "受け取った人は、同梱のステッカーの貼り外しと、位置・重なり順の調整だけできます");
		if (st->btnExportCancel.Update(mx, my, down, pressed, released)) st->exportPicking = false;
		if (hint.empty()) hint = "受け取った人が、どこまで変えてよいかを選んでください";
	}
	else {
		if (st->btnImportLayout.Update(mx, my, down, pressed, released)) ImportLayout(st);
		Hint(hint, st->btnImportLayout, "書き出されたレイアウト（layout.json）を、ステッカーごと取り込みます");
		if (st->btnExport.Update(mx, my, down, pressed, released) && CanExport(st)) st->exportPicking = true;
		Hint(hint, st->btnExport, "選んだレイアウトを、使っているステッカーごと exports\\ に書き出します");
	}

	if (st->btnOpenEditor.Update(mx, my, down, pressed, released)) {
		st->editorVisible = true;
		BringPanel(st, kEditor);
	}
	Hint(hint, st->btnOpenEditor, "ステッカーを作る・レイアウトを新しく作る画面を出します");

	// プリセット：番号を押すと選ぶ。ホイールで番号を送る
	const int total = (int)st->presets.size();
	const int slots = (int)st->presetSlots.size();
	if (st->host->GetWheel && UiHit(st->presetStrip, mx, my)) {
		const int n = st->host->GetWheel(st->host->host);
		st->presetScroll -= n;
	}
	const int maxScroll = total - slots > 0 ? total - slots : 0;
	if (st->presetScroll > maxScroll) st->presetScroll = maxScroll;
	if (st->presetScroll < 0) st->presetScroll = 0;
	st->hoverPreset = -1;
	for (int i = 0; i < slots; ++i) {
		const int p = st->presetScroll + i;
		if (p >= total) { st->presetSlots[i].hovered = false; continue; }
		if (st->presetSlots[i].Update(mx, my, down, pressed, released)) st->selPreset = p;
		if (st->presetSlots[i].hovered) st->hoverPreset = p;
	}
	if (st->hoverPreset >= 0) hint = PresetSummary(st, st->hoverPreset);
	if (st->btnPresetAdd.Update(mx, my, down, pressed, released)) {
		AddPreset(st);
		if (st->selPreset >= st->presetScroll + slots) st->presetScroll = st->selPreset - slots + 1;
	}
	Hint(hint, st->btnPresetAdd, "今出しているレイアウトの組み合わせを、新しい番号に残します");
	if (st->btnPresetRecall.Update(mx, my, down, pressed, released)) RecallPreset(st, st->selPreset);
	Hint(hint, st->btnPresetRecall, "選んだ番号のレイアウトだけを出します（他は隠します）");
	if (st->btnPresetSave.Update(mx, my, down, pressed, released)) OverwritePreset(st);
	Hint(hint, st->btnPresetSave, "選んだ番号を、今出している組み合わせで上書きします");
	if (st->btnPresetDelete.Update(mx, my, down, pressed, released)) DeletePreset(st);
	Hint(hint, st->btnPresetDelete, "選んだ番号を消します（2回押し）。1〜5番はホットキーで出し入れできます");
}

static void UpdateCreateTab(StickerState* st, int mx, int my, bool down, bool pressed, bool released) {
	std::string& hint = st->editorHint;
	st->scaleField.Update(mx, my, down, pressed, released);
	st->nameField.Update(mx, my, down, pressed, released);
	st->actionField.Update(mx, my, down, pressed, released);
	if (st->btnPick.Update(mx, my, down, pressed, released)) PickImage(st);
	Hint(hint, st->btnPick, "ステッカーにする画像（PNG・JPG・GIF・BMP）を選びます。元の解像度のまま持ちます");
	if (UiHit(st->scaleField.rect, mx, my)) hint = "基本の倍率。貼る時の倍率は、これにさらに掛かります";
	if (UiHit(st->actionField.rect, mx, my))
		hint = "クリックした時に開くWebページ（https://…）やファイル・アプリ。空なら何もしません";
	if (st->btnBrowseAction.Update(mx, my, down, pressed, released)) BrowseAction(st);
	Hint(hint, st->btnBrowseAction, "クリックで開くファイル・アプリを選びます");
	if (st->btnCreate.Update(mx, my, down, pressed, released)) CreateSticker(st);
	Hint(hint, st->btnCreate, "選んだ画像からステッカーを作ります");
	if (st->btnDeleteSticker.Update(mx, my, down, pressed, released)) DeleteSticker(st);
	Hint(hint, st->btnDeleteSticker, "選んだステッカーを消します（2回押し。使っているレイアウトがあれば消せません）");

	const std::vector<int> own = OwnStickers(st);
	st->libList.count = (int)own.size();
	st->libList.Update(mx, my, pressed);
	WheelList(st, st->libList, mx, my);
	if (st->libList.hoveredRow >= 0 && st->libList.hoveredRow < (int)own.size()) {
		const Sticker& s = st->stickers[own[st->libList.hoveredRow]];
		char buf[96];
		sprintf_s(buf, "Size %d × %d px  × %s", s.srcW, s.srcH, FormatScale(s.scale).c_str());
		hint = s.name + (s.imported ? "（取込）" : "") + "  " + buf
			+ (s.action.empty() ? std::string() : "\nクリックで開く：" + s.action);
	}
	if (st->btnImportSticker.Update(mx, my, down, pressed, released)) ImportSticker(st);
	Hint(hint, st->btnImportSticker, "他の人のステッカー（sticker.json）を、自分のステッカーに取り込みます");
	if (st->btnRescan.Update(mx, my, down, pressed, released)) {
		// 増えた物だけ足す（消えた物は「削除」で。添字が変わると貼ってある物が迷子になる）
		const int added = LoadStickersIn(st, StickersRoot(st), "");
		st->message = "リロードしました（" + std::to_string(added) + " 件追加）";
	}
	Hint(hint, st->btnRescan, "stickers\\ フォルダに手で置いた物を読み込みます");
}

static void UpdatePlaceTab(StickerState* st, int mx, int my, bool down, bool pressed, bool released, double deltaMs) {
	std::string& hint = st->editorHint;
	if (!Editing(st)) BeginDraft(st);   // 編集中の物が無ければ、新しいレイアウトから始める
	Layout* L = Editing(st);
	if (!L) return;
	const bool full = !PositionOnly(*L);
	Item* it = Selected(st);

	// プルダウンは他より先に見る。開いている間の押下は、下の部品に渡さない
	if (it) {
		const int a = st->anchorDrop.Update(mx, my, pressed);
		if (a >= 0) ChangeAnchor(st, AnchorAt(a));
		if (st->anchorDrop.consumed) pressed = false;
		if (st->anchorDrop.open) hint = "基準。画面のどの隅・辺からの位置で持つかを選びます（見た目の位置は変わりません）";
	}

	st->layoutNameField.Update(mx, my, down, pressed, released);
	if (UiHit(st->layoutNameField.rect, mx, my)) hint = "レイアウトの名前。保存する時にこの名前になります";
	if (st->btnOthers.Update(mx, my, down, pressed, released)) {
		st->hideOthers = !st->hideOthers;
		SyncVisibility(st);
	}
	Hint(hint, st->btnOthers, "編集中のレイアウト以外を 出す／隠す（表示の設定は変わりません）");
	if (st->btnSave.Update(mx, my, down, pressed, released)) SaveEditing(st);
	Hint(hint, st->btnSave, "このレイアウトを保存します");

	// ステッカーリスト（検索で絞る）
	st->searchField.Update(mx, my, down, pressed, released);
	if (UiHit(st->searchField.rect, mx, my)) hint = "名前の一部で絞り込みます（大文字小文字・かなカナは区別しません）";
	const std::vector<int> lib = FilteredStickers(st);
	st->placeLibList.count = (int)lib.size();
	if (st->placeLibList.selected >= st->placeLibList.count) st->placeLibList.selected = -1;
	st->placeLibList.ScrollBy(0);
	st->placeLibList.Update(mx, my, pressed);
	WheelList(st, st->placeLibList, mx, my);

	// 配置レイヤー（上ほど手前）。長押しで並べ替え
	st->itemList.count = (int)L->items.size();
	st->itemList.selected = ItemToRow(*L, st->selItem);
	const int picked = st->itemList.Update(mx, my, pressed);
	if (picked >= 0) SelectItem(st, RowToItem(*L, picked));
	int fromRow = -1, toRow = -1;
	if (st->itemReorder.Update(st->itemList, mx, my, down, pressed, released, deltaMs, fromRow, toRow))
		MoveItemOrder(st, RowToItem(*L, fromRow), RowToItem(*L, toRow));
	WheelList(st, st->itemList, mx, my);
	if (UiHit(st->itemList.rect, mx, my)) hint = "上ほど手前に重なります。長押しして上下に動かすと並べ替えられます";

	if (st->btnAdd.Update(mx, my, down, pressed, released)) AddItem(st);
	Hint(hint, st->btnAdd, "選んだステッカーを画面の真ん中に貼ります。マウスで動かせます");
	if (st->btnRemoveItem.Update(mx, my, down, pressed, released)) RemoveItem(st);
	Hint(hint, st->btnRemoveItem, "選んだ1枚を外します");
	if (st->btnFront.Update(mx, my, down, pressed, released) && it) MoveItemOrder(st, st->selItem, st->selItem + 1);
	Hint(hint, st->btnFront, "選んだ1枚を1つ手前へ");
	if (st->btnBack.Update(mx, my, down, pressed, released) && it) MoveItemOrder(st, st->selItem, st->selItem - 1);
	Hint(hint, st->btnBack, "選んだ1枚を1つ奥へ");
	it = Selected(st);   // 並べ替えで添字が動いている
	if (!it) return;

	st->xField.Update(mx, my, down, pressed, released);
	st->yField.Update(mx, my, down, pressed, released);
	if (UiHit(st->xField.rect, mx, my) || UiHit(st->yField.rect, mx, my))
		hint = "基準からの位置（px）。右・下の基準は端からの距離、中央は真ん中からのずれです";
	if (st->btnAutoAnchor.Update(mx, my, down, pressed, released)) st->autoAnchor = !st->autoAnchor;
	Hint(hint, st->btnAutoAnchor, "マウスで動かして離した時に、近い基準に付け替えます（画面の大きさが変わっても位置が崩れにくい）");
	if (!full) return;
	st->itemScaleField.Update(mx, my, down, pressed, released);
	if (UiHit(st->itemScaleField.rect, mx, my)) hint = "この1枚の倍率（ステッカーの基本の倍率に掛かります）";
	if (st->btnInteract.Update(mx, my, down, pressed, released)) {
		it->interact = NextInteract(it->interact);
		ApplyAttrs(st, *L, *it);
		L->dirty = true;
	}
	Hint(hint, st->btnInteract, "通常＝クリックできる／クリック無視＝クリックが下へ抜ける／動かせる＝マウスで動かせる");
	if (st->btnLayer.Update(mx, my, down, pressed, released)) {
		if (L->layerMode != kLayerDefault) st->message = "層は管理画面で「層：規定」の時だけ1枚ごとに変えられます";
		else {
			it->layer = (it->layer == MS_LAYER_DESKTOP) ? MS_LAYER_OVERLAY : MS_LAYER_DESKTOP;
			ApplyAttrs(st, *L, *it);
			L->dirty = true;
		}
	}
	Hint(hint, st->btnLayer, "Overlay＝いつも手前／Desktop＝ウィンドウの奥（デスクトップの上）");
}

static void UpdateEditor(StickerState* st, int mx, int my, bool down, bool pressed, bool released, double deltaMs) {
	st->editorHint.clear();
	if (st->btnTabCreate.Update(mx, my, down, pressed, released)) { st->tab = 0; st->anchorDrop.Close(); }
	if (st->btnTabPlace.Update(mx, my, down, pressed, released)) st->tab = 1;
	if (st->btnCloseEditor.Update(mx, my, down, pressed, released)) {
		Layout* L = Editing(st);
		const bool unsaved = L && (L->dirty || (L->draft && !L->items.empty()));
		if (unsaved && !ArmOrFire(st, st->btnCloseEditor, st->editorHostId)) {
			st->message = "保存していない変更があります。もう一度押すと、保存せずに閉じます（保存した状態に戻します）";
			return;
		}
		if (L && (unsaved || L->draft)) RevertEditing(st);   // 保存した状態に戻す。下書きは捨てる
		else if (L) EndEdit(st);
		st->editorVisible = false;
		st->anchorDrop.Close();
		return;
	}
	Hint(st->editorHint, st->btnCloseEditor, "編集を終えて閉じます");
	if (st->tab == 0) UpdateCreateTab(st, mx, my, down, pressed, released);
	else              UpdatePlaceTab(st, mx, my, down, pressed, released, deltaMs);
}

// GIF の再生位置を進め、次にコマが変わる時刻を返す（-1=動く物なし）
static int AdvanceAnimations(StickerState* st, double deltaMs) {
	int wakeMs = -1;
	for (Layout& L : st->layouts) {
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
	return wakeMs;
}

// 一覧に出す分の画像を読む（描く時に読むと描画の途中で重くなるので、更新の中で）
static void EnsureListTextures(StickerState* st) {
	if (!st->editorVisible) return;
	if (st->tab == 0) {
		const std::vector<int> own = OwnStickers(st);
		for (int r = 0; r < (int)own.size(); ++r)
			if (st->libList.RowVisible(r)) EnsureTexture(st, st->stickers[own[r]]);
	}
	else {
		const std::vector<int> lib = FilteredStickers(st);
		for (int r = 0; r < (int)lib.size(); ++r)
			if (st->placeLibList.RowVisible(r)) EnsureTexture(st, st->stickers[lib[r]]);
	}
}

static void Sticker_OnUpdate(void* self, double deltaMs) {
	StickerState* st = (StickerState*)self;

	int wakeMs = AdvanceAnimations(st, deltaMs);

	const bool down = st->input.IsDown(VK_LBUTTON);
	const bool pressed = st->input.IsPressed(VK_LBUTTON);
	const bool released = st->input.IsReleased(VK_LBUTTON);

	// 「もう一度押すと実行」は、他の所を押したらやめる
	if (pressed && st->armed) {
		int ax = 0, ay = 0;
		if (!(PanelCursor(st, st->armedPanel, ax, ay) && UiHit(st->armed->rect, ax, ay))) Disarm(st);
	}

	int mx = 0, my = 0;
	const bool onManager = st->managerVisible && PanelCursor(st, st->managerHostId, mx, my);
	if (onManager) UpdateManager(st, mx, my, down, pressed, released);
	else st->managerHint.clear();
	const bool onEditor = st->editorVisible && PanelCursor(st, st->editorHostId, mx, my);
	if (onEditor) UpdateEditor(st, mx, my, down, pressed, released, deltaMs);
	else {
		st->editorHint.clear();
		if (pressed) st->anchorDrop.Close();
		// パネルの外で離したら、並べ替えはやめる（確定はパネルの中で離した時だけ）
		if (!down || released) st->itemReorder.Reset();
	}

	// 画面に貼った物：パネルの上を押した時は見ない
	if (!onManager && !onEditor) UpdateCanvas(st, pressed, released);
	else if (released && st->pressHostId) UpdateCanvas(st, false, released);
	if (st->editLayout >= 0 && st->editorVisible && st->tab == 1) RefreshFields(st);

	EnsureListTextures(st);

	// 文字入力。欄はすべてステッカー作成の画面にある
	UiTextField* fields[] = { &st->scaleField, &st->nameField, &st->actionField,
		&st->layoutNameField, &st->searchField, &st->xField, &st->yField, &st->itemScaleField };
	st->textInput.Pump(st->host, st->editorHostId, fields, (int)(sizeof(fields) / sizeof(fields[0])), deltaMs);
	if (st->scaleField.TakeResult() == UiTextField::kCommitted) {
		float v = 1.0f;
		if (!ParseScale(st->scaleField.text, v)) v = 1.0f;
		st->scaleField.text = FormatScale(v);
	}
	st->nameField.TakeResult();
	st->actionField.TakeResult();
	st->searchField.TakeResult();
	if (st->layoutNameField.TakeResult() == UiTextField::kCommitted) {
		Layout* L = Editing(st);
		if (L && Trim(st->layoutNameField.text) != L->name) L->dirty = true;   // 名前を変えたら保存が要る
	}
	const UiTextField::Result rx = st->xField.TakeResult();
	const UiTextField::Result ry = st->yField.TakeResult();
	if (rx == UiTextField::kCommitted || ry == UiTextField::kCommitted) ApplyPositionFields(st);
	if (rx == UiTextField::kCanceled || ry == UiTextField::kCanceled) st->shownValid = false;
	const UiTextField::Result rs = st->itemScaleField.TakeResult();
	if (rs == UiTextField::kCommitted) ApplyItemScale(st);
	else if (rs == UiTextField::kCanceled) st->shownValid = false;

	// 先に読んでおく画像を1枚だけ読む（読み済みは飛ばす）。残っていれば次のフレームも起こしてもらう
	while (!st->warmQueue.empty()) {
		const int si = st->warmQueue.back();
		st->warmQueue.pop_back();
		if (si < 0 || si >= (int)st->stickers.size()) continue;
		Sticker& s = st->stickers[si];
		if (s.removed || s.tex != 0) continue;
		EnsureTexture(st, s);
		break;
	}
	if (!st->warmQueue.empty() && (wakeMs < 0 || wakeMs > 1)) wakeMs = 1;

	// 長押しを待っている間は、入力が無くても起こしてもらう
	const int holdMs = st->itemReorder.WakeAfterMs();
	if (holdMs >= 0 && (wakeMs < 0 || holdMs < wakeMs)) wakeMs = holdMs;
	if (wakeMs >= 0 && st->host->RequestUpdateAfter) st->host->RequestUpdateAfter(st->host->host, wakeMs);

	st->input.Update(deltaMs);
}

// --- 描画 -------------------------------------------------------------

static void Label(const DrawContext* dc, const char* text, int x, int y) {
	if (dc->DrawText) dc->DrawText(dc->impl, text, x, y);
}
// 矩形の高さの中央に文字を置く
static void LabelIn(const DrawContext* dc, const char* text, int x, const RECT& row) {
	if (dc->DrawText) dc->DrawText(dc->impl, text, x, UiTextTop(dc, row));
}

// 押せない時は薄く描く（受け取ったレイアウトで変えられない項目など）
static void DrawButtonEnabled(const DrawContext* dc, const UiButton& b, const char* label, bool enabled, const UiStyle& s) {
	if (enabled) { UiDrawButton(dc, b, label, s); return; }
	dc->FillRect(dc->impl, b.rect, s.item.r, s.item.g, s.item.b, s.item.a * 0.4f);
	UiDrawTextCentered(dc, b.rect, label);
}
// 「もう一度押すと実行」を構えている間は、選択色で塗って分かるようにする
static void DrawButtonArmable(StickerState* st, const DrawContext* dc, const UiButton& b, const char* label) {
	const UiStyle& s = st->style;
	if (st->armed != &b) { UiDrawButton(dc, b, label, s); return; }
	dc->FillRect(dc->impl, b.rect, 0.75f, 0.30f, 0.25f, 0.95f);
	UiDrawTextCentered(dc, b.rect, "もう一度押す");
}
// 選んでいる方を選択色にするボタン（タブ・プリセットの番号）
static void DrawSelectable(const DrawContext* dc, const UiButton& b, bool on, const char* label, const UiStyle& s) {
	const UiColor& c = on ? s.selected : (b.pressed ? s.itemActive : (b.hovered ? s.itemHover : s.item));
	dc->FillRect(dc->impl, b.rect, c.r, c.g, c.b, c.a);
	UiDrawTextCentered(dc, b.rect, label);
}

// 説明の欄：上に直前の操作の結果、下にカーソルを乗せている物の説明
static void DrawDescription(StickerState* st, const DrawContext* dc, const RECT& box, const std::string& hint) {
	const UiStyle& s = st->style;
	dc->FillRect(dc->impl, box, s.item.r, s.item.g, s.item.b, s.item.a * 0.35f);
	const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
	RECT rest = box;
	if (!st->message.empty()) {
		const RECT first{ box.left, box.top, box.right, box.top + lh + 4 };
		UiDrawTextClipped(dc, first, st->message.c_str(), s.padX);
		rest.top = first.bottom;
	}
	if (!hint.empty()) {
		rest.top += 2;
		UiDrawTextWrapped(dc, rest, hint.c_str(), s.padX);
	}
}

static std::string LayoutLabel(StickerState* st, const Layout& L) {
	std::string label = L.draft ? std::string("（名前未定）") : L.name;
	if (L.imported) label += PositionOnly(L) ? "（取込・位置のみ）" : "（取込）";
	if (L.layerMode != kLayerDefault) label += L.layerMode == kLayerAllDesktop ? " [D]" : " [O]";
	if (L.dirty) label += " ＊";
	if (IsEditing(st, L)) label += "（編集中）";
	return label;
}

static void DrawManager(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	dc->FillRect(dc->impl, RECT{ 0, 0, dc->width, dc->height }, s.panel.r, s.panel.g, s.panel.b, s.panel.a);
	Label(dc, "ステッカー管理", 10, 8);

	// レイアウトの一覧（左の●○で出す／隠す）
	dc->FillRect(dc->impl, st->layoutList.rect, s.item.r, s.item.g, s.item.b, s.item.a * 0.5f);
	for (int i = 0; i < (int)st->layouts.size(); ++i) {
		if (!st->layoutList.RowVisible(i)) continue;
		const Layout& L = st->layouts[i];
		const RECT row = st->layoutList.RowRect(i);
		UiDrawListRow(dc, st->layoutList, i, "", s);
		const RECT mark{ row.left, row.top, row.left + 28, row.bottom };
		UiDrawTextCentered(dc, mark, L.shown ? "●" : "○");
		const RECT text{ mark.right, row.top, row.right, row.bottom };
		UiDrawTextClipped(dc, text, LayoutLabel(st, L).c_str(), 2);
	}
	if (st->layouts.empty()) LabelIn(dc, "レイアウトがありません", 18, st->layoutList.RowRect(0));
	UiDrawScrollbar(dc, st->layoutList.rect, 8, st->layoutList.scroll,
		st->layoutList.VisibleRows(), (int)st->layouts.size(), s);

	const Layout* sel = ManagerSelected(st);
	UiDrawButton(dc, st->btnLayerMode, kLayerModeLabel[sel ? sel->layerMode : kLayerDefault], s);
	UiDrawButton(dc, st->btnEdit, "編集", s);
	DrawButtonArmable(st, dc, st->btnDelLayout, "削除");
	if (st->exportPicking) {
		UiDrawButton(dc, st->btnExportFree, "自由に編集", s);
		UiDrawButton(dc, st->btnExportPosition, "位置の調整だけ", s);
		UiDrawButton(dc, st->btnExportCancel, "やめる", s);
	}
	else {
		UiDrawButton(dc, st->btnImportLayout, "インポート", s);
		UiDrawButton(dc, st->btnExport, "エクスポート", s);
	}
	UiDrawButton(dc, st->btnOpenEditor, "ステッカーを作成・配置", s);

	// プリセット
	LabelIn(dc, "プリセット", 10, st->presetStrip);
	const int total = (int)st->presets.size();
	for (int i = 0; i < (int)st->presetSlots.size(); ++i) {
		const int p = st->presetScroll + i;
		if (p >= total) break;
		DrawSelectable(dc, st->presetSlots[i], p == st->selPreset, std::to_string(p + 1).c_str(), s);
	}
	if (total == 0) LabelIn(dc, "＋で今の表示を残せます", (int)st->presetStrip.left + 4, st->presetStrip);
	UiDrawButton(dc, st->btnPresetAdd, "＋", s);
	UiDrawButton(dc, st->btnPresetRecall, "呼び出し", s);
	UiDrawButton(dc, st->btnPresetSave, "上書き保存", s);
	DrawButtonArmable(st, dc, st->btnPresetDelete, "削除");

	const int top = (int)st->btnPresetRecall.rect.bottom + 8;
	DrawDescription(st, dc, RECT{ 10, top, kManagerW - 10, kManagerH - 8 }, st->managerHint);
}

static void DrawCreateTab(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	UiDrawButton(dc, st->btnPick, "画像を選択", s);

	// 「Size W × H px」の直後に「× [倍率]」、続けて仕上がりの大きさ。欄は文字の幅に合わせて詰める
	char size[64], result[64];
	if (st->pickedW > 0) sprintf_s(size, "Size %d × %d px", st->pickedW, st->pickedH);
	else                 sprintf_s(size, "Size - × - px");
	const RECT row{ 10, kSizeRowY, kEditorW - 10, kSizeRowY + 26 };
	LabelIn(dc, size, 12, row);
	const int tw = dc->TextWidth ? dc->TextWidth(dc->impl, size) : 150;
	const int mulX = 12 + tw + 12;
	LabelIn(dc, "×", mulX, row);
	const int mw = dc->TextWidth ? dc->TextWidth(dc->impl, "×") : 14;
	const int fx = mulX + mw + 6;
	st->scaleField.rect.left = fx;               // 次のフレームの当たり判定もこの位置で
	st->scaleField.rect.right = fx + 64;
	UiDrawTextField(dc, st->scaleField, s);
	float v = 1.0f;
	if (st->pickedW > 0 && ParseScale(st->scaleField.text, v)) {
		sprintf_s(result, "＝ %d × %d px", (int)(st->pickedW * v), (int)(st->pickedH * v));
		LabelIn(dc, result, fx + 64 + 10, row);
	}

	UiDrawTextFieldHint(dc, st->nameField, "ステッカーの名前（空なら画像の名前）", s);
	UiDrawTextFieldHint(dc, st->actionField, "クリックで開く URL・ファイル（空なら何もしない）", s);
	UiDrawButton(dc, st->btnBrowseAction, "参照", s);
	UiDrawButton(dc, st->btnCreate, "作成", s);
	DrawButtonArmable(st, dc, st->btnDeleteSticker, "削除");

	const std::vector<int> own = OwnStickers(st);
	dc->FillRect(dc->impl, st->libList.rect, s.item.r, s.item.g, s.item.b, s.item.a * 0.5f);
	for (int r = 0; r < (int)own.size(); ++r) {
		if (!st->libList.RowVisible(r)) continue;
		const Sticker& k = st->stickers[own[r]];
		const std::string label = k.name + (k.imported ? "（取込）" : "") + (k.action.empty() ? "" : "（リンク）");
		UiDrawListRowImage(dc, st->libList, r, k.tex, 0, k.srcW, k.srcH, label.c_str(), s);
	}
	if (own.empty()) LabelIn(dc, "まだステッカーがありません", 18, st->libList.RowRect(0));
	UiDrawScrollbar(dc, st->libList.rect, 8, st->libList.scroll, st->libList.VisibleRows(), (int)own.size(), s);
	UiDrawButton(dc, st->btnImportSticker, "インポート", s);
	UiDrawButton(dc, st->btnRescan, "リロード", s);
}

static void DrawPlaceTab(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	const Layout* L = Editing(st);
	if (!L) return;
	const bool full = !PositionOnly(*L);

	LabelIn(dc, "編集:", 10, st->layoutNameField.rect);
	UiDrawTextFieldHint(dc, st->layoutNameField, "レイアウトの名前", s);
	UiDrawButton(dc, st->btnOthers, st->hideOthers ? "その他 ○" : "その他 ●", s);
	UiDrawButton(dc, st->btnSave, L->dirty || L->draft ? "保存 ＊" : "保存", s);

	Label(dc, "ステッカーリスト", 10, 104);
	Label(dc, "配置レイヤー", 250, 104);

	// ステッカーリスト
	UiDrawTextFieldHint(dc, st->searchField, "名前で探す", s);
	const std::vector<int> lib = FilteredStickers(st);
	dc->FillRect(dc->impl, st->placeLibList.rect, s.item.r, s.item.g, s.item.b, s.item.a * 0.5f);
	for (int r = 0; r < (int)lib.size(); ++r) {
		if (!st->placeLibList.RowVisible(r)) continue;
		const Sticker& k = st->stickers[lib[r]];
		const std::string label = k.name + (k.owner.empty() ? "" : "（同梱）");
		UiDrawListRowImage(dc, st->placeLibList, r, k.tex, 0, k.srcW, k.srcH, label.c_str(), s);
	}
	if (lib.empty()) LabelIn(dc, st->searchField.text.empty() ? "ステッカーがありません" : "見つかりません",
		18, st->placeLibList.RowRect(0));
	UiDrawScrollbar(dc, st->placeLibList.rect, 8, st->placeLibList.scroll,
		st->placeLibList.VisibleRows(), (int)lib.size(), s);

	// 配置レイヤー（上ほど手前。番号が若いほど手前）
	const int n = (int)L->items.size();
	dc->FillRect(dc->impl, st->itemList.rect, s.item.r, s.item.g, s.item.b, s.item.a * 0.5f);
	for (int r = 0; r < n; ++r) {
		if (!st->itemList.RowVisible(r)) continue;
		const Item& it = L->items[RowToItem(*L, r)];
		const Sticker& k = st->stickers[it.sticker];
		std::string label = std::to_string(r + 1) + ". " + k.name;
		if (EffectiveLayer(*L, it) == MS_LAYER_DESKTOP) label += " [D]";
		UiDrawListRowImage(dc, st->itemList, r, k.tex, 0, k.srcW, k.srcH, label.c_str(), s);
	}
	UiDrawReorderMarker(dc, st->itemList, st->itemReorder, s);
	if (n == 0) LabelIn(dc, "まだ何も貼っていません", 258, st->itemList.RowRect(0));
	UiDrawScrollbar(dc, st->itemList.rect, 8, st->itemList.scroll, st->itemList.VisibleRows(), n, s);

	UiDrawButton(dc, st->btnAdd, "貼る ▶", s);
	UiDrawButton(dc, st->btnRemoveItem, "外す", s);
	UiDrawButton(dc, st->btnFront, "手前へ", s);
	UiDrawButton(dc, st->btnBack, "奥へ", s);

	const Item* it = Selected(st);
	if (!it) {
		LabelIn(dc, "配置レイヤーか画面の物を選ぶと、ここで調整できます", 10, st->anchorDrop.rect);
	}
	else {
		LabelIn(dc, "X:", 254, st->xField.rect);
		LabelIn(dc, "Y:", 366, st->yField.rect);
		UiDrawTextField(dc, st->xField, s);
		UiDrawTextField(dc, st->yField, s);
		LabelIn(dc, "アンカー自動調節", 10, st->btnAutoAnchor.rect);
		UiDrawToggle(dc, st->btnAutoAnchor, st->autoAnchor, true, s);
		LabelIn(dc, "Size倍率", 254, st->itemScaleField.rect);
		if (full) UiDrawTextField(dc, st->itemScaleField, s);
		else DrawButtonEnabled(dc, UiButton{ st->itemScaleField.rect }, FormatScale(it->scale).c_str(), false, s);

		Label(dc, "ステッカーの性質", 10, (int)st->btnInteract.rect.top - 22);
		DrawButtonEnabled(dc, st->btnInteract, kInteractLabel[it->interact], full, s);
		const char* layerLabel = (L->layerMode != kLayerDefault) ? "層：管理画面で指定中"
			: (it->layer == MS_LAYER_DESKTOP ? "層：Desktop" : "層：Overlay");
		DrawButtonEnabled(dc, st->btnLayer, layerLabel, full && L->layerMode == kLayerDefault, s);
	}

	std::string hint = st->editorHint;
	if (hint.empty() && PositionOnly(*L)) hint = "このレイアウトは「位置の調整だけ」で受け取った物です。同梱のステッカーの貼り外しと、位置・重なり順だけ変えられます";
	DrawDescription(st, dc, RECT{ 10, (int)st->btnInteract.rect.bottom + 12, kEditorW - 10, kEditorH - 8 }, hint);

	// プルダウンは開くと他に重なるので最後に描く
	if (it) UiDrawDropdown(dc, st->anchorDrop, kAnchorLabel, s);
}

static void DrawEditor(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	dc->FillRect(dc->impl, RECT{ 0, 0, dc->width, dc->height }, s.panel.r, s.panel.g, s.panel.b, s.panel.a);
	Label(dc, "ステッカー作成", 10, 8);
	DrawSelectable(dc, st->btnTabCreate, st->tab == 0, "作成", s);
	DrawSelectable(dc, st->btnTabPlace, st->tab == 1, "配置", s);
	DrawButtonArmable(st, dc, st->btnCloseEditor, "閉じる");
	if (st->tab == 0) {
		DrawCreateTab(st, dc);
		DrawDescription(st, dc, RECT{ 10, (int)st->btnRescan.rect.bottom + 10, kEditorW - 10, kEditorH - 8 }, st->editorHint);
	}
	else DrawPlaceTab(st, dc);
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

// クリック無視の物は、描かれていてもクリックを拾わない（編集中は置けるように拾う）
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
