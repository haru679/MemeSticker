// ============================================================
//  StickerPlugin（ステッカー）— 機能を持ったステッカーを「作る・配置する・飾る」
//
//  3つの段に分ける（基盤の「DLL → サーフェス → ランチャー」と同じ形）。
//    作成     … 画像からステッカーを作る（stickers/<名前>/）。大きさ・クリックで開く物
//    配置     … ステッカーを画面に置き、レイアウトとして保存する（layouts/<名前>/layout.json）。
//               触り方・層・基準と位置・倍率・重なり順は、貼った1枚ごとに持つ
//    飾る     … どのレイアウトを出すか・層をどう扱うか（同時に複数可。state.json）。
//               レイアウトの並びが、そのまま重なり順（後ろほど手前）。
//               出す組み合わせはプリセットに名前を付けて残せる（presets.json）
//
//  画面は2つ。どちらも基盤の画面（ランチャー・キー設定・設定）と作りをそろえる
//  （1段目に画面の名前とボタン・×、検索・表示・並び、一覧、枠で囲んだ詳細欄）。
//    ステッカー     … 使う時。ホットキーで最初に出る。2つのタブ：
//                     プリセット（主役）… ● で出す／しまう。同時にいくつでも出せる（組み合わせて飾る）。
//                                        プリセットは「どのレイアウトを出すか」に名前を付けた物
//                     レイアウト        … ● で出す／しまう・層・編集・取り込み・書き出し
//                     どちらも ≡ を掴むと並べ替えられる（レイアウトは重なり順、プリセットはホットキーの順）
//    作る・貼る     … 作る時。「作る」「貼る」の2タブ。管理画面と並べて使える。
//                     作る：ステッカーの機能は枠にまとめ「きっかけ → すること」の形（今はクリックした時の開くだけ）。
//                           stickers\ のフォルダを開いて、ステッカーのフォルダを持ち出す・入れて Reload で読む、もできる
//                     貼る：左の一覧から右の「貼った物」へドラッグすると落とした位置（重なり）に貼り、
//                           右から左へ落とすと外す。
//                     貼っている間は画面の物に重なって邪魔になりやすいので：
//                       ・題の行を掴んで動かせる（題の行の外を掴んでも動かない。一覧の並べ替えと取り合わないため）
//                       ・「－」で題の行だけに畳める
//                       ・貼った物を掴んで動かしている間は、パネルが薄くなりクリックも下へ抜ける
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
#include <algorithm>
#include <cstring>

#pragma comment(lib, "shell32.lib")

namespace {
	// サーフェス番号（このDLLの中の番号）。貼った物は kFirstItemId から
	const int kManager = 0;
	const int kEditor = 1;
	const int kFirstItemId = 100;

	const int kManagerW = 360, kManagerH = 560;
	const int kEditorW = 500, kEditorH = 680;
	const int kEditorFoldH = 64;     // 畳んだ時の高さ（題の行と、選んでいる物の1行）
	const int kTitleBottom = 40;     // 題の行の下端。ここより上を掴むとパネルが動く
	const int kGripW = 20;           // 一覧の左の ≡ の幅（掴むとすぐ並べ替え）
	const int kDotW = 28;            // ≡ の右の ●○ の幅（押すと出す／しまう）

	// コマ情報の受け取り上限。これを超えるコマ数の画像は先頭ぶんだけ再生する。
	const int kMaxFrames = 256;
	// 遅延が入っていないコマに使う既定値（0のままだと進まないため）。
	const int kFallbackDelayMs = 100;

	// 触り方。貼った1枚ごとに持つ。
	//   クリック無視 … 描かれていてもクリックは下へ抜ける
	//   通常         … クリックできる（クリックで開く物があれば開く）。動かせない
	//   動かせる     … 通常に加えて、マウスで動かせる
	enum Interact { kNoTouch = 0, kClickOnly = 1, kDraggable = 2 };
	const char* kInteractLabel[] = { "無視", "通常", "動かせる" };
	const char* kInteractKey[] = { "none", "click", "drag" };
	// 並べて出す順番：通常・無視・動かせる
	const int kInteractOrder[3] = { kClickOnly, kNoTouch, kDraggable };

	// レイアウト単位の層（表示の設定。state.json に持つ）。規定＝1枚ごとの設定のまま
	enum LayerMode { kLayerDefault = 0, kLayerAllOverlay = 1, kLayerAllDesktop = 2 };
	const char* kLayerModeKey[] = { "default", "overlay", "desktop" };
	const char* kLayerModeShort[] = { "Default", "Overlay", "Desktop" };

	// ステッカーの機能。「きっかけ → すること」の形で持つ。今のきっかけは「クリックした時」だけで、
	// することは「なし／開く」。きっかけ（ドラッグして離した時・いつも など）は、作るタブの機能の枠に行を足して広げる。
	// ファイルの形は今の sticker.json の action（開く物）のまま。2つ目のすることを足す時に形を足し、action も読み続ける
	enum ClickKind { kClickNone = 0, kClickOpen = 1, kClickKindCount };
	const char* kClickKindLabel[] = { "なし", "開く（URL・ファイル）" };

	// 受け取った人がどこまで変えてよいか（書き出す時に作者が決める）
	enum EditRule { kEditFree = 0, kEditPosition = 1 };
	const char* kEditRuleKey[] = { "free", "position" };

	// 基準。並びは Placement.h の Anchor と同じ（左上から右下へ）
	const char* kAnchorKey[9] = {
		"TopLeft", "TopCenter", "TopRight", "MiddleLeft", "Center", "MiddleRight",
		"BottomLeft", "BottomCenter", "BottomRight",
	};
	const char* kAnchorLabel[9] = {
		"左上", "上", "右上", "左", "中央", "右", "左下", "下", "右下",
	};

	// 倍率の範囲。極端な値で画面を埋めたり消えたりしないように。
	const float kScaleMin = 0.01f;
	const float kScaleMax = 10.0f;

	// 起動時に中身を読んでおくレイアウトの数（表示中の物を含む。表示中が多ければ、それは全部読む）
	const int kKeepLoaded = 8;
	// 最近使ったレイアウトとして覚えておく数
	const int kRecentMax = 32;

	// プリセット。名前で持ち、増やしたり消したりできる。ホットキーは一覧の上から5つだけ
	const int kPresetMax = 64;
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
	long long created = 0;   // 作った時刻（フォルダの作成時刻。一覧の「新しい順」に使う）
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

// プリセット：どのレイアウトを、どの層の扱いで出すか。名前で持ち、並び（上から5つはホットキー）は自分で決める
struct PresetEntry { std::string name; int layerMode = kLayerDefault; };
struct Preset { std::string name; std::vector<PresetEntry> layouts; };

struct StickerState {
	const HostApi* host = nullptr;
	InputState input;
	UiStyle style;

	std::string dir;                 // このプラグインのフォルダ（末尾に \ なし）
	int  nextLocalId = kFirstItemId;

	std::vector<Sticker> stickers;
	std::vector<Layout>  layouts;    // 並び＝重なり順（後ろほど手前）。state.json の並びで戻す
	std::vector<Preset>  presets;
	std::vector<std::string> recent;   // 最近出したレイアウトの名前（新しい順。state.json に残す）
	std::vector<int>     warmQueue;    // 先に読んでおく画像（ステッカーの添字。1フレームに1枚）

	// 画面
	int  managerHostId = 0, editorHostId = 0;
	bool managerVisible = false, editorVisible = false;
	int  topPanel = kManager;        // 最後に前へ出したパネル（重なり順を戻す時に上にする）
	int  panelDrag[2] = { -1, -1 };  // パネルを基盤のマウスで動かせるか（題の行の上だけ。-1=まだ伝えていない）
	int  lineH = 20;                 // 直近に描いた時の文字の高さ（「▼」の帯の高さに使う）
	int  tab = 0;                    // 0=作る / 1=貼る
	bool folded = false;             // 作る・貼るの画面を題の行だけに畳んでいる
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
	bool      canvasDragging = false;   // 貼った物を掴んで動かしている（パネルを薄くして素通しにする）

	// 「もう一度押すと実行」（消す・保存せずに閉じる）
	const UiButton* armed = nullptr;
	int             armedPanel = 0;

	// ステッカー（管理）。1段目・タブ・検索・表示・並びは2つのタブで共通
	int      mgrTab = 0;             // 0=プリセット / 1=レイアウト
	UiButton btnMgrClose, btnOpenEditor, btnTabPreset, btnTabLayout;
	UiTextField mgrSearch;
	UiButton btnFilterAll, btnFilterShown, btnSort;
	int      mgrFilter[2] = { 0, 0 };   // タブごと 0=全部 / 1=表示中
	int      mgrSort[2] = { 0, 0 };     // タブごと 0=自分の順（レイアウトは重なり順）/ 1=名前順
	UiList   mgrList;
	UiListReorder mgrReorder;
	std::vector<int> mgrView;        // 一覧の行 → presets か layouts の添字
	int      mgrCursorY = 0;         // 掴んだ行をカーソルに付けて描くため

	// プリセットのタブ
	int      selPreset = -1;
	UiTextField presetNameField;     // 選んだプリセットの名前（打って確定すると変わる）
	UiButton btnPresetAdd, btnPresetSave, btnPresetDelete;

	// レイアウトのタブ
	int      selLayout = -1;
	UiDropdown layerDrop;
	UiButton btnEdit, btnDelLayout, btnImportLayout, btnExport;
	bool     exportPicking = false;  // 書き出し方を選んでいる
	UiButton btnExportFree, btnExportPosition, btnExportCancel;

	// ステッカーを作る・貼る（共通）
	UiButton btnTabCreate, btnTabPlace, btnCloseEditor, btnFold;

	// 作るタブ
	std::string pickedPath;
	int   pickedW = 0, pickedH = 0;
	UiTextField nameField, scaleField, actionField, libSearch;
	UiDropdown clickDrop;            // 機能：クリックした時にすること
	UiButton btnPick, btnBrowseAction, btnCreate, btnDeleteSticker, btnImportSticker, btnOpenFolder, btnRescan, btnLibSort;
	int   libSort = 0;               // 0=新しい順 / 1=名前順
	int   selSticker = -1;           // 選んでいる自分のステッカー（stickers の添字）
	std::vector<int> libView;        // 一覧の行 → stickers の添字
	UiList   libList;

	// 貼るタブ
	UiTextField layoutNameField, searchField;
	UiButton btnOthers, btnSave;
	UiList   placeLibList;           // 貼れるステッカー（検索で絞った物）
	UiList   itemList;               // 貼った物（上ほど手前）
	UiListReorder itemReorder;       // ≡ を掴むか、長押しで並べ替え。左の一覧へ落とすと外す
	int      itemCursorX = 0, itemCursorY = 0;
	// 左の一覧から右の一覧へのドラッグ（落とした位置に貼る）
	int      libPressRow = -1;       // 押した行（動かしたら掴む）
	int      libPressX = 0, libPressY = 0;
	bool     libDragging = false;
	int      libDragSticker = -1;    // 掴んでいるステッカー（stickers の添字）
	UiButton btnAdd, btnRemoveItem, btnFront, btnBack;
	UiDropdown anchorDrop;
	UiTextField xField, yField, itemScaleField;
	UiButton btnAutoAnchor;
	UiButton btnInteract[3];         // 通常・無視・動かせる
	UiButton btnLayer[2];            // Overlay・Desktop

	UiTextInput textInput;           // 作る・貼るの欄とホストの文字入力をつなぐ
	UiTextInput mgrTextInput;        // 管理の欄（検索・プリセットの名前）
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
	WIN32_FILE_ATTRIBUTE_DATA fa{};
	if (GetFileAttributesExW(ToWide(folder).c_str(), GetFileExInfoStandard, &fa))
		s.created = ((long long)fa.ftCreationTime.dwHighDateTime << 32) | fa.ftCreationTime.dwLowDateTime;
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

// 表示の設定（どれを出すか・層の扱い・並び＝重なり順）。レイアウトの中身とは別に持つ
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
		w.Str("name", p.name);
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
		sprintf_s(key, "presets.%d.name", i);
		p.name = Trim(j.GetString(key, ""));
		if (p.name.empty()) p.name = "プリセット " + std::to_string(i + 1);   // 以前の番号だけの物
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
		if (st->selLayout == d) st->selLayout = -1;
		else if (st->selLayout > d) --st->selLayout;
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
	st->selLayout = layoutIndex;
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
		st->selLayout = -1;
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

// 1枚貼る。index は items の位置（＝重なりの位置。size なら一番手前）。まず画面の真ん中に出し、あとはマウスや数値で動かす
static void AddItemAt(StickerState* st, int sticker, int index) {
	Layout* L = Editing(st);
	if (!L || sticker < 0 || sticker >= (int)st->stickers.size()) return;
	const int n = (int)L->items.size();
	if (index < 0 || index > n) index = n;
	Item it;
	it.sticker = sticker;
	it.pl.anchor = Anchor::Center;
	L->items.insert(L->items.begin() + index, it);
	ShowItem(st, *L, L->items[(size_t)index]);
	ApplyOrderAll(st);
	SelectItem(st, index);
	const int row = ItemToRow(*L, index);   // 入った行が見えるように
	if (row < st->itemList.scroll) st->itemList.scroll = row;
	else if (row >= st->itemList.scroll + st->itemList.VisibleRows()) st->itemList.scroll = row - st->itemList.VisibleRows() + 1;
	L->dirty = true;
	st->message = "貼りました。画面の物を掴んで動かせます";
}

static void AddItem(StickerState* st) {
	Layout* L = Editing(st);
	if (!L) return;
	const std::vector<int> list = FilteredStickers(st);
	const int row = st->placeLibList.selected;
	if (row < 0 || row >= (int)list.size()) { st->message = "貼るステッカーを選んでください"; return; }
	AddItemAt(st, list[row], (int)L->items.size());   // 一番上（一番手前）に入る
}

// 貼った物の一覧に落とした時に入る行（0〜件数。件数＝一番下）。行の上半分なら手前、下半分なら奥に入る
static int DropRow(StickerState* st, int my) {
	const UiList& l = st->itemList;
	const int n = l.count;
	if (l.rowHeight <= 0) return n;
	int r = l.scroll + (my - (int)l.rect.top + l.rowHeight / 2) / l.rowHeight;
	if (r < 0) r = 0;
	if (r > n) r = n;
	return r;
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

// --- ステッカー管理：レイアウト -------------------------------------------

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
	const int i = st->selLayout;
	return (i >= 0 && i < (int)st->layouts.size()) ? &st->layouts[i] : nullptr;
}

static void ToggleShown(StickerState* st, int index) {
	if (index < 0 || index >= (int)st->layouts.size()) return;
	Layout& L = st->layouts[index];
	if (L.draft) { st->message = "名前を決めて保存すると、出せるようになります"; return; }
	SetShown(st, L, !L.shown);
	SyncVisibility(st);
	SaveState(st);
}

static void SetLayerMode(StickerState* st, int mode) {
	Layout* L = ManagerSelected(st);
	if (!L) { st->message = "レイアウトを選んでください"; return; }
	if (mode < 0 || mode > 2 || L->layerMode == mode) return;
	L->layerMode = mode;
	ReapplyLayout(st, *L);
	SaveState(st);       // 表示の設定なので、レイアウトの中身（編集中の変更）は保存しない
}

// レイアウトの並び（＝重なり順。後ろほど手前）を動かす。選んでいる物・編集中の物は付いていく
static void MoveLayoutOrder(StickerState* st, int from, int to) {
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

static void DeleteLayout(StickerState* st) {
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
	st->selLayout = (int)st->layouts.size() - 1;
	st->message = std::string("取り込みました：") + name
		+ (L.edit == kEditFree ? "（自由に使える）" : "（使うだけ）");
}

// 書き出す前の確認。書き出せるなら true
static bool CanExport(StickerState* st) {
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
		+ (rule == kEditFree ? "（自由に使える）" : "（使うだけ）");
}

// --- ステッカー管理：プリセット -------------------------------------------
//   プリセットは「どのレイアウトを出すか」に名前を付けた物。● で出す／しまう。
//   同時にいくつでも出せる（組み合わせて飾る）。出ているかは、中のレイアウトが全部出ているかで決まる
//   （プリセット自身は出ている印を持たない。レイアウトの ● と食い違わないように）。

static bool PresetHas(const Preset& p, const std::string& layoutName) {
	for (const PresetEntry& e : p.layouts) if (e.name == layoutName) return true;
	return false;
}

// 出ているか：見つかる中身が1つ以上あり、それが全部出ている
static bool PresetOn(StickerState* st, const Preset& p) {
	bool any = false;
	for (const PresetEntry& e : p.layouts) {
		const int li = FindLayout(st, e.name);
		if (li < 0) continue;
		any = true;
		if (!st->layouts[li].shown) return false;
	}
	return any;
}

static Preset CaptureShown(StickerState* st) {
	Preset p;
	for (const Layout& L : st->layouts)
		if (!L.draft && L.shown) p.layouts.push_back(PresetEntry{ L.name, L.layerMode });
	return p;
}

static Preset* SelectedPreset(StickerState* st) {
	const int i = st->selPreset;
	return (i >= 0 && i < (int)st->presets.size()) ? &st->presets[i] : nullptr;
}

static std::string UniquePresetName(StickerState* st, const std::string& base) {
	auto used = [&](const std::string& n) {
		for (const Preset& p : st->presets) if (p.name == n) return true;
		return false;
	};
	std::string name = base;
	for (int n = 2; used(name); ++n) name = base + " " + std::to_string(n);
	return name;
}

static void AddPreset(StickerState* st) {
	if ((int)st->presets.size() >= kPresetMax) { st->message = "プリセットは " + std::to_string(kPresetMax) + " 個までです"; return; }
	Preset p = CaptureShown(st);
	if (p.layouts.empty()) { st->message = "出ているレイアウトがありません。レイアウトのタブで ● を押して出してから残してください"; return; }
	p.name = UniquePresetName(st, "プリセット " + std::to_string(st->presets.size() + 1));
	st->presets.push_back(p);
	st->selPreset = (int)st->presets.size() - 1;
	st->presetNameField.text = p.name;
	SavePresets(st);
	st->message = "今の表示を「" + p.name + "」に残しました。名前は上の欄で変えられます";
}

static void OverwritePreset(StickerState* st) {
	Preset* p = SelectedPreset(st);
	if (!p) { st->message = "プリセットを選んでください"; return; }
	Preset now = CaptureShown(st);
	if (now.layouts.empty()) { st->message = "出ているレイアウトがありません"; return; }
	p->layouts = now.layouts;
	SavePresets(st);
	st->message = "今の表示で「" + p->name + "」を上書きしました";
}

static void DeletePreset(StickerState* st) {
	Preset* p = SelectedPreset(st);
	if (!p) { st->message = "プリセットを選んでください"; return; }
	const std::string name = p->name;
	if (!ArmOrFire(st, st->btnPresetDelete, st->managerHostId)) {
		st->message = "もう一度押すと「" + name + "」を消します（中のレイアウトは消えません）";
		return;
	}
	st->presets.erase(st->presets.begin() + st->selPreset);
	st->selPreset = -1;
	st->presetNameField.text.clear();
	SavePresets(st);
	st->message = "消しました：" + name;
}

static void RenamePreset(StickerState* st) {
	Preset* p = SelectedPreset(st);
	if (!p) return;
	const std::string name = Trim(st->presetNameField.text);
	if (name.empty() || name == p->name) { st->presetNameField.text = p->name; return; }
	p->name = name;
	SavePresets(st);
	st->message = "名前を変えました：" + name;
}

// 並び（ホットキーは上から5つ）を動かす。選んでいる物は付いていく
static void MovePresetOrder(StickerState* st, int from, int to) {
	const int n = (int)st->presets.size();
	if (from == to || from < 0 || to < 0 || from >= n || to >= n) return;
	int& i = st->selPreset;
	if (i == from) i = to;
	else if (from < i && i <= to) --i;
	else if (to <= i && i < from) ++i;
	UiMoveItem(st->presets, from, to);
	SavePresets(st);
}

// ● とホットキー：出ていなければ中身を全部出す。出ていればしまう。
// しまう時、ほかの出ているプリセットでも使っているレイアウトは残す（組み合わせが崩れないように）
static void TogglePreset(StickerState* st, int index) {
	if (index < 0 || index >= (int)st->presets.size()) return;
	const Preset& p = st->presets[index];
	bool any = false;
	for (const PresetEntry& e : p.layouts) if (FindLayout(st, e.name) >= 0) { any = true; break; }
	if (!any) { st->message = "「" + p.name + "」の中のレイアウトが見つかりません"; return; }

	if (!PresetOn(st, p)) {
		for (const PresetEntry& e : p.layouts) {
			const int li = FindLayout(st, e.name);
			if (li < 0) continue;
			Layout& L = st->layouts[li];
			L.layerMode = e.layerMode;
			SetShown(st, L, true);
			ReapplyLayout(st, L);
		}
	}
	else {
		std::vector<bool> otherOn(st->presets.size(), false);   // しまい始める前に決めておく
		for (size_t k = 0; k < st->presets.size(); ++k)
			otherOn[k] = (int)k != index && PresetOn(st, st->presets[k]);
		for (const PresetEntry& e : p.layouts) {
			const int li = FindLayout(st, e.name);
			if (li < 0) continue;
			bool keep = false;
			for (size_t k = 0; k < st->presets.size(); ++k)
				if (otherOn[k] && PresetHas(st->presets[k], e.name)) { keep = true; break; }
			if (!keep) SetShown(st, st->layouts[li], false);
		}
	}
	SyncVisibility(st);
	SaveState(st);
}

// ホットキーの文字（上から5つだけ。割り当てが無ければ空）
static std::string PresetHotkeyText(StickerState* st, int index) {
	if (index < 0 || index >= kPresetHotkeys || !st->host->GetHotkeyText) return std::string();
	char id[16], buf[64] = {};
	sprintf_s(id, "preset%d", index + 1);
	if (!st->host->GetHotkeyText(st->host->host, "StickerPlugin", id, buf, (int)sizeof(buf))) return std::string();
	return buf;
}

// --- ステッカー管理：一覧 -----------------------------------------------

static bool ManagerCanReorder(StickerState* st) {
	return st->mgrSort[st->mgrTab] == 0 && st->mgrFilter[st->mgrTab] == 0 && Trim(st->mgrSearch.text).empty();
}

// 名前の比べ方（UTF-8 のまま。かなは五十音、英字は大文字小文字を区別しない程度で十分）
static bool NameLess(const std::string& a, const std::string& b) {
	const size_t n = a.size() < b.size() ? a.size() : b.size();
	for (size_t i = 0; i < n; ++i) {
		char x = a[i], y = b[i];
		if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
		if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
		if (x != y) return (unsigned char)x < (unsigned char)y;
	}
	return a.size() < b.size();
}

static std::string LayoutName(const Layout& L) { return L.draft ? std::string("（名前未定）") : L.name; }

// 検索・表示・並びから、一覧に出す行を組み直す（毎フレーム。数は多くないので作り直す）
//   プリセット … 自分の順は presets の順（上から5つがホットキー）
//   レイアウト … 重なり順は上ほど手前（layouts の後ろから並べる。貼るタブの「貼った物」と同じ向き）
//   検索：語＝名前。プリセットは「@語」で中のレイアウトの名前でも探せる
static void BuildManagerView(StickerState* st) {
	std::vector<int>& v = st->mgrView;
	v.clear();
	const UiQuery q = UiQuery::Parse(st->mgrSearch.text.c_str());
	const bool shownOnly = st->mgrFilter[st->mgrTab] == 1;
	if (st->mgrTab == 0) {
		for (int i = 0; i < (int)st->presets.size(); ++i) {
			const Preset& p = st->presets[i];
			if (shownOnly && !PresetOn(st, p)) continue;
			std::string inside;
			for (const PresetEntry& e : p.layouts) { inside += e.name; inside += ' '; }
			if (!q.Match(p.name.c_str(), inside.c_str(), "")) continue;
			v.push_back(i);
		}
		if (st->mgrSort[0] == 1)
			std::stable_sort(v.begin(), v.end(), [&](int a, int b) { return NameLess(st->presets[a].name, st->presets[b].name); });
	}
	else {
		for (int i = (int)st->layouts.size() - 1; i >= 0; --i) {
			const Layout& L = st->layouts[i];
			if (shownOnly && !L.shown && !IsEditing(st, L)) continue;
			if (!q.Match(LayoutName(L).c_str(), "", "")) continue;
			v.push_back(i);
		}
		if (st->mgrSort[1] == 1)
			std::stable_sort(v.begin(), v.end(), [&](int a, int b) { return NameLess(LayoutName(st->layouts[a]), LayoutName(st->layouts[b])); });
	}
	st->mgrList.count = (int)v.size();
	st->mgrList.ScrollBy(0);
	const int sel = st->mgrTab == 0 ? st->selPreset : st->selLayout;
	st->mgrList.selected = -1;
	for (int r = 0; r < (int)v.size(); ++r) if (v[r] == sel) { st->mgrList.selected = r; break; }
}

static void SwitchManagerTab(StickerState* st, int tab) {
	if (st->mgrTab == tab) return;
	st->mgrTab = tab;
	st->mgrSearch.text.clear();
	st->mgrSearch.caret = 0;
	st->mgrList.scroll = 0;
	st->mgrReorder.Reset();
	st->layerDrop.Close();
	st->exportPicking = false;
	Disarm(st);
}

// はみ出していて下にまだ行がある時は、一覧の下端に「▼」の帯が重なる。帯の下の行は押せない
static LONG ListHotBottom(const UiList& l, int lineH) {
	const int rest = l.count - l.VisibleRows() - l.scroll;
	if (l.count > l.VisibleRows() && rest > 0) return l.rect.bottom - 1 - (lineH + 4);
	return l.rect.bottom;
}

// 並べ替えの掴み方を、押した場所で決める。≡ を押したらすぐ掴む（動かしても取りやめにしない）。
// それ以外の場所は長押しで掴む（クリック・ホイールと区別する）
static void ArmReorder(UiListReorder& r, const UiList& l, int mx, int my) {
	const bool grip = UiHit(l.rect, mx, my) && mx < l.rect.left + kGripW;
	r.holdMs = grip ? 0 : 400;
	r.slopPx = grip ? 100000 : 6;
}

// --- コールバック -----------------------------------------------------

// 作るタブの「W × H px  × [倍率]  ＝ …」の行の位置。欄の横の位置は文字の幅に合わせて詰める（描く時に決まる）
static const int kSizeRowY = 120;

// 選び直したら、詳細欄の古い結果は消す（今選んだ物の話と混ざらないように）
static void ClearMessage(StickerState* st) { st->message.clear(); }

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
	st->folded = false;
	st->editLayout = -1;
	st->selItem = -1;
	st->selLayout = -1;
	st->selPreset = -1;
	st->selSticker = -1;
	st->armed = nullptr;
	st->panelDrag[0] = st->panelDrag[1] = -1;

	char buf[1024] = {};
	if (host->GetPluginDir && host->GetPluginDir(host->host, buf, sizeof(buf))) st->dir = buf;

	st->managerHostId = host->CreateSurface(host->host, kManager, Placement{ Anchor::TopLeft, 60, 60, kManagerW, kManagerH });
	st->editorHostId = host->CreateSurface(host->host, kEditor, Placement{ Anchor::TopLeft, 60 + kManagerW + 20, 60, kEditorW, kEditorH });

	// --- ステッカー（管理）の配置
	{
		const int W = kManagerW;
		st->btnMgrClose.rect = RECT{ W - 40, 8, W - 10, 36 };
		st->btnOpenEditor.rect = RECT{ W - 46 - 100, 8, W - 46, 36 };
		st->btnTabPreset.rect = RECT{ 10, 48, 120, 76 };
		st->btnTabLayout.rect = RECT{ 120, 48, 230, 76 };
		st->mgrSearch.rect = RECT{ 10, 84, 200, 110 };
		st->mgrSearch.maxChars = 32;
		st->btnFilterAll.rect = RECT{ 206, 84, 254, 110 };
		st->btnFilterShown.rect = RECT{ 254, 84, 322, 110 };
		st->btnSort.rect = RECT{ W - 10 - 140, 116, W - 10, 138 };
		st->mgrList.rect = RECT{ 10, 142, W - 10, 142 + 30 * 6 };
		st->mgrList.rowHeight = 30;
		int y = 330;
		// プリセットのタブ
		st->presetNameField.rect = RECT{ 10, y, 186, y + 26 };
		st->presetNameField.maxChars = 32;
		st->btnPresetSave.rect = RECT{ W - 10 - 60 - 6 - 70, y, W - 10 - 60 - 6, y + 26 };
		st->btnPresetDelete.rect = RECT{ W - 10 - 60, y, W - 10, y + 26 };
		st->btnPresetAdd.rect = RECT{ 10, y + 34, W - 10, y + 62 };
		// レイアウトのタブ
		st->btnDelLayout.rect = RECT{ W - 10 - 56, y, W - 10, y + 26 };
		st->btnEdit.rect = RECT{ W - 10 - 56 - 6 - 56, y, W - 10 - 56 - 6, y + 26 };
		st->layerDrop.rect = RECT{ 40, y, 160, y + 26 };   // 左に「層」の文字
		st->layerDrop.count = 3;
		st->layerDrop.rowHeight = 24;
		st->layerDrop.limitBottom = kManagerH;
		st->btnExport.rect = RECT{ W - 10 - 110, y + 34, W - 10, y + 60 };
		st->btnImportLayout.rect = RECT{ W - 10 - 110 - 6 - 100, y + 34, W - 10 - 110 - 6, y + 60 };
		// 書き出し方を選ぶ時は、詳細欄の中に出す
		const int d = y + 70;
		st->btnExportFree.rect = RECT{ 18, d + 32, W - 18, d + 64 };
		st->btnExportPosition.rect = RECT{ 18, d + 70, W - 18, d + 102 };
		st->btnExportCancel.rect = RECT{ W - 18 - 90, d + 110, W - 18, d + 136 };
	}

	// --- 作る・貼るの配置
	{
		const int W = kEditorW;
		st->btnCloseEditor.rect = RECT{ W - 40, 8, W - 10, 36 };
		st->btnFold.rect = RECT{ W - 76, 8, W - 46, 36 };
		st->btnTabCreate.rect = RECT{ 10, 48, 80, 76 };
		st->btnTabPlace.rect = RECT{ 80, 48, 150, 76 };

		// 作るタブ
		st->btnPick.rect = RECT{ 10, 84, 150, 112 };
		st->scaleField.rect = RECT{ 200, kSizeRowY, 260, kSizeRowY + 26 };   // 横の位置は描く時に詰める
		st->nameField.rect = RECT{ 10, 154, W - 10, 182 };
		// 機能の枠（190〜290）：クリックした時 [することのプルダウン] ／ 開く物の欄と参照
		st->clickDrop.rect = RECT{ 150, 222, 380, 248 };
		st->clickDrop.count = kClickKindCount;
		st->clickDrop.rowHeight = 24;
		st->clickDrop.limitBottom = kEditorH;
		st->clickDrop.selected = kClickNone;
		st->actionField.rect = RECT{ 150, 256, W - 90, 282 };
		st->btnBrowseAction.rect = RECT{ W - 84, 256, W - 18, 282 };
		st->btnCreate.rect = RECT{ 10, 298, W - 10, 328 };
		st->libSearch.rect = RECT{ 10, 346, 240, 372 };
		st->btnLibSort.rect = RECT{ W - 10 - 150, 348, W - 10, 370 };
		st->libList.rect = RECT{ 10, 378, W - 10, 378 + 36 * 5 };
		st->libList.rowHeight = 36;
		st->btnImportSticker.rect = RECT{ 10, 566, 110, 592 };
		st->btnOpenFolder.rect = RECT{ 116, 566, 246, 592 };
		st->btnRescan.rect = RECT{ 252, 566, 332, 592 };
		st->btnDeleteSticker.rect = RECT{ W - 70, 566, W - 10, 592 };
		st->scaleField.text = "1.0";
		st->scaleField.maxChars = 8;
		st->scaleField.allowIme = false;
		st->scaleField.accept = UiAcceptNumber;
		st->nameField.maxChars = 32;
		st->nameField.accept = UiAcceptFileName;
		st->actionField.maxChars = 260;
		st->libSearch.maxChars = 32;

		// 貼るタブ
		st->layoutNameField.rect = RECT{ 10, 84, 250, 112 };
		st->btnOthers.rect = RECT{ W - 80 - 6 - 124, 84, W - 80 - 6, 112 };
		st->btnSave.rect = RECT{ W - 80, 84, W - 10, 112 };
		st->searchField.rect = RECT{ 10, 142, 240, 168 };
		st->placeLibList.rect = RECT{ 10, 172, 240, 172 + 34 * 4 };
		st->placeLibList.rowHeight = 34;
		st->itemList.rect = RECT{ 252, 142, W - 10, 142 + 28 * 6 };
		st->itemList.rowHeight = 28;
		st->btnAdd.rect = RECT{ 10, 318, 240, 346 };
		st->btnRemoveItem.rect = RECT{ 252, 318, 318, 346 };
		st->btnFront.rect = RECT{ 324, 318, 404, 346 };
		st->btnBack.rect = RECT{ 410, 318, W - 10, 346 };
		// 選んだ1枚の設定（枠で囲む）
		st->anchorDrop.rect = RECT{ 60, 386, 180, 412 };
		st->anchorDrop.count = 9;
		st->anchorDrop.rowHeight = 24;
		st->anchorDrop.limitBottom = kEditorH;
		st->xField.rect = RECT{ 210, 386, 280, 412 };
		st->yField.rect = RECT{ 308, 386, 378, 412 };
		st->btnAutoAnchor.rect = RECT{ 390, 386, W - 18, 412 };
		st->itemScaleField.rect = RECT{ 60, 420, 130, 446 };
		st->btnInteract[0].rect = RECT{ 206, 420, 266, 446 };
		st->btnInteract[1].rect = RECT{ 266, 420, 326, 446 };
		st->btnInteract[2].rect = RECT{ 326, 420, 416, 446 };
		st->btnLayer[0].rect = RECT{ 60, 454, 150, 480 };
		st->btnLayer[1].rect = RECT{ 150, 454, 240, 480 };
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

	// パネルは題の行を掴んだ時だけ動かす（中の一覧の並べ替え・欄の選択と取り合わないように）
	if (host->SetDraggable) {
		host->SetDraggable(host->host, st->managerHostId, 0);
		host->SetDraggable(host->host, st->editorHostId, 0);
		st->panelDrag[0] = st->panelDrag[1] = 0;
	}

	MakeDir(StickersRoot(st));
	LoadStickersIn(st, StickersRoot(st), "");
	MigrateImported(st);
	LoadAllLayouts(st);
	RestoreState(st);
	LoadPresets(st);
	if (st->presets.empty() && !st->layouts.empty()) st->mgrTab = 1;   // 残した物が無いうちは、出せる物の方を見せる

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

// ホットキー：preset1〜5 は一覧の上から5つのプリセットの出し入れ。それ以外は「使う時」の入口＝管理画面の出し入れ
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

// パネルを基盤のマウスで動かせるのは、題の行（ボタンを除く）にカーソルがある時だけ。
// 基盤は押した瞬間の設定を見て掴むので、押していない間に、カーソルの位置に合わせて切り替えておく
static void UpdatePanelGrab(StickerState* st, int panel, bool down) {
	if (down || !st->host->SetDraggable || !st->host->GetCursorLocal) return;
	const int hostId = panel == kManager ? st->managerHostId : st->editorHostId;
	int mx = -1, my = -1;
	const bool inside = st->host->GetCursorLocal(st->host->host, hostId, &mx, &my) != 0;
	bool want = inside && my < kTitleBottom;
	const RECT a = panel == kManager ? st->btnMgrClose.rect : st->btnCloseEditor.rect;
	const RECT b = panel == kManager ? st->btnOpenEditor.rect : st->btnFold.rect;
	if (UiHit(a, mx, my) || UiHit(b, mx, my)) want = false;   // 題の行のボタンは押せるように
	if ((want ? 1 : 0) == st->panelDrag[panel]) return;
	st->panelDrag[panel] = want ? 1 : 0;
	st->host->SetDraggable(st->host->host, hostId, want ? 1 : 0);
}

// 作る・貼るの画面を畳む／戻す（高さだけ変える。位置は基盤の台帳の今の値のまま）
static void SetFolded(StickerState* st, bool folded) {
	if (st->folded == folded) return;
	st->folded = folded;
	st->anchorDrop.Close();
	Placement pl{};
	if (!st->host->GetSurfaceRect || !st->host->GetSurfaceRect(st->host->host, st->editorHostId, &pl)) return;
	pl.h = folded ? kEditorFoldH : kEditorH;
	if (st->host->MoveSurface) st->host->MoveSurface(st->host->host, st->editorHostId, pl);
}

static void UpdateManager(StickerState* st, int mx, int my, bool down, bool pressed, bool released, double deltaMs) {
	std::string& hint = st->managerHint;
	hint.clear();
	const int tab = st->mgrTab;

	// 1段目
	if (st->btnMgrClose.Update(mx, my, down, pressed, released)) {
		st->managerVisible = false;
		st->exportPicking = false;
		st->layerDrop.Close();
		st->mgrReorder.Reset();
		return;
	}
	if (st->btnOpenEditor.Update(mx, my, down, pressed, released)) {
		st->editorVisible = true;
		BringPanel(st, kEditor);
	}
	Hint(hint, st->btnOpenEditor, "画像からステッカーを作る・レイアウトに貼る画面を出します");

	// 層のプルダウンは他より先に見る（開くと下の部品に重なる。開いている間の押下は下へ渡さない）
	if (tab == 1 && ManagerSelected(st) && !st->exportPicking) {
		st->layerDrop.selected = ManagerSelected(st)->layerMode;
		const int a = st->layerDrop.Update(mx, my, pressed);
		if (a >= 0) SetLayerMode(st, a);
		if (st->layerDrop.consumed) pressed = false;
		if (st->layerDrop.open || st->layerDrop.hovered)
			hint = "このレイアウトの層。Default＝貼った1枚ごとの設定のまま／Overlay＝全部いつも手前／Desktop＝全部ウィンドウの奥";
	}
	else st->layerDrop.Close();

	if (st->btnTabPreset.Update(mx, my, down, pressed, released)) { SwitchManagerTab(st, 0); return; }
	if (st->btnTabLayout.Update(mx, my, down, pressed, released)) { SwitchManagerTab(st, 1); return; }

	// 2段目：検索・表示
	st->mgrSearch.Update(mx, my, down, pressed, released);
	if (UiHit(st->mgrSearch.rect, mx, my))
		hint = tab == 0 ? "名前で探す。@ を付けると中のレイアウトの名前（例 @仕事用）。空白で and、| で or、- で not"
		                : "名前で探す。空白で and、| で or、- で not";
	if (st->btnFilterAll.Update(mx, my, down, pressed, released)) st->mgrFilter[tab] = 0;
	if (st->btnFilterShown.Update(mx, my, down, pressed, released)) st->mgrFilter[tab] = 1;
	if (st->btnSort.Update(mx, my, down, pressed, released)) st->mgrSort[tab] ^= 1;
	Hint(hint, st->btnSort, tab == 0 ? "自分の順（≡ で並べ替えた順。上から5つはホットキー）／名前順"
	                                 : "重なり順（上ほど手前。≡ で並べ替え）／名前順");

	// プリセットの名前の欄。欄の外を押した時の確定は、一覧で選び直す前に受け取る
	//（別のプリセットの名前にならないように）
	if (tab == 0 && SelectedPreset(st)) {
		st->presetNameField.Update(mx, my, down, pressed, released);
		if (st->presetNameField.TakeResult() == UiTextField::kCommitted) RenamePreset(st);
		if (UiHit(st->presetNameField.rect, mx, my)) hint = "選んだプリセットの名前。打って Enter で変わります";
	}

	// 一覧
	BuildManagerView(st);
	const bool canReorder = ManagerCanReorder(st);
	const LONG hot = ListHotBottom(st->mgrList, st->lineH);
	const bool inList = UiHit(st->mgrList.rect, mx, my) && my < hot;
	if (pressed && canReorder && inList) ArmReorder(st->mgrReorder, st->mgrList, mx, my);
	const int row = st->mgrList.Update(mx, my, pressed && inList);
	if (!inList) st->mgrList.hoveredRow = -1;
	if (row >= 0 && row < (int)st->mgrView.size()) {
		const int idx = st->mgrView[row];
		const bool onDot = mx >= st->mgrList.rect.left + kGripW && mx < st->mgrList.rect.left + kGripW + kDotW;
		ClearMessage(st);
		if (tab == 0) {
			st->selPreset = idx;
			st->presetNameField.text = st->presets[idx].name;
			if (onDot) TogglePreset(st, idx);
		}
		else {
			st->selLayout = idx;
			st->exportPicking = false;
			if (onDot) ToggleShown(st, idx);
		}
	}
	if (canReorder) {
		int fromRow = -1, toRow = -1;
		if (st->mgrReorder.Update(st->mgrList, mx, my, down, pressed && inList, released, deltaMs, fromRow, toRow)) {
			if (tab == 0) MovePresetOrder(st, fromRow, toRow);
			else {
				const int n = (int)st->layouts.size();
				MoveLayoutOrder(st, n - 1 - fromRow, n - 1 - toRow);   // 一覧は上ほど手前（並びの後ろ）
			}
		}
	}
	else st->mgrReorder.Reset();
	st->mgrCursorY = my;
	WheelList(st, st->mgrList, mx, my);
	if (inList) {
		if (tab == 0) hint = canReorder ? "● で出す／しまう（いくつでも重ねて出せる）。≡ を掴むと並べ替え。上から5つはホットキーで出し入れできる"
		                                : "● で出す／しまう（いくつでも重ねて出せる）";
		else          hint = canReorder ? "● で出す／しまう。≡ を掴むと並べ替え（上ほど手前に重なる）"
		                                : "● で出す／しまう";
	}

	if (tab == 0) {
		if (st->btnPresetSave.Update(mx, my, down, pressed, released)) OverwritePreset(st);
		Hint(hint, st->btnPresetSave, "選んだプリセットを、今出しているレイアウトの組み合わせで上書きします");
		if (st->btnPresetDelete.Update(mx, my, down, pressed, released)) DeletePreset(st);
		Hint(hint, st->btnPresetDelete, "選んだプリセットを消します（2回押し。中のレイアウトは消えません）");
		if (st->btnPresetAdd.Update(mx, my, down, pressed, released)) AddPreset(st);
		Hint(hint, st->btnPresetAdd, "今出しているレイアウトの組み合わせに、名前を付けて残します");
		return;
	}

	if (st->btnEdit.Update(mx, my, down, pressed, released)) {
		if (ManagerSelected(st)) BeginEdit(st, st->selLayout);
		else st->message = "レイアウトを選んでください";
	}
	Hint(hint, st->btnEdit, "選んだレイアウトを「作る・貼る」の貼るタブで編集します");
	if (st->btnDelLayout.Update(mx, my, down, pressed, released)) DeleteLayout(st);
	Hint(hint, st->btnDelLayout, "選んだレイアウトを消します（2回押し）");

	if (st->exportPicking) {
		if (st->btnExportFree.Update(mx, my, down, pressed, released)) { st->exportPicking = false; ExportLayout(st, kEditFree); }
		if (st->btnExportPosition.Update(mx, my, down, pressed, released)) { st->exportPicking = false; ExportLayout(st, kEditPosition); }
		if (st->btnExportCancel.Update(mx, my, down, pressed, released)) st->exportPicking = false;
	}
	if (st->btnImportLayout.Update(mx, my, down, pressed, released)) ImportLayout(st);
	Hint(hint, st->btnImportLayout, "書き出されたレイアウト（layout.json）を、ステッカーごと取り込みます");
	if (st->btnExport.Update(mx, my, down, pressed, released) && CanExport(st)) st->exportPicking = true;
	Hint(hint, st->btnExport, "選んだレイアウトを、使っているステッカーごと exports\\ に書き出します");
}

// 作るタブの一覧：自分のステッカーを検索で絞り、並べる
static void BuildLibView(StickerState* st) {
	std::vector<int>& v = st->libView;
	v.clear();
	for (int i : OwnStickers(st))
		if (UiTextContains(st->stickers[i].name.c_str(), st->libSearch.text.c_str())) v.push_back(i);
	if (st->libSort == 0)
		std::stable_sort(v.begin(), v.end(), [&](int a, int b) {
			const long long ta = st->stickers[a].created, tb = st->stickers[b].created;
			return ta != tb ? ta > tb : a > b;
		});
	else
		std::stable_sort(v.begin(), v.end(), [&](int a, int b) { return NameLess(st->stickers[a].name, st->stickers[b].name); });
	st->libList.count = (int)v.size();
	st->libList.ScrollBy(0);
	st->libList.selected = -1;
	for (int r = 0; r < (int)v.size(); ++r) if (v[r] == st->selSticker) { st->libList.selected = r; break; }
}

static void UpdateCreateTab(StickerState* st, int mx, int my, bool down, bool pressed, bool released) {
	std::string& hint = st->editorHint;
	// プルダウンは他より先に見る。開いている間の押下は、下の部品に渡さない
	st->clickDrop.Update(mx, my, pressed);
	if (st->clickDrop.consumed) pressed = false;
	if (st->clickDrop.open || st->clickDrop.hovered)
		hint = "クリックした時にすること。なし／開く（Webページ・ファイル・アプリ）";
	const bool opens = st->clickDrop.selected == kClickOpen;
	st->scaleField.Update(mx, my, down, pressed, released);
	st->nameField.Update(mx, my, down, pressed, released);
	if (opens) st->actionField.Update(mx, my, down, pressed, released);
	if (st->btnPick.Update(mx, my, down, pressed, released)) PickImage(st);
	Hint(hint, st->btnPick, "ステッカーにする画像（PNG・JPG・GIF・BMP）を選びます。元の解像度のまま持ちます");
	if (UiHit(st->scaleField.rect, mx, my)) hint = "基本の倍率。貼る時の倍率は、これにさらに掛かります";
	if (UiHit(st->nameField.rect, mx, my)) hint = "ステッカーの名前。空なら画像のファイル名になります";
	if (opens && UiHit(st->actionField.rect, mx, my))
		hint = "クリックした時に開くWebページ（https://…）やファイル・アプリ";
	if (opens && st->btnBrowseAction.Update(mx, my, down, pressed, released)) BrowseAction(st);
	Hint(hint, st->btnBrowseAction, "クリックで開くファイル・アプリを選びます");
	if (st->btnCreate.Update(mx, my, down, pressed, released)) CreateSticker(st);
	Hint(hint, st->btnCreate, "選んだ画像からステッカーを作ります。できた物は下の一覧に入ります");

	st->libSearch.Update(mx, my, down, pressed, released);
	if (UiHit(st->libSearch.rect, mx, my)) hint = "名前の一部で絞り込みます";
	if (st->btnLibSort.Update(mx, my, down, pressed, released)) st->libSort ^= 1;
	BuildLibView(st);
	const bool inList = UiHit(st->libList.rect, mx, my) && my < ListHotBottom(st->libList, st->lineH);
	const int row = st->libList.Update(mx, my, pressed && inList);
	if (!inList) st->libList.hoveredRow = -1;
	if (row >= 0 && row < (int)st->libView.size()) { st->selSticker = st->libView[row]; ClearMessage(st); }
	WheelList(st, st->libList, mx, my);
	if (st->libList.hoveredRow >= 0 && st->libList.hoveredRow < (int)st->libView.size()) {
		const Sticker& s = st->stickers[st->libView[st->libList.hoveredRow]];
		char buf[96];
		sprintf_s(buf, "%d × %d px  × %s", s.srcW, s.srcH, FormatScale(s.scale).c_str());
		hint = s.name + "  " + buf + (s.imported ? "\n他の人が作った物（クリックで開くのはWebページだけ）" : "")
			+ (s.action.empty() ? std::string() : "\nクリックで開く：" + s.action);
	}
	if (st->btnImportSticker.Update(mx, my, down, pressed, released)) ImportSticker(st);
	Hint(hint, st->btnImportSticker, "他の人のステッカー（sticker.json）を選んで、自分のステッカーに取り込みます");
	if (st->btnOpenFolder.Update(mx, my, down, pressed, released)) {
		MakeDir(StickersRoot(st));
		ShellExecuteW(nullptr, L"open", ToWide(StickersRoot(st)).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
	}
	Hint(hint, st->btnOpenFolder, "ステッカーのフォルダ（stickers\\）を開きます。ステッカーのフォルダを持ち出す・入れて「Reload」で読む、ができます");
	if (st->btnRescan.Update(mx, my, down, pressed, released)) {
		// 増えた物だけ足す（消えた物は「削除」で。添字が変わると貼ってある物が迷子になる）
		const int added = LoadStickersIn(st, StickersRoot(st), "");
		st->message = "読み直しました（" + std::to_string(added) + " 件追加）";
	}
	Hint(hint, st->btnRescan, "stickers\\ フォルダに入れた物を読み込みます");
	if (st->btnDeleteSticker.Update(mx, my, down, pressed, released)) DeleteSticker(st);
	Hint(hint, st->btnDeleteSticker, "選んだステッカーを消します（2回押し。使っているレイアウトがあれば消せません）");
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
		if (st->anchorDrop.open || st->anchorDrop.hovered)
			hint = "基準。画面のどの隅・辺からの位置で持つかを選びます（見た目の位置は変わりません）";
	}

	st->layoutNameField.Update(mx, my, down, pressed, released);
	if (UiHit(st->layoutNameField.rect, mx, my)) hint = "レイアウトの名前。Save した時にこの名前になります";
	if (st->btnOthers.Update(mx, my, down, pressed, released)) {
		st->hideOthers = !st->hideOthers;
		SyncVisibility(st);
	}
	Hint(hint, st->btnOthers, "編集中のレイアウト以外を隠します（表示の設定は変わりません）");
	if (st->btnSave.Update(mx, my, down, pressed, released)) SaveEditing(st);
	Hint(hint, st->btnSave, "このレイアウトを保存します");

	// ステッカー（検索で絞る）
	st->searchField.Update(mx, my, down, pressed, released);
	if (UiHit(st->searchField.rect, mx, my)) hint = "名前の一部で絞り込みます";
	const std::vector<int> lib = FilteredStickers(st);
	st->placeLibList.count = (int)lib.size();
	if (st->placeLibList.selected >= st->placeLibList.count) st->placeLibList.selected = -1;
	st->placeLibList.ScrollBy(0);
	const bool inLib = UiHit(st->placeLibList.rect, mx, my) && my < ListHotBottom(st->placeLibList, st->lineH);
	st->placeLibList.Update(mx, my, pressed && inLib);
	if (!inLib) st->placeLibList.hoveredRow = -1;
	WheelList(st, st->placeLibList, mx, my);
	if (inLib) hint = "右の「貼った物」へドラッグすると、落とした位置に貼ります。選んで「貼る ▶」でも貼れます";

	// 左の一覧から右の一覧へのドラッグ：少し動かしたら掴み、右の一覧の上で離すとその位置に貼る
	if (pressed && inLib) {
		st->libPressRow = st->placeLibList.RowAt(mx, my);
		st->libPressX = mx;
		st->libPressY = my;
		st->libDragging = false;
	}
	if (down && st->libPressRow >= 0 && !st->libDragging) {
		const int dx = mx - st->libPressX, dy = my - st->libPressY;
		if (dx * dx + dy * dy > 36 && st->libPressRow < (int)lib.size()) {
			st->libDragging = true;
			st->libDragSticker = lib[(size_t)st->libPressRow];
		}
	}
	if (st->libDragging) {
		st->itemCursorX = mx;
		st->itemCursorY = my;
		hint = UiHit(st->itemList.rect, mx, my) ? "離すと、ここに貼ります（線の位置の重なり）" : "右の「貼った物」に落とすと貼ります";
	}
	if (released || !down) {
		if (st->libDragging && released && UiHit(st->itemList.rect, mx, my)) {
			st->itemList.count = (int)L->items.size();
			const int r = DropRow(st, my);
			AddItemAt(st, st->libDragSticker, (int)L->items.size() - r);   // 行 r に入る items の位置
			it = Selected(st);
		}
		st->libPressRow = -1;
		st->libDragging = false;
	}

	// 貼った物（上ほど手前）。≡ を掴むか長押しで並べ替え
	st->itemList.count = (int)L->items.size();
	st->itemList.ScrollBy(0);
	st->itemList.selected = ItemToRow(*L, st->selItem);
	const bool inItems = UiHit(st->itemList.rect, mx, my) && my < ListHotBottom(st->itemList, st->lineH);
	if (pressed && inItems) ArmReorder(st->itemReorder, st->itemList, mx, my);
	const int picked = st->itemList.Update(mx, my, pressed && inItems);
	if (!inItems) st->itemList.hoveredRow = -1;
	if (picked >= 0) SelectItem(st, RowToItem(*L, picked));
	// 掴んだまま左の一覧の上で離すと外す（並べ替えはしない）
	const bool overLib = UiHit(st->placeLibList.rect, mx, my);
	int fromRow = -1, toRow = -1;
	if (st->itemReorder.dragging && released && overLib) {
		const int from = st->itemReorder.from;
		st->itemReorder.Reset();
		SelectItem(st, RowToItem(*L, from));
		RemoveItem(st);
	}
	else if (st->itemReorder.Update(st->itemList, mx, my, down, pressed && inItems, released, deltaMs, fromRow, toRow))
		MoveItemOrder(st, RowToItem(*L, fromRow), RowToItem(*L, toRow));
	if (!st->libDragging) { st->itemCursorX = mx; st->itemCursorY = my; }
	WheelList(st, st->itemList, mx, my);
	if (inItems) hint = "上ほど手前に重なります。≡ を掴むか長押しして上下に動かすと並べ替え、左の一覧へ落とすと外します";
	if (st->itemReorder.dragging && overLib) hint = "離すと外します";

	if (st->btnAdd.Update(mx, my, down, pressed, released)) AddItem(st);
	Hint(hint, st->btnAdd, "選んだステッカーを画面の真ん中に貼ります");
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
	if (!full) {
		if (UiHit(RECT{ 10, 418, kEditorW - 10, 482 }, mx, my))
			hint = "「使うだけ」で受け取ったレイアウトなので、倍率・触り方・層は変えられません";
		return;
	}
	st->itemScaleField.Update(mx, my, down, pressed, released);
	if (UiHit(st->itemScaleField.rect, mx, my)) hint = "この1枚の倍率（ステッカーの基本の倍率に掛かります）";
	for (int k = 0; k < 3; ++k) {
		if (st->btnInteract[k].Update(mx, my, down, pressed, released) && it->interact != kInteractOrder[k]) {
			it->interact = kInteractOrder[k];
			ApplyAttrs(st, *L, *it);
			L->dirty = true;
		}
		Hint(hint, st->btnInteract[k], "通常＝クリックできる／無視＝クリックが下へ抜ける／動かせる＝マウスで動かせる");
	}
	for (int k = 0; k < 2; ++k) {
		const int layer = k == 0 ? MS_LAYER_OVERLAY : MS_LAYER_DESKTOP;
		if (st->btnLayer[k].Update(mx, my, down, pressed, released)) {
			if (L->layerMode != kLayerDefault) st->message = "管理画面でこのレイアウトの層が「Default」の時だけ、1枚ごとに変えられます";
			else if (it->layer != layer) {
				it->layer = layer;
				ApplyAttrs(st, *L, *it);
				L->dirty = true;
			}
		}
		Hint(hint, st->btnLayer[k], "Overlay＝いつも手前／Desktop＝ウィンドウの奥（デスクトップの上）");
	}
}

static void UpdateEditor(StickerState* st, int mx, int my, bool down, bool pressed, bool released, double deltaMs) {
	st->editorHint.clear();
	if (st->btnFold.Update(mx, my, down, pressed, released)) SetFolded(st, !st->folded);
	Hint(st->editorHint, st->btnFold, st->folded ? "元の大きさに戻します" : "題の行だけに畳みます（貼った物を見ながら動かす時に）");
	if (st->btnCloseEditor.Update(mx, my, down, pressed, released)) {
		Layout* L = Editing(st);
		const bool unsaved = L && (L->dirty || (L->draft && !L->items.empty()));
		if (unsaved && !ArmOrFire(st, st->btnCloseEditor, st->editorHostId)) {
			st->message = "保存していない変更があります。もう一度押すと、保存せずに閉じます（保存した状態に戻します）";
			if (st->folded) SetFolded(st, false);   // 理由が読めるように広げる
			return;
		}
		if (L && (unsaved || L->draft)) RevertEditing(st);   // 保存した状態に戻す。下書きは捨てる
		else if (L) EndEdit(st);
		SetFolded(st, false);
		st->editorVisible = false;
		st->anchorDrop.Close();
		return;
	}
	Hint(st->editorHint, st->btnCloseEditor, "編集を終えて閉じます");
	if (st->folded) return;
	if (st->btnTabCreate.Update(mx, my, down, pressed, released)) { st->tab = 0; st->anchorDrop.Close(); }
	if (st->btnTabPlace.Update(mx, my, down, pressed, released)) st->tab = 1;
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
	if (!st->editorVisible || st->folded) return;
	if (st->tab == 0) {
		for (int r = 0; r < (int)st->libView.size(); ++r)
			if (st->libList.RowVisible(r)) EnsureTexture(st, st->stickers[st->libView[r]]);
	}
	else {
		const std::vector<int> lib = FilteredStickers(st);
		for (int r = 0; r < (int)lib.size(); ++r)
			if (st->placeLibList.RowVisible(r)) EnsureTexture(st, st->stickers[lib[r]]);
	}
}

// 作る・貼るの欄の確定・取り消しを受け取る。
// パネルの外を押して確定した時は、画面の物を選び直す前に受け取る（前に選んでいた物に当てるため）
static void TakeEditorResults(StickerState* st) {
	if (st->scaleField.TakeResult() == UiTextField::kCommitted) {
		float v = 1.0f;
		if (!ParseScale(st->scaleField.text, v)) v = 1.0f;
		st->scaleField.text = FormatScale(v);
	}
	st->nameField.TakeResult();
	st->actionField.TakeResult();
	st->searchField.TakeResult();
	st->libSearch.TakeResult();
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
}

// パネルの外を押したら、その外のパネルの欄は確定して抜ける（2つのパネルで文字入力を取り合わないように）
static void LeaveFields(UiTextField* const* fields, int count, bool down, bool pressed, bool released) {
	for (int i = 0; i < count; ++i) fields[i]->Update(-100000, -100000, down, pressed, released);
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

	UpdatePanelGrab(st, kManager, down);
	UpdatePanelGrab(st, kEditor, down);

	UiTextField* edFields[] = { &st->scaleField, &st->nameField, &st->actionField, &st->libSearch,
		&st->layoutNameField, &st->searchField, &st->xField, &st->yField, &st->itemScaleField };
	UiTextField* mgrFields[] = { &st->mgrSearch, &st->presetNameField };
	const int edCount = (int)(sizeof(edFields) / sizeof(edFields[0]));
	const int mgrCount = (int)(sizeof(mgrFields) / sizeof(mgrFields[0]));

	int mx = 0, my = 0;
	const bool onManager = st->managerVisible && !st->canvasDragging && PanelCursor(st, st->managerHostId, mx, my);
	if (onManager) UpdateManager(st, mx, my, down, pressed, released, deltaMs);
	else {
		st->managerHint.clear();
		st->mgrList.hoveredRow = -1;
		if (pressed) { st->layerDrop.Close(); LeaveFields(mgrFields, mgrCount, down, pressed, released); }
		if (st->presetNameField.TakeResult() == UiTextField::kCommitted) RenamePreset(st);
		if (!down || released) st->mgrReorder.Reset();
	}
	const bool onEditor = st->editorVisible && !st->canvasDragging && PanelCursor(st, st->editorHostId, mx, my);
	if (onEditor) UpdateEditor(st, mx, my, down, pressed, released, deltaMs);
	else {
		st->editorHint.clear();
		if (pressed) {
			st->anchorDrop.Close();
			LeaveFields(edFields, edCount, down, pressed, released);
			TakeEditorResults(st);
		}
		// パネルの外で離したら、並べ替え・貼るドラッグはやめる（確定はパネルの中で離した時だけ）
		if (!down || released) {
			st->itemReorder.Reset();
			st->libPressRow = -1;
			st->libDragging = false;
		}
	}

	// 画面に貼った物：パネルの上を押した時は見ない
	if (!onManager && !onEditor) UpdateCanvas(st, pressed, released);
	else if (released && st->pressHostId) UpdateCanvas(st, false, released);
	if (st->editLayout >= 0 && st->editorVisible && st->tab == 1) RefreshFields(st);

	// 貼った物を掴んで動かしている間は、パネルを薄くして素通しにする（下に置けるように）
	const bool wasDragging = st->canvasDragging;
	st->canvasDragging = false;
	if (st->pressHostId && down && st->host->GetSurfaceRect) {
		Placement pl{};
		if (st->host->GetSurfaceRect(st->host->host, st->pressHostId, &pl))
			st->canvasDragging = pl.offX != st->pressPl.offX || pl.offY != st->pressPl.offY || pl.anchor != st->pressPl.anchor;
		if (wakeMs < 0 || wakeMs > 16) wakeMs = 16;   // 離すまで見張る
	}
	if (wasDragging != st->canvasDragging && st->host->RequestRedraw) st->host->RequestRedraw(st->host->host);

	EnsureListTextures(st);

	// 文字入力。外す側を先に流す（後から入る側の入力を、外す側が終わらせてしまわないように）
	bool edFocus = false;
	for (UiTextField* f : edFields) if (f->focused) edFocus = true;
	if (edFocus) {
		st->mgrTextInput.Pump(st->host, st->managerHostId, mgrFields, mgrCount, deltaMs);
		st->textInput.Pump(st->host, st->editorHostId, edFields, edCount, deltaMs);
	}
	else {
		st->textInput.Pump(st->host, st->editorHostId, edFields, edCount, deltaMs);
		st->mgrTextInput.Pump(st->host, st->managerHostId, mgrFields, mgrCount, deltaMs);
	}
	st->mgrSearch.TakeResult();
	const UiTextField::Result rn = st->presetNameField.TakeResult();
	if (rn == UiTextField::kCommitted) RenamePreset(st);
	else if (rn == UiTextField::kCanceled) { if (Preset* p = SelectedPreset(st)) st->presetNameField.text = p->name; }
	if (!st->presetNameField.focused) {   // 打っていない間は、選んでいるプリセットの名前を出す
		const Preset* p = SelectedPreset(st);
		st->presetNameField.text = p ? p->name : std::string();
	}
	TakeEditorResults(st);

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

	// 長押しを待っている間・掴んでいる間は、入力が無くても起こしてもらう
	for (const UiListReorder* r : { &st->itemReorder, &st->mgrReorder }) {
		const int holdMs = r->WakeAfterMs();
		if (holdMs >= 0 && (wakeMs < 0 || holdMs < wakeMs)) wakeMs = holdMs;
	}
	if (wakeMs >= 0 && st->host->RequestUpdateAfter) st->host->RequestUpdateAfter(st->host->host, wakeMs);

	st->input.Update(deltaMs);
}

// --- 描画 -------------------------------------------------------------

static int TextW(const DrawContext* dc, const char* s) { return dc->TextWidth ? dc->TextWidth(dc->impl, s) : 8 * (int)strlen(s); }
static void Fill(const DrawContext* dc, const RECT& r, const UiColor& c, float a) { dc->FillRect(dc->impl, r, c.r, c.g, c.b, a); }
static UiColor Faded(const UiColor& c, float a) { return UiColor{ c.r, c.g, c.b, a }; }

static void Label(const DrawContext* dc, const char* text, int x, int y) {
	if (dc->DrawText) dc->DrawText(dc->impl, text, x, y);
}
// 矩形の高さの中央に文字を置く
static void LabelIn(const DrawContext* dc, const char* text, int x, const RECT& row) {
	if (dc->DrawText) dc->DrawText(dc->impl, text, x, UiTextTop(dc, row));
}
static void DimIn(const DrawContext* dc, const char* text, int x, const RECT& row, const UiStyle& s) {
	UiDrawTextColored(dc, text, x, UiTextTop(dc, row), s.dim);
}

// 1段目：画面の名前と、下の区切り線（基盤の画面と同じ形）
static void DrawTitleRow(const DrawContext* dc, int W, const char* title, const UiStyle& s) {
	UiDrawTextIn(dc, RECT{ 10, 8, W - 10, 36 }, title, 2);
	Fill(dc, RECT{ 10, kTitleBottom + 1, W - 10, kTitleBottom + 2 }, s.dim, 0.3f);
}

// 押せない時は薄く描く（受け取ったレイアウトで変えられない項目・何も選んでいない時など）
static void DrawButtonEnabled(const DrawContext* dc, const UiButton& b, const char* label, bool enabled, const UiStyle& s) {
	if (enabled) { UiDrawButton(dc, b, label, s); return; }
	Fill(dc, b.rect, s.item, s.item.a * 0.4f);
	const int tw = TextW(dc, label);
	UiDrawTextColored(dc, label, (int)b.rect.left + ((int)(b.rect.right - b.rect.left) - tw) / 2, UiTextTop(dc, b.rect), s.dim);
}
// 目立たせるボタン（次に押す物・保存していない時の Save）
static void DrawAccentButton(const DrawContext* dc, const UiButton& b, const char* label, bool accent, const UiStyle& s) {
	if (!accent) { UiDrawButton(dc, b, label, s); return; }
	const UiColor& c = b.pressed ? s.itemActive : (b.hovered ? s.itemHover : s.selected);
	Fill(dc, b.rect, c, c.a);
	UiDrawTextCentered(dc, b.rect, label);
}
// 「もう一度押すと実行」を構えている間は、問題の色で塗る（広いボタンは文字も変える）
static void DrawButtonArmable(StickerState* st, const DrawContext* dc, const UiButton& b, const char* label, bool enabled = true) {
	const UiStyle& s = st->style;
	if (st->armed != &b) { DrawButtonEnabled(dc, b, label, enabled, s); return; }
	Fill(dc, b.rect, UiColor{ s.danger.r * 0.75f, s.danger.g * 0.6f, s.danger.b * 0.6f, 1.0f }, 0.95f);
	const bool wide = (b.rect.right - b.rect.left) >= TextW(dc, "もう一度押す") + 8;
	UiDrawTextCentered(dc, b.rect, wide ? "もう一度押す" : label);
}
// 選んでいる方を選択色にするボタン（タブ・表示の切替・並んだ選択肢）
static void DrawSelectable(const DrawContext* dc, const UiButton& b, bool on, const char* label, const UiStyle& s, bool enabled = true) {
	if (!enabled) {
		Fill(dc, b.rect, on ? s.selected : s.item, (on ? s.selected.a : s.item.a) * 0.35f);
		const int tw = TextW(dc, label);
		UiDrawTextColored(dc, label, (int)b.rect.left + ((int)(b.rect.right - b.rect.left) - tw) / 2, UiTextTop(dc, b.rect), s.dim);
		return;
	}
	const UiColor& c = on ? s.selected : (b.pressed ? s.itemActive : (b.hovered ? s.itemHover : s.item));
	Fill(dc, b.rect, c, c.a);
	UiDrawTextCentered(dc, b.rect, label);
}
// 四角に印のある切り替え（ほかを隠す・自動）
static void DrawCheck(const DrawContext* dc, const UiButton& b, bool on, const char* label, const UiStyle& s) {
	const UiColor& c = b.pressed ? s.itemActive : (b.hovered ? s.itemHover : s.item);
	Fill(dc, b.rect, c, c.a * 0.7f);
	const int cy = (int)(b.rect.top + b.rect.bottom) / 2;
	const RECT box{ b.rect.left + 8, cy - 6, b.rect.left + 20, cy + 6 };
	UiDrawFrame(dc, box, UiColor{ 1, 1, 1, 0.85f });
	if (on) Fill(dc, RECT{ box.left + 3, box.top + 3, box.right - 3, box.bottom - 3 }, s.accent, 1.0f);
	UiDrawTextIn(dc, RECT{ box.right, b.rect.top, b.rect.right, b.rect.bottom }, label, 6);
}

// 一覧の左の ≡（掴むと並べ替え）
static void DrawGrip(const DrawContext* dc, const RECT& row, const UiStyle& s) {
	const int cx = (int)row.left + kGripW / 2, cy = (int)(row.top + row.bottom) / 2;
	for (int dy = -5; dy <= 5; dy += 5)
		Fill(dc, RECT{ cx - 5, cy + dy - 1, cx + 5, cy + dy + 1 }, s.dim, 0.7f);
}
// 錠前（「使うだけ」で受け取った物）。文字に頼らず四角で描く（どのフォントでも出るように）
static void DrawLock(const DrawContext* dc, int x, int y, const UiColor& c) {
	Fill(dc, RECT{ x + 3, y, x + 11, y + 2 }, c, c.a);           // つる（上）
	Fill(dc, RECT{ x + 3, y, x + 5, y + 7 }, c, c.a);            // つる（左）
	Fill(dc, RECT{ x + 9, y, x + 11, y + 7 }, c, c.a);           // つる（右）
	Fill(dc, RECT{ x, y + 7, x + 14, y + 17 }, c, c.a);          // 本体
	Fill(dc, RECT{ x + 6, y + 10, x + 8, y + 14 }, UiColor{ 0.1f, 0.11f, 0.13f, 1 }, 1.0f);   // 鍵穴
}
// クリックで開く物がある印（右上への矢印）
static void DrawLinkMark(const DrawContext* dc, int x, int y, const UiColor& c) {
	for (int i = 0; i < 8; ++i) Fill(dc, RECT{ x + i, y + 9 - i, x + i + 2, y + 11 - i }, c, c.a);
	Fill(dc, RECT{ x + 4, y, x + 11, y + 2 }, c, c.a);
	Fill(dc, RECT{ x + 9, y, x + 11, y + 7 }, c, c.a);
}
// 小さな札（Desktop・Overlay・編集中）。右端を right に合わせ、幅を返す
static int DrawChip(const DrawContext* dc, int right, const RECT& row, const char* text, const UiColor& c) {
	const int w = TextW(dc, text) + 10;
	const int th = dc->TextHeight ? dc->TextHeight(dc->impl) : 18;
	const int cy = (int)(row.top + row.bottom) / 2;
	const RECT r{ right - w, cy - th / 2 - 1, right, cy + th / 2 + 1 };
	Fill(dc, r, c, 0.18f);
	UiDrawFrame(dc, r, Faded(c, 0.6f));
	UiDrawTextColored(dc, text, (int)r.left + 5, UiTextTop(dc, r), c);
	return w;
}

// 一覧の背景・行の背景・枠（はみ出している時だけ、つまみと目立つ枠と「▼」）
static void DrawListBack(const DrawContext* dc, const UiList& l, const UiStyle& s) { Fill(dc, l.rect, s.item, 0.25f); }
static RECT ListRow(const UiList& l, int i) { RECT r = l.RowRect(i); r.right -= 9; return r; }   // スクロールバーに掛けない
static void DrawRowBack(const DrawContext* dc, const UiList& l, int i, const UiStyle& s) {
	const RECT r = ListRow(l, i);
	if (i == l.selected)        Fill(dc, r, s.selected, s.selected.a);
	else if (i == l.hoveredRow) Fill(dc, r, s.itemHover, s.itemHover.a);
}
static void DrawListFrame(const DrawContext* dc, const UiList& l, const UiStyle& s) {
	UiDrawScrollbar(dc, RECT{ l.rect.left, l.rect.top + 1, l.rect.right - 1, l.rect.bottom - 1 }, 8,
		l.scroll, l.VisibleRows(), l.count, s);
	UiDrawScrollFrame(dc, l.rect, 9, l.scroll, l.VisibleRows(), l.count, s);
}
// 並べ替えの途中：掴んだ行の元の場所は空け、入る場所に線、掴んだ行はカーソルに付いてくる
template <class DrawRowFn>
static void DrawReorder(const DrawContext* dc, const UiList& l, const UiListReorder& r, int cursorY, const UiStyle& s, DrawRowFn drawRow) {
	if (!r.dragging || r.from < 0) return;
	if (r.target >= 0 && r.target != r.from && l.RowVisible(r.target)) {
		const RECT row = ListRow(l, r.target);
		const LONG y = (r.target > r.from) ? row.bottom - 2 : row.top - 1;   // 下へ動かす時は行の下、上へは行の上
		Fill(dc, RECT{ row.left + 2, y, row.right - 2, y + 3 }, s.accent, 1.0f);
	}
	int top = cursorY - l.rowHeight / 2;
	if (top < (int)l.rect.top - l.rowHeight / 2) top = (int)l.rect.top - l.rowHeight / 2;
	if (top > (int)l.rect.bottom - l.rowHeight / 2) top = (int)l.rect.bottom - l.rowHeight / 2;
	const RECT g{ l.rect.left + 12, top, l.rect.right + 2, top + l.rowHeight };
	Fill(dc, g, s.selected, 0.85f);
	UiDrawFrame(dc, g, s.accent);
	drawRow(g, r.from);
}

// 掴んでいる物をカーソルに付けて描く（一覧の外へ持ち出した時・別の一覧へ運ぶ時）
template <class DrawFn>
static void DrawGhost(const DrawContext* dc, int cx, int cy, int w, int h, const UiColor& edge, const UiStyle& s, DrawFn draw) {
	const RECT g{ cx + 12, cy + 4, cx + 12 + w, cy + 4 + h };   // カーソルの右下（入る位置の線を隠さない）
	Fill(dc, g, s.selected, 0.85f);
	UiDrawFrame(dc, g, edge);
	draw(g);
}

// 詳細欄：枠を描き、一番下に直前の操作の結果（2行まで）。残りの範囲（説明・選んだ物の中身を描く所）を返す
static RECT DrawDetailFrame(StickerState* st, const DrawContext* dc, const RECT& box) {
	const UiStyle& s = st->style;
	Fill(dc, box, s.item, 0.25f);
	UiDrawFrame(dc, box, Faded(s.dim, 0.35f));
	RECT rest{ box.left + 2, box.top + 6, box.right - 2, box.bottom - 4 };
	if (!st->message.empty()) {
		const int lh = st->lineH;
		const int maxW = (int)(box.right - box.left) - s.padX * 2;
		const std::vector<std::string> lines = UiWrapText(dc, st->message.c_str(), maxW, 2);
		const int top = (int)box.bottom - 6 - lh * (int)lines.size();
		Fill(dc, RECT{ box.left + 8, top - 5, box.right - 8, top - 4 }, s.dim, 0.25f);
		for (size_t i = 0; i < lines.size(); ++i)
			Label(dc, lines[i].c_str(), (int)box.left + s.padX, top + (int)i * lh);
		rest.bottom = top - 8;
	}
	return rest;
}

// 初めて（レイアウトが1つも無い）の手順
static void DrawFirstSteps(const DrawContext* dc, const RECT& box, const UiStyle& s) {
	const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
	int y = (int)box.top + 14;
	const char* steps[] = { "画像からステッカーを作る", "レイアウトに貼る", "● で出す" };
	for (int i = 0; i < 3; ++i) {
		char n[4];
		sprintf_s(n, "%d", i + 1);
		UiDrawTextColored(dc, n, (int)box.left + 20, y, s.accent);
		Label(dc, steps[i], (int)box.left + 44, y);
		y += lh + 10;
	}
	UiDrawTextColored(dc, "右上の「作る・貼る」から", (int)box.left + 20, y + 4, s.dim);
}

// --- 描画：ステッカー（管理） ----------------------------------------------

static bool HasLayouts(StickerState* st) {
	for (const Layout& L : st->layouts) if (!L.draft) return true;
	return false;
}

// 一覧の1行（プリセットかレイアウト）。≡・●○・名前・右端の印
static void DrawManagerRow(StickerState* st, const DrawContext* dc, const RECT& r, int idx, bool grip) {
	const UiStyle& s = st->style;
	if (grip) DrawGrip(dc, r, s);
	const RECT dot{ r.left + kGripW, r.top + 3, r.left + kGripW + kDotW - 2, r.bottom - 3 };
	int right = (int)r.right - 6;
	bool on = false;
	std::string name;
	bool dimName = false;
	if (st->mgrTab == 0) {
		const Preset& p = st->presets[idx];
		on = PresetOn(st, p);
		name = p.name;
		const std::string key = PresetHotkeyText(st, idx);
		if (!key.empty()) {
			const int kw = TextW(dc, key.c_str());
			UiDrawTextColored(dc, key.c_str(), right - kw, UiTextTop(dc, r), s.dim);
			right -= kw + 8;
		}
	}
	else {
		const Layout& L = st->layouts[idx];
		on = L.shown;
		name = LayoutName(L);
		dimName = L.draft;
		if (L.dirty || (L.draft && !L.items.empty()))   // 保存していない変更は、左端に目立つ色の帯
			Fill(dc, RECT{ r.left, r.top + 4, r.left + 3, r.bottom - 4 }, s.accent, s.accent.a);
		if (IsEditing(st, L)) right -= DrawChip(dc, right, r, "編集中", s.accent) + 6;
		if (PositionOnly(L)) { DrawLock(dc, right - 14, (r.top + r.bottom) / 2 - 9, s.dim); right -= 20; }
		if (L.layerMode != kLayerDefault) right -= DrawChip(dc, right, r, kLayerModeShort[L.layerMode], s.accent) + 6;
	}
	Fill(dc, dot, s.item, 0.9f);
	if (on) UiDrawTextCentered(dc, dot, "●");
	else {
		const int tw = TextW(dc, "○");
		UiDrawTextColored(dc, "○", (int)dot.left + ((int)(dot.right - dot.left) - tw) / 2, UiTextTop(dc, dot), s.dim);
	}
	const RECT text{ dot.right + 4, r.top, right, r.bottom };
	if (dimName) UiDrawTextColored(dc, UiEllipsize(dc, name.c_str(), (int)(text.right - text.left) - 8).c_str(), (int)text.left + 4, UiTextTop(dc, text), s.dim);
	else UiDrawTextClipped(dc, text, name.c_str(), 4);
}

// 詳細欄の中身（説明が無い時）：選んでいる物
static void DrawManagerSelection(StickerState* st, const DrawContext* dc, const RECT& area) {
	const UiStyle& s = st->style;
	const int lh = st->lineH;
	const int x = (int)area.left + s.padX - 2;
	int y = (int)area.top;
	if (st->mgrTab == 0) {
		const Preset* p = SelectedPreset(st);
		if (!p) return;
		const std::string key = PresetHotkeyText(st, st->selPreset);
		const int kw = key.empty() ? 0 : TextW(dc, key.c_str()) + 8;
		UiDrawTextClipped(dc, RECT{ area.left, y, area.right - kw, y + lh }, p->name.c_str(), s.padX - 2);
		if (!key.empty()) UiDrawTextColored(dc, key.c_str(), (int)area.right - kw, y, s.dim);
		y += lh + 6;
		if (p->layouts.empty()) { UiDrawTextColored(dc, "（何も出さない）", x + 8, y, s.dim); return; }
		for (const PresetEntry& e : p->layouts) {
			if (y + lh > area.bottom) break;
			const int li = FindLayout(st, e.name);
			const bool shown = li >= 0 && st->layouts[li].shown;
			const RECT row{ area.left, y, area.right, y + lh };
			UiDrawTextColored(dc, shown ? "●" : "○", x + 8, y, shown ? UiColor{ 1, 1, 1, 1 } : s.dim);
			const int nx = x + 8 + TextW(dc, "●") + 8;
			UiDrawTextColored(dc, e.name.c_str(), nx, y, shown ? UiColor{ 1, 1, 1, 1 } : s.dim);
			int cx = nx + TextW(dc, e.name.c_str()) + 10;
			if (li < 0) UiDrawTextColored(dc, "見つからない", cx, y, s.warn);
			else if (e.layerMode != kLayerDefault) {
				const int w = TextW(dc, kLayerModeShort[e.layerMode]) + 10;
				DrawChip(dc, cx + w, row, kLayerModeShort[e.layerMode], s.accent);
			}
			y += lh + 2;
		}
		return;
	}
	const Layout* L = ManagerSelected(st);
	if (!L) return;
	const std::string name = LayoutName(*L);
	Label(dc, name.c_str(), x, y);
	if (PositionOnly(*L)) DrawLock(dc, x + TextW(dc, name.c_str()) + 8, y + (lh - 17) / 2, UiColor{ 1, 1, 1, 0.9f });
	y += lh + 6;
	if (PositionOnly(*L)) {
		UiDrawTextColored(dc, "作った人が「使うだけ」で渡した物", x, y, s.dim); y += lh;
		UiDrawTextColored(dc, "位置と重なり順だけ変えられる", x, y, s.dim); y += lh;
	}
	else if (L->imported) { UiDrawTextColored(dc, "受け取った物（自由に使える）", x, y, s.dim); y += lh; }
	if (L->parsed) {
		const std::string n = "貼った物 " + std::to_string(L->items.size());
		UiDrawTextColored(dc, n.c_str(), x, y, s.dim);
		y += lh;
	}
	if (IsEditing(st, *L)) UiDrawTextColored(dc, "編集中", x, y, s.accent);
}

// 書き出し方を選ぶ（詳細欄の中に出す）
static void DrawExportPicker(StickerState* st, const DrawContext* dc, const RECT& area) {
	const UiStyle& s = st->style;
	const Layout* L = ManagerSelected(st);
	const std::string title = "「" + (L ? L->name : std::string()) + "」を書き出す";
	UiDrawTextClipped(dc, RECT{ area.left, area.top, area.right, area.top + st->lineH }, title.c_str(), s.padX - 2);
	const UiButton& a = st->btnExportFree;
	const UiButton& b = st->btnExportPosition;
	UiDrawButton(dc, a, "", s);
	UiDrawButton(dc, b, "", s);
	LabelIn(dc, "自由に使える", (int)a.rect.left + 10, a.rect);
	DimIn(dc, "相手も編集できる", (int)a.rect.left + 130, a.rect, s);
	DrawLock(dc, (int)b.rect.left + 10, (b.rect.top + b.rect.bottom) / 2 - 9, UiColor{ 1, 1, 1, 0.9f });
	LabelIn(dc, "使うだけ", (int)b.rect.left + 32, b.rect);
	DimIn(dc, "位置と重なり順だけ", (int)b.rect.left + 130, b.rect, s);
	UiDrawButton(dc, st->btnExportCancel, "Cancel", s);
}

static void DrawManager(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	st->lineH = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
	const int W = dc->width, H = dc->height;
	if (st->canvasDragging) {   // 貼った物を動かしている間は薄く（下が見えるように）
		Fill(dc, RECT{ 0, 0, W, H }, s.panel, 0.2f);
		UiDrawTextColored(dc, "ステッカー", 12, UiTextTop(dc, RECT{ 0, 8, W, 36 }), Faded(s.dim, 0.6f));
		return;
	}
	Fill(dc, RECT{ 0, 0, W, H }, s.panel, s.panel.a);
	const int tab = st->mgrTab;
	BuildManagerView(st);   // 操作で増減した直後でも、今の中身で描く

	// 1段目
	DrawTitleRow(dc, W, "ステッカー", s);
	DrawAccentButton(dc, st->btnOpenEditor, "作る・貼る", !HasLayouts(st), s);
	UiDrawButton(dc, st->btnMgrClose, "×", s);
	DrawSelectable(dc, st->btnTabPreset, tab == 0, "プリセット", s);
	DrawSelectable(dc, st->btnTabLayout, tab == 1, "レイアウト", s);

	// 2段目：検索・表示
	UiDrawTextFieldHint(dc, st->mgrSearch, tab == 0 ? "プリセットを探す" : "レイアウトを探す", s);
	DrawSelectable(dc, st->btnFilterAll, st->mgrFilter[tab] == 0, "全部", s);
	DrawSelectable(dc, st->btnFilterShown, st->mgrFilter[tab] == 1, "表示中", s);

	// 列の見出しと並び
	{
		const RECT col{ 10, st->btnSort.rect.top, st->btnSort.rect.left - 6, st->btnSort.rect.bottom };
		DimIn(dc, "表示", 12, col, s);
		char buf[64];
		sprintf_s(buf, "%s  %d", tab == 0 ? "プリセット" : "レイアウト", (int)st->mgrView.size());
		DimIn(dc, buf, (int)st->mgrList.rect.left + kGripW + kDotW + 6, col, s);
		const char* sortLabel = st->mgrSort[tab] == 1 ? "並び：名前順" : (tab == 0 ? "並び：自分の順" : "並び：重なり順");
		UiDrawButton(dc, st->btnSort, sortLabel, s);
	}

	// 一覧
	const UiList& l = st->mgrList;
	const bool grip = ManagerCanReorder(st);
	DrawListBack(dc, l, s);
	for (int i = 0; i < (int)st->mgrView.size(); ++i) {
		if (!l.RowVisible(i)) continue;
		if (st->mgrReorder.dragging && i == st->mgrReorder.from) { Fill(dc, ListRow(l, i), s.item, 0.6f); continue; }
		DrawRowBack(dc, l, i, s);
		DrawManagerRow(st, dc, ListRow(l, i), st->mgrView[i], grip);
	}
	if (st->mgrView.empty()) {
		const bool narrowed = !Trim(st->mgrSearch.text).empty() || st->mgrFilter[tab] != 0;
		if (narrowed) DimIn(dc, "見つかりません", (int)l.rect.left + 12, l.RowRect(0), s);
		else if (!HasLayouts(st)) DrawFirstSteps(dc, l.rect, s);
		else {
			const RECT t{ l.rect.left + 12, l.rect.top + 12, l.rect.right - 12, l.rect.bottom };
			const std::vector<std::string> lines = UiWrapText(dc, "レイアウトのタブで ● を押して出してから、下の「＋ 今の表示を残す」で名前を付けて残せます",
				(int)(t.right - t.left), 4);
			for (size_t k = 0; k < lines.size(); ++k)
				UiDrawTextColored(dc, lines[k].c_str(), (int)t.left, (int)t.top + (int)k * st->lineH, s.dim);
		}
	}
	DrawListFrame(dc, l, s);
	DrawReorder(dc, l, st->mgrReorder, st->mgrCursorY, s, [&](const RECT& g, int row) {
		if (row >= 0 && row < (int)st->mgrView.size()) DrawManagerRow(st, dc, g, st->mgrView[row], grip);
	});

	// 一覧の下：選んだ物への操作
	if (tab == 0) {
		const bool sel = SelectedPreset(st) != nullptr;
		if (sel) UiDrawTextFieldHint(dc, st->presetNameField, "名前", s);
		else {
			Fill(dc, st->presetNameField.rect, s.item, s.item.a * 0.4f);
			DimIn(dc, "名前", (int)st->presetNameField.rect.left + s.padX, st->presetNameField.rect, s);
		}
		DrawButtonEnabled(dc, st->btnPresetSave, "上書き", sel, s);
		DrawButtonArmable(st, dc, st->btnPresetDelete, "削除", sel);
		DrawAccentButton(dc, st->btnPresetAdd, "＋ 今の表示を残す", HasLayouts(st) && st->presets.empty(), s);
	}
	else {
		const Layout* L = ManagerSelected(st);
		DimIn(dc, "層", 14, st->layerDrop.rect, s);
		if (!L) DrawButtonEnabled(dc, UiButton{ st->layerDrop.rect }, "Default", false, s);
		DrawButtonEnabled(dc, st->btnEdit, "編集", L != nullptr, s);
		DrawButtonArmable(st, dc, st->btnDelLayout, "削除", L != nullptr);
		UiDrawButton(dc, st->btnImportLayout, "インポート", s);
		DrawButtonEnabled(dc, st->btnExport, "エクスポート", L != nullptr && !PositionOnly(*L), s);
	}

	// 詳細欄
	const RECT box{ 10, st->btnPresetAdd.rect.bottom + 8, W - 10, H - 10 };
	const RECT area = DrawDetailFrame(st, dc, box);
	if (tab == 1 && st->exportPicking) DrawExportPicker(st, dc, area);
	else if (!st->managerHint.empty()) UiDrawTextWrapped(dc, area, st->managerHint.c_str(), s.padX - 2);
	else DrawManagerSelection(st, dc, area);

	// プルダウンは開くと他に重なるので最後に描く
	if (tab == 1 && ManagerSelected(st)) {
		UiDropdown d = st->layerDrop;
		d.selected = ManagerSelected(st)->layerMode;
		UiDrawDropdown(dc, d, kLayerModeShort, s);
	}
}

// --- 描画：作る・貼る ------------------------------------------------------

// 画像つきの1行。grip なら左に ≡
static void DrawImageRow(StickerState* st, const DrawContext* dc, const RECT& row, const Sticker& k, const char* label, bool grip) {
	const UiStyle& s = st->style;
	int left = (int)row.left;
	if (grip) { DrawGrip(dc, row, s); left += kGripW; }
	const int pad = 3;
	const int size = (int)(row.bottom - row.top) - pad * 2;
	const RECT box{ left + pad, row.top + pad, left + pad + size, row.top + pad + size };
	if (k.tex > 0 && dc->DrawImage && k.srcW > 0 && k.srcH > 0) {
		const RECT f = UiFitRect(box, k.srcW, k.srcH);
		dc->DrawImage(dc->impl, Placement{ Anchor::TopLeft, (int)f.left, (int)f.top,
			(int)(f.right - f.left), (int)(f.bottom - f.top) }, k.tex, 0);
	}
	else Fill(dc, box, s.item, s.item.a * 0.6f);
	UiDrawTextClipped(dc, RECT{ box.right, row.top, row.right, row.bottom }, label, s.padX - 2);
}

static void DrawCreateTab(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	const int W = kEditorW;
	const bool picked = !st->pickedPath.empty() && st->pickedW > 0;
	BuildLibView(st);       // 作った・消した直後でも、今の中身で描く

	UiDrawButton(dc, st->btnPick, "画像を選ぶ", s);
	{
		const RECT r{ st->btnPick.rect.right + 10, st->btnPick.rect.top, W - 10, st->btnPick.rect.bottom };
		if (picked) {
			const size_t sl = st->pickedPath.find_last_of("\\/");
			const std::string file = sl == std::string::npos ? st->pickedPath : st->pickedPath.substr(sl + 1);
			UiDrawTextClipped(dc, r, file.c_str(), 0);
		}
		else DimIn(dc, "PNG・JPG・GIF・BMP", (int)r.left, r, s);
	}

	// 「W × H px」の直後に「× [倍率]」、続けて仕上がりの大きさ。欄は文字の幅に合わせて詰める
	char size[64], result[64];
	if (picked) sprintf_s(size, "%d × %d px", st->pickedW, st->pickedH);
	else        sprintf_s(size, "- × - px");
	const RECT row{ 10, kSizeRowY, W - 10, kSizeRowY + 26 };
	if (picked) LabelIn(dc, size, 12, row);
	else DimIn(dc, size, 12, row, s);
	const int mulX = 12 + TextW(dc, size) + 12;
	DimIn(dc, "×", mulX, row, s);
	const int fx = mulX + TextW(dc, "×") + 8;
	st->scaleField.rect.left = fx;               // 次のフレームの当たり判定もこの位置で
	st->scaleField.rect.right = fx + 60;
	UiDrawTextField(dc, st->scaleField, s);
	float v = 1.0f;
	if (picked && ParseScale(st->scaleField.text, v)) {
		sprintf_s(result, "＝ %d × %d px", (int)(st->pickedW * v), (int)(st->pickedH * v));
		LabelIn(dc, result, fx + 60 + 10, row);
	}

	UiDrawTextFieldHint(dc, st->nameField, "名前（空なら画像の名前）", s);
	// 機能：きっかけ（クリックした時）→ すること。きっかけは行を足して広げる
	{
		const RECT box{ 10, 190, W - 10, 290 };
		Fill(dc, box, s.item, 0.25f);
		UiDrawFrame(dc, box, Faded(s.dim, 0.35f));
		const RECT head{ box.left, box.top + 2, box.right, box.top + 28 };
		LabelIn(dc, "機能", 18, head);
		DimIn(dc, "押した時などに、ステッカーがすること", 18 + TextW(dc, "機能") + 12, head, s);
		DimIn(dc, "クリックした時", 18, st->clickDrop.rect, s);
		if (st->clickDrop.selected == kClickOpen) {
			UiDrawTextFieldHint(dc, st->actionField, "URL・ファイル・アプリ", s);
			UiDrawButton(dc, st->btnBrowseAction, "参照", s);
		}
	}
	DrawAccentButton(dc, st->btnCreate, "作る", picked, s);
	Fill(dc, RECT{ 10, st->btnCreate.rect.bottom + 9, W - 10, st->btnCreate.rect.bottom + 10 }, s.dim, 0.3f);

	UiDrawTextFieldHint(dc, st->libSearch, "ステッカーを探す", s);
	UiDrawButton(dc, st->btnLibSort, st->libSort == 0 ? "並び：新しい順" : "並び：名前順", s);
	const UiList& l = st->libList;
	DrawListBack(dc, l, s);
	for (int r = 0; r < (int)st->libView.size(); ++r) {
		if (!l.RowVisible(r)) continue;
		const Sticker& k = st->stickers[st->libView[r]];
		DrawRowBack(dc, l, r, s);
		RECT rr = ListRow(l, r);
		if (!k.action.empty()) { DrawLinkMark(dc, (int)rr.right - 20, (rr.top + rr.bottom) / 2 - 6, s.accent); rr.right -= 26; }
		DrawImageRow(st, dc, rr, k, k.name.c_str(), false);
	}
	if (st->libView.empty()) {
		if (!st->libSearch.text.empty()) DimIn(dc, "見つかりません", (int)l.rect.left + 12, l.RowRect(0), s);
		else DimIn(dc, "まだありません。上で画像を選んで「作る」", (int)l.rect.left + 12, l.RowRect(0), s);
	}
	DrawListFrame(dc, l, s);
	UiDrawButton(dc, st->btnImportSticker, "インポート", s);
	UiDrawButton(dc, st->btnOpenFolder, "フォルダを開く", s);
	UiDrawButton(dc, st->btnRescan, "Reload", s);
	const bool sel = st->selSticker >= 0 && st->selSticker < (int)st->stickers.size() && !st->stickers[st->selSticker].removed;
	DrawButtonArmable(st, dc, st->btnDeleteSticker, "削除", sel);

	const RECT area = DrawDetailFrame(st, dc, RECT{ 10, st->btnRescan.rect.bottom + 8, W - 10, kEditorH - 10 });
	std::string text = st->editorHint;
	if (text.empty() && sel) {
		const Sticker& k = st->stickers[st->selSticker];
		char buf[96];
		sprintf_s(buf, "%d × %d px  × %s", k.srcW, k.srcH, FormatScale(k.scale).c_str());
		text = k.name + "  " + buf + (k.action.empty() ? std::string() : "\nクリックで開く：" + k.action);
	}
	UiDrawTextWrapped(dc, area, text.c_str(), s.padX - 2);

	// プルダウンは開くと他に重なるので最後に描く
	UiDrawDropdown(dc, st->clickDrop, kClickKindLabel, s);
}

static void DrawPlaceTab(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	const int W = kEditorW;
	const Layout* L = Editing(st);
	if (!L) return;
	const bool full = !PositionOnly(*L);

	UiDrawTextFieldHint(dc, st->layoutNameField, "レイアウトの名前", s);
	DrawCheck(dc, st->btnOthers, st->hideOthers, "ほかを隠す", s);
	const bool unsaved = L->dirty || L->draft;
	DrawAccentButton(dc, st->btnSave, unsaved ? "Save *" : "Save", unsaved, s);

	const RECT heads{ 10, 118, W - 10, 140 };
	DimIn(dc, "ステッカー", 12, heads, s);
	DimIn(dc, "貼った物（上が手前）", (int)st->itemList.rect.left + 2, heads, s);

	// ステッカー（検索で絞る）
	UiDrawTextFieldHint(dc, st->searchField, "探す", s);
	const std::vector<int> lib = FilteredStickers(st);
	DrawListBack(dc, st->placeLibList, s);
	for (int r = 0; r < (int)lib.size(); ++r) {
		if (!st->placeLibList.RowVisible(r)) continue;
		DrawRowBack(dc, st->placeLibList, r, s);
		const Sticker& k = st->stickers[lib[r]];
		DrawImageRow(st, dc, ListRow(st->placeLibList, r), k, k.name.c_str(), false);
	}
	if (lib.empty()) DimIn(dc, st->searchField.text.empty() ? "ステッカーがありません" : "見つかりません",
		(int)st->placeLibList.rect.left + 10, st->placeLibList.RowRect(0), s);
	DrawListFrame(dc, st->placeLibList, s);

	// 貼った物（上ほど手前）
	const UiList& il = st->itemList;
	const int n = (int)L->items.size();
	auto drawItemRow = [&](const RECT& rr, int row) {
		if (row < 0 || row >= n) return;
		const Item& it = L->items[RowToItem(*L, row)];
		const Sticker& k = st->stickers[it.sticker];
		RECT r2 = rr;
		if (EffectiveLayer(*L, it) == MS_LAYER_DESKTOP) r2.right -= DrawChip(dc, (int)rr.right - 4, rr, "Desktop", s.accent) + 6;
		DrawImageRow(st, dc, r2, k, k.name.c_str(), true);
	};
	DrawListBack(dc, il, s);
	for (int r = 0; r < n; ++r) {
		if (!il.RowVisible(r)) continue;
		if (st->itemReorder.dragging && r == st->itemReorder.from) { Fill(dc, ListRow(il, r), s.item, 0.6f); continue; }
		DrawRowBack(dc, il, r, s);
		drawItemRow(ListRow(il, r), r);
	}
	if (n == 0) DimIn(dc, "まだ何も貼っていません", (int)il.rect.left + 10, il.RowRect(0), s);
	DrawListFrame(dc, il, s);
	const RECT& lr = st->placeLibList.rect;
	if (st->itemReorder.dragging && UiHit(lr, st->itemCursorX, st->itemCursorY)) {
		// 掴んだまま左の一覧の上：離すと外す（赤い枠と帯）。掴んだ行はカーソルに付ける
		Fill(dc, lr, s.danger, 0.10f);
		UiDrawFrame(dc, lr, s.danger);
		UiDrawFrame(dc, RECT{ lr.left + 1, lr.top + 1, lr.right - 1, lr.bottom - 1 }, s.danger);
		const RECT strip{ lr.left + 2, lr.bottom - st->lineH - 8, lr.right - 2, lr.bottom - 2 };
		Fill(dc, strip, s.panel, 0.95f);
		UiDrawTextColored(dc, "離すと外す", (int)strip.left + ((int)(strip.right - strip.left) - TextW(dc, "離すと外す")) / 2,
			UiTextTop(dc, strip), s.danger);
		DrawGhost(dc, st->itemCursorX, st->itemCursorY, 230, il.rowHeight, s.danger, s,
			[&](const RECT& g) { drawItemRow(g, st->itemReorder.from); });
	}
	else DrawReorder(dc, il, st->itemReorder, st->itemCursorY, s, drawItemRow);

	// 左の一覧から掴んでいる時：右の一覧の上なら入る位置に線。掴んだ物はカーソルに付ける
	if (st->libDragging && st->libDragSticker >= 0 && st->libDragSticker < (int)st->stickers.size()) {
		if (UiHit(il.rect, st->itemCursorX, st->itemCursorY)) {
			UiDrawFrame(dc, RECT{ il.rect.left + 1, il.rect.top + 1, il.rect.right - 1, il.rect.bottom - 1 }, s.accent);
			UiDrawFrame(dc, il.rect, s.accent);
			int y = (int)il.rect.top + (DropRow(st, st->itemCursorY) - il.scroll) * il.rowHeight;
			if (y > (int)il.rect.bottom - 3) y = (int)il.rect.bottom - 3;
			Fill(dc, RECT{ il.rect.left + 2, y - 1, il.rect.right - 12, y + 2 }, s.accent, 1.0f);
		}
		const Sticker& k = st->stickers[st->libDragSticker];
		DrawGhost(dc, st->itemCursorX, st->itemCursorY, 230, st->placeLibList.rowHeight, s.accent, s,
			[&](const RECT& g) { DrawImageRow(st, dc, g, k, k.name.c_str(), false); });
	}

	const Item* it = Selected(st);
	DrawAccentButton(dc, st->btnAdd, "貼る ▶", st->placeLibList.selected >= 0, s);
	DrawButtonEnabled(dc, st->btnRemoveItem, "外す", it != nullptr, s);
	DrawButtonEnabled(dc, st->btnFront, "▲ 手前", it != nullptr, s);
	DrawButtonEnabled(dc, st->btnBack, "▼ 奥", it != nullptr, s);

	// 選んだ1枚の設定（枠で囲む）
	const RECT group{ 10, 356, W - 10, 490 };
	Fill(dc, group, s.item, 0.25f);
	UiDrawFrame(dc, group, Faded(s.dim, 0.35f));
	if (!it) {
		DimIn(dc, "貼った物か、画面の物を選ぶと、ここで調整できます", (int)group.left + 12, RECT{ group.left, group.top, group.right, group.top + 40 }, s);
	}
	else {
		const Sticker& k = st->stickers[it->sticker];
		UiDrawTextClipped(dc, RECT{ group.left, group.top + 2, group.right, group.top + 28 }, k.name.c_str(), s.padX);
		DimIn(dc, "基準", 18, st->anchorDrop.rect, s);
		DimIn(dc, "X", (int)st->xField.rect.left - 16, st->xField.rect, s);
		DimIn(dc, "Y", (int)st->yField.rect.left - 16, st->yField.rect, s);
		UiDrawTextField(dc, st->xField, s);
		UiDrawTextField(dc, st->yField, s);
		DrawCheck(dc, st->btnAutoAnchor, st->autoAnchor, "自動", s);

		DimIn(dc, "倍率", 18, st->itemScaleField.rect, s);
		if (full) UiDrawTextField(dc, st->itemScaleField, s);
		else DrawButtonEnabled(dc, UiButton{ st->itemScaleField.rect }, FormatScale(it->scale).c_str(), false, s);
		DimIn(dc, "触り方", (int)st->btnInteract[0].rect.left - 58, st->btnInteract[0].rect, s);
		for (int i = 0; i < 3; ++i)
			DrawSelectable(dc, st->btnInteract[i], it->interact == kInteractOrder[i], kInteractLabel[kInteractOrder[i]], s, full);

		DimIn(dc, "層", 18, st->btnLayer[0].rect, s);
		const bool layerFree = full && L->layerMode == kLayerDefault;
		const int layer = EffectiveLayer(*L, *it);
		DrawSelectable(dc, st->btnLayer[0], layer == MS_LAYER_OVERLAY, "Overlay", s, layerFree);
		DrawSelectable(dc, st->btnLayer[1], layer == MS_LAYER_DESKTOP, "Desktop", s, layerFree);
		if (full && L->layerMode != kLayerDefault)
			DimIn(dc, "管理画面でレイアウトごと指定中", (int)st->btnLayer[1].rect.right + 10, st->btnLayer[1].rect, s);
	}

	std::string hint = st->editorHint;
	if (hint.empty() && PositionOnly(*L)) hint = "「使うだけ」で受け取ったレイアウトです。同梱のステッカーの貼り外しと、位置・重なり順だけ変えられます";
	const RECT area = DrawDetailFrame(st, dc, RECT{ 10, group.bottom + 8, W - 10, kEditorH - 10 });
	UiDrawTextWrapped(dc, area, hint.c_str(), s.padX - 2);

	// プルダウンは開くと他に重なるので最後に描く
	if (it) UiDrawDropdown(dc, st->anchorDrop, kAnchorLabel, s);
}

static void DrawEditor(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	st->lineH = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;
	const int W = dc->width, H = dc->height;
	if (st->canvasDragging) {   // 貼った物を動かしている間は薄く（下が見えるように）
		Fill(dc, RECT{ 0, 0, W, H }, s.panel, 0.2f);
		UiDrawTextColored(dc, "ステッカーを作る・貼る", 12, UiTextTop(dc, RECT{ 0, 8, W, 36 }), Faded(s.dim, 0.6f));
		return;
	}
	Fill(dc, RECT{ 0, 0, W, H }, s.panel, s.panel.a);
	DrawTitleRow(dc, W, "ステッカーを作る・貼る", s);
	UiDrawButton(dc, st->btnFold, st->folded ? "□" : "－", s);
	DrawButtonArmable(st, dc, st->btnCloseEditor, "×");

	if (st->folded) {   // 畳んでいる時は、選んでいる物の名前と位置を1行で
		const RECT line{ 10, kTitleBottom + 2, W - 10, H - 2 };
		const Layout* L = Editing(st);
		const Item* it = Selected(st);
		std::string text;
		if (st->tab == 1 && it) {
			char buf[64];
			sprintf_s(buf, "   %s  X %d  Y %d", kAnchorLabel[AnchorIndex(it->pl.anchor)], it->pl.offX, it->pl.offY);
			text = st->stickers[it->sticker].name + buf;
		}
		else if (L) text = "編集中：" + LayoutName(*L);
		if (!text.empty()) UiDrawTextColored(dc, UiEllipsize(dc, text.c_str(), (int)(line.right - line.left) - 8).c_str(),
			(int)line.left + 2, UiTextTop(dc, line), s.dim);
		return;
	}
	DrawSelectable(dc, st->btnTabCreate, st->tab == 0, "作る", s);
	DrawSelectable(dc, st->btnTabPlace, st->tab == 1, "貼る", s);
	if (st->tab == 0) DrawCreateTab(st, dc);
	else DrawPlaceTab(st, dc);
}

// 貼った1枚を描く。編集中に選んでいる物は目立つ色の枠で囲む（どれを触っているか分かるように）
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
		const UiColor& c = st->style.accent;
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

// クリック無視の物は、描かれていてもクリックを拾わない（編集中は置けるように拾う）。
// 貼った物を動かしている間は、パネルもクリックを拾わない（パネルの下へ置けるように）
static int Sticker_OnHitTest(void* self, int surfaceId, const HitTestContext*) {
	StickerState* st = (StickerState*)self;
	if (surfaceId == kManager) return (st->managerVisible && !st->canvasDragging) ? 1 : 0;
	if (surfaceId == kEditor)  return (st->editorVisible && !st->canvasDragging) ? 1 : 0;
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
