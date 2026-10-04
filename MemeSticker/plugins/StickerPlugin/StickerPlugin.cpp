// ============================================================
//  StickerPlugin（ステッカー）— デスクトップを着飾る
//
//  ・「作る」と「貼る」の2段。作ったステッカーは画像ごと自分のフォルダに
//    入るので、元画像を消しても動くしフォルダごと配れる
//    （プラグインを抜き差しする形を、ステッカーでもう一度やる）。
//  ・画像は元の解像度のまま写す。大きさは倍率で持つので、作り直しても劣化しない。
//      表示サイズ ＝ 元解像度 × sticker.json の倍率 × 配置側の倍率
//  ・触れる／触れないはステッカーごとに決める。描画と判定を分けている
//    基盤の性質を、ユーザーが選べる機能として出したもの。
//
//  このDLLはフォルダ走査と日本語パスのため Windows API に依存する。
//  基盤の窓口だけでもプラグインは書けるので（SkeletonPlugin がその証明）、
//  必要なDLLが必要なだけOSを使うのは構わない、という切り分け。
// ============================================================
#include "Plugin.h"
#include "InputState.h"
#include "UiWidgets.h"
#include "AnimationPlayer.h"
#include "Json.h"
#include "JsonWriter.h"
#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>

namespace {
	const int kPanel = 0;          // パネルのサーフェス番号（貼る物は 1 以降）
	const int kPanelW = 360;
	const int kPanelH = 510;

	// コマ情報の受け取り上限。これを超えるコマ数の画像は先頭ぶんだけ再生する。
	const int kMaxFrames = 256;
	// 遅延が入っていないコマに使う既定値（0のままだと進まないため）。
	const int kFallbackDelayMs = 100;

	// 触り方。ステッカーごとに持つ。
	enum Interact { kNoTouch = 0, kClickOnly = 1, kDraggable = 2 };
	const char* kInteractLabel[] = { "触れない", "触れる", "動かせる" };

	// 倍率の範囲。極端な値で画面を埋めたり消えたりしないように。
	const float kScaleMin = 0.01f;
	const float kScaleMax = 10.0f;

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
	void MakeDir(const std::string& path) {
		CreateDirectoryW(ToWide(path).c_str(), nullptr);
	}

	// フォルダごと消す。中身を消してからでないとフォルダは消せない。
	// 入れ子は作らない前提なので、1階層だけ見る。
	void RemoveDirDeep(const std::string& dir) {
		WIN32_FIND_DATAW fd{};
		HANDLE h = FindFirstFileW(ToWide(dir + "\\*").c_str(), &fd);
		if (h != INVALID_HANDLE_VALUE) {
			do {
				if (fd.cFileName[0] == L'.') continue;
				const std::wstring full = ToWide(dir + "\\") + fd.cFileName;
				if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveDirectoryW(full.c_str());
				else                                                DeleteFileW(full.c_str());
			} while (FindNextFileW(h, &fd));
			FindClose(h);
		}
		RemoveDirectoryW(ToWide(dir).c_str());
	}

	float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
}

// 作られたステッカー（素材）。貼る前の「型」。
struct Sticker {
	std::string name;        // ユニークID。フォルダ名と一致させる
	std::string image;       // フォルダ内のファイル名
	float scale = 1.0f;      // 元解像度に対する既定の倍率
	int   interact = kDraggable;
	int   tex = 0;           // 読み込み済みテクスチャ
	int   srcW = 0, srcH = 0;// 元の解像度

	// コマ情報。1なら静止画。delays は各コマの表示時間(ms)。
	// GIFはコマごとに長さが違うので、均等割りにせず実際の値をそのまま使う。
	int   frameCount = 1;
	std::vector<int> delays;
};

// 貼られたもの（実体）。同じステッカーを何枚でも貼れる。
struct Placed {
	int   stickerIndex = -1;
	int   localId = 0;       // このDLLの中でのサーフェス番号
	int   hostId = 0;
	float scale = 1.0f;      // 配置ごとの倍率（素材の倍率にさらに掛ける）

	// 再生位置は貼ったものが各自持つ。同じステッカーを2枚貼れば別々に進む。
	double elapsedMs = 0.0;
};

struct StickerState {
	const HostApi* host = nullptr;
	InputState input;
	UiStyle style;

	std::string dir;                 // このプラグインのフォルダ（末尾に \ なし）
	int  panelHostId = 0;
	int  nextLocalId = 1;            // 0 はパネル
	bool panelVisible = true;

	std::vector<Sticker> stickers;
	std::vector<Placed>  placed;

	// 作成中の入力
	std::string pickedPath;
	int   pickedTex = 0;             // 下見用に読んだテクスチャ
	int   pickedW = 0, pickedH = 0;  // 元の解像度
	UiTextField nameField;
	UiTextField scaleField;          // 倍率（半角の数値。決定で反映して欄を空ける）
	UiTextField layoutField;         // 配置の保存名
	UiTextInput textInput;           // 上の欄とホストの文字入力をつなぐ

	// UI
	UiButton btnPick, btnCreate, btnPlace, btnInteract;
	UiButton btnSave, btnLoad, btnRemove, btnDelete, btnRescan;
	UiList   list;

	std::string message;
};

// --- パス -------------------------------------------------------------

static std::string StickersRoot(StickerState* st) { return st->dir + "\\stickers"; }
static std::string LayoutsRoot(StickerState* st) { return st->dir + "\\layouts"; }
static std::string StickerDir(StickerState* st, const std::string& name) {
	return StickersRoot(st) + "\\" + name;
}

// --- 読み込み ---------------------------------------------------------

static bool LoadSticker(StickerState* st, const std::string& name) {
	std::string text;
	if (!ReadTextFile(StickerDir(st, name) + "\\sticker.json", text)) return false;

	Json j;
	if (!j.Parse(text)) return false;

	Sticker s;
	s.name = j.GetString("name", name);
	s.image = j.GetString("images.0", "");
	s.scale = Clamp(j.GetFloat("scale", 1.0f), kScaleMin, kScaleMax);
	s.interact = j.GetInt("interact", kDraggable);
	if (s.image.empty()) return false;

	s.srcW = j.GetInt("srcW", 0);
	s.srcH = j.GetInt("srcH", 0);
	s.tex = 0;        // 実際に貼るまで読まない（起動時に全部読むと固まる）

	st->stickers.push_back(s);
	return true;
}

// stickers/ の下のフォルダを全部見る。sticker.json があるものだけを
// ステッカーとして扱う（plugin.json の有無でプラグインを見分けるのと同じ規則）。
// 配布されたフォルダを放り込めばそのまま使える。
static void LoadAllStickers(StickerState* st) {
	st->stickers.clear();

	WIN32_FIND_DATAW fd{};
	HANDLE h = FindFirstFileW(ToWide(StickersRoot(st) + "\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) { st->list.count = 0; return; }

	do {
		if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
		if (fd.cFileName[0] == L'.') continue;          // . と .. を飛ばす
		LoadSticker(st, ToUtf8(fd.cFileName));          // sticker.json が無ければ失敗して飛ぶ
	} while (FindNextFileW(h, &fd));

	FindClose(h);
	st->list.count = (int)st->stickers.size();
}

// --- 作る -------------------------------------------------------------

static void PickImage(StickerState* st) {
	char path[1024] = {};
	if (!st->host->OpenFileDialog) return;
	if (!st->host->OpenFileDialog(st->host->host,
		"画像|*.png;*.jpg;*.jpeg;*.gif;*.bmp", path, sizeof(path))) return;

	st->pickedPath = path;

	// 名前は選んだ画像で上書きする（前のが残っていると取り違える）
	st->nameField.text = BaseName(st->pickedPath);
	st->nameField.caret = st->nameField.text.size();

	// 倍率の基準にする元の解像度だけを調べる。ここで本読み込みすると、
	// コマ数の多い画像ぶんの展開と転送が丸ごと走る。しかもこの下見は
	// 作成後に使われない（写した先を改めて読むため）。
	st->pickedTex = 0; st->pickedW = st->pickedH = 0;
	if (st->host->GetImageFileInfo)
		st->host->GetImageFileInfo(st->host->host, st->pickedPath.c_str(),
			&st->pickedW, &st->pickedH);

	st->message = st->pickedW > 0 ? "読み込みました" : "画像を読めませんでした";
}

static void CreateSticker(StickerState* st, float scale) {
	if (st->pickedPath.empty()) { st->message = "画像が選ばれていません"; return; }

	std::string name = st->nameField.text;
	if (name.empty()) name = BaseName(st->pickedPath);
	if (name.empty()) { st->message = "名前がありません"; return; }

	for (const Sticker& s : st->stickers)
		if (s.name == name) { st->message = "同じ名前があります"; return; }

	MakeDir(StickersRoot(st));
	MakeDir(StickerDir(st, name));

	// 画像は元の解像度のまま写す。縮めて保存すると作り直すたびに劣化するため。
	const std::string file = name + ExtOf(st->pickedPath);
	if (!CopyFileBytes(st->pickedPath, StickerDir(st, name) + "\\" + file)) {
		st->message = "画像を写せませんでした";
		return;
	}

	Sticker s;
	s.name = name;
	s.image = file;
	s.scale = Clamp(scale, kScaleMin, kScaleMax);
	s.interact = kDraggable;

	JsonWriter w;
	w.BeginObject();
	w.Str("name", s.name);
	w.BeginArray("images");
	w.Str(nullptr, s.image);        // 差分や重ね絵が増えてもここに足すだけ
	w.EndArray();
	w.Num("scale", s.scale);
	w.Int("srcW", st->pickedW);     // 起動時に画像を開かずに大きさが分かるように
	w.Int("srcH", st->pickedH);
	w.Int("interact", s.interact);
	w.EndObject();
	WriteTextFile(StickerDir(st, name) + "\\sticker.json", w.Result());

	// 画像はここでは読まない。一覧に出すのに要るのは名前と大きさだけ。
	s.srcW = st->pickedW;
	s.srcH = st->pickedH;
	s.tex = 0;

	st->stickers.push_back(s);
	st->list.count = (int)st->stickers.size();
	st->list.selected = (int)st->stickers.size() - 1;

	st->pickedPath.clear();
	st->pickedTex = 0;
	st->pickedW = st->pickedH = 0;
	st->nameField.text.clear();
	st->message = "作りました：" + name;
}

// --- 貼る -------------------------------------------------------------

static void PlaceSticker(StickerState* st, int index, int x, int y, float scale) {
	if (index < 0 || index >= (int)st->stickers.size()) return;
	Sticker& s = st->stickers[index];

	// 画像は貼る時に初めて読む。二重ロードはホストが防ぐので、
	// 同じステッカーを何枚貼っても転送は1回で済む。
	if (s.tex == 0 && st->host->LoadImage) {
		const std::string rel = "stickers\\" + s.name + "\\" + s.image;
		s.tex = st->host->LoadImage(st->host->host, rel.c_str());
		if (s.tex > 0 && (s.srcW <= 0 || s.srcH <= 0) && st->host->GetImageSize)
			st->host->GetImageSize(st->host->host, s.tex, &s.srcW, &s.srcH);

		// コマ情報を控える。静止画なら frameCount=1 で以降は何もしない。
		if (s.tex > 0 && st->host->GetImageFrames) {
			int n = 1;
			int buf[kMaxFrames] = {};
			if (st->host->GetImageFrames(st->host->host, s.tex, &n, buf, kMaxFrames)) {
				s.frameCount = n;
				s.delays.clear();
				const int take = (n < kMaxFrames) ? n : kMaxFrames;
				for (int i = 0; i < take; ++i)
					s.delays.push_back(buf[i] > 0 ? buf[i] : kFallbackDelayMs);
			}
		}
	}

	// 表示サイズ ＝ 元解像度 × 素材の倍率 × 配置の倍率
	const float k = s.scale * scale;
	int w = (int)(s.srcW * k);
	int h = (int)(s.srcH * k);
	if (w < 1) w = 1;
	if (h < 1) h = 1;

	Placed p;
	p.stickerIndex = index;
	p.localId = st->nextLocalId++;
	p.scale = scale;
	p.hostId = st->host->CreateSurface(st->host->host, p.localId,
		Placement{ Anchor::TopLeft, x, y, w, h });

	// 触り方はステッカーの申告どおり。掴めないものは基盤にも動かさせない。
	if (st->host->SetDraggable)
		st->host->SetDraggable(st->host->host, p.hostId, s.interact == kDraggable ? 1 : 0);

	st->placed.push_back(p);
}

static void ClearPlaced(StickerState* st) {
	for (const Placed& p : st->placed)
		if (st->host->DestroySurface) st->host->DestroySurface(st->host->host, p.hostId);
	st->placed.clear();
}

// 配置は layouts/<名前>.json に置く。名前を付けて何枚でも持てるようにして、
// プリセットの切り替えや同時保存へ広げられる箱にしておく。
static void SaveLayout(StickerState* st, const std::string& name) {
	if (name.empty()) { st->message = "配置の名前を入れてください"; return; }

	MakeDir(LayoutsRoot(st));

	JsonWriter w;
	w.BeginObject();
	w.Str("name", name);
	w.BeginArray("placed");
	for (const Placed& p : st->placed) {
		if (p.stickerIndex < 0) continue;
		Placement pl{};
		if (st->host->GetSurfaceRect)
			st->host->GetSurfaceRect(st->host->host, p.hostId, &pl);

		w.BeginObject();
		w.Str("sticker", st->stickers[p.stickerIndex].name);
		w.Int("x", pl.offX);
		w.Int("y", pl.offY);
		w.Num("scale", p.scale);
		w.EndObject();
	}
	w.EndArray();
	w.EndObject();

	if (WriteTextFile(LayoutsRoot(st) + "\\" + name + ".json", w.Result()))
		st->message = "配置を保存しました：" + name;
	else
		st->message = "配置を保存できませんでした";
}

static void LoadLayout(StickerState* st, const std::string& name) {
	if (name.empty()) { st->message = "配置の名前を入れてください"; return; }

	std::string text;
	if (!ReadTextFile(LayoutsRoot(st) + "\\" + name + ".json", text)) {
		st->message = "その配置はありません：" + name;
		return;
	}

	Json j;
	if (!j.Parse(text)) { st->message = "配置を読めませんでした"; return; }

	ClearPlaced(st);

	// 並べ直しは「全部消して順に作る」。生成順＝描画順なので、
	// 読み込んだ順序がそのまま重なり順になる。
	const int n = j.ArrayCount("placed");
	for (int i = 0; i < n; ++i) {
		char key[64];
		sprintf_s(key, "placed.%d.", i);
		const std::string base = key;

		const std::string sname = j.GetString(base + "sticker", "");
		int idx = -1;
		for (size_t k = 0; k < st->stickers.size(); ++k)
			if (st->stickers[k].name == sname) { idx = (int)k; break; }
		if (idx < 0) continue;      // 消えたステッカーは飛ばす

		PlaceSticker(st, idx, j.GetInt(base + "x", 0), j.GetInt(base + "y", 0),
			Clamp(j.GetFloat(base + "scale", 1.0f), kScaleMin, kScaleMax));
	}
	st->message = "配置を読み込みました：" + name;
}

// 選んでいるステッカーをフォルダごと消す。貼ってあるものも先に外す
// （消えた素材を指したまま描かせない）。
static void DeleteSticker(StickerState* st) {
	const int i = st->list.selected;
	if (i < 0 || i >= (int)st->stickers.size()) { st->message = "選んでください"; return; }

	const std::string name = st->stickers[i].name;

	for (size_t k = 0; k < st->placed.size(); ) {
		if (st->placed[k].stickerIndex != i) { ++k; continue; }
		if (st->host->DestroySurface)
			st->host->DestroySurface(st->host->host, st->placed[k].hostId);
		st->placed.erase(st->placed.begin() + k);
	}

	RemoveDirDeep(StickerDir(st, name));

	// 消したぶんで添字がずれるので、一覧は取り直す（貼ってあるものも一度外す）
	ClearPlaced(st);
	LoadAllStickers(st);
	st->list.selected = -1;
	st->list.ScrollBy(0);
	st->message = "消しました：" + name;
}

// フォルダを直接触られた時の取り込み直し。常に見張るのは常駐の方針に合わないので、
// 押された時だけ走る（ランチャーの再読み込みと同じ考え方）。
static void RescanStickers(StickerState* st) {
	ClearPlaced(st);        // 添字が変わるため、貼ってあるものは一度外す
	LoadAllStickers(st);
	st->list.selected = -1;
	st->list.ScrollBy(0);
	st->message = "取り込み直しました";
}

// --- コールバック -----------------------------------------------------

static void Sticker_OnInit(void* self, const HostApi* host) {
	StickerState* st = (StickerState*)self;
	st->host = host;
	st->placed.clear();
	st->nextLocalId = 1;
	st->panelVisible = false;      // 設定画面はホットキーで出す（出しっぱなしは邪魔）

	char buf[1024] = {};
	if (host->GetPluginDir && host->GetPluginDir(host->host, buf, sizeof(buf)))
		st->dir = buf;

	st->panelHostId = host->CreateSurface(host->host, kPanel,
		Placement{ Anchor::TopLeft, 60, 60, kPanelW, kPanelH });

	// UIの配置。矩形は1箇所で決めて、描画と判定が同じ値を見るようにする。
	int y = 34;
	st->btnPick.rect = RECT{ 10, y, kPanelW - 10, y + 28 };          y += 34;
	// 元の解像度（左）と倍率の入力（右）
	st->scaleField.rect = RECT{ 190, y, kPanelW - 10, y + 26 };      y += 32;
	st->nameField.rect = RECT{ 10, y, kPanelW - 10, y + 28 };        y += 34;
	st->btnCreate.rect = RECT{ 10, y, kPanelW - 10, y + 28 };        y += 40;

	st->list.rect = RECT{ 10, y, kPanelW - 10, y + 150 };
	st->list.rowHeight = 28;
	y += 158;

	st->btnPlace.rect = RECT{ 10, y, 170, y + 28 };
	st->btnInteract.rect = RECT{ 180, y, kPanelW - 10, y + 28 };     y += 34;
	st->layoutField.rect = RECT{ 10, y, kPanelW - 10, y + 26 };      y += 32;
	st->btnSave.rect = RECT{ 10, y, 120, y + 28 };
	st->btnLoad.rect = RECT{ 125, y, 235, y + 28 };
	st->btnRemove.rect = RECT{ 240, y, kPanelW - 10, y + 28 };   y += 34;
	st->btnDelete.rect = RECT{ 10, y, 170, y + 28 };
	st->btnRescan.rect = RECT{ 180, y, kPanelW - 10, y + 28 };

	st->scaleField.text = "1.0";     // 直感的に分かるよう既定を入れておく
	st->scaleField.maxChars = 8;
	st->scaleField.allowIme = false;              // 半角の数値だけ。全角が入らないように
	st->scaleField.accept = UiAcceptNumber;
	st->nameField.maxChars = 32;
	st->nameField.accept = UiAcceptFileName;      // フォルダ名になるので使えない文字を弾く
	st->layoutField.maxChars = 32;
	st->layoutField.accept = UiAcceptFileName;    // ファイル名になる

	LoadAllStickers(st);
}

static void Sticker_OnShutdown(void* self) {
	StickerState* st = (StickerState*)self;
	st->placed.clear();      // サーフェスは基盤が片付ける
	st->stickers.clear();
}

// ホットキーで設定画面を出し入れする。停止中に押された時は基盤が起動し、
// hotkey.json の deliverOnStart によってこの通知もそのまま届く。
static void Sticker_OnHotkey(void* self, const char* id) {
	StickerState* st = (StickerState*)self;
	if (!id) return;
	st->panelVisible = !st->panelVisible;
	if (st->panelVisible && st->host->BringToFront)
		st->host->BringToFront(st->host->host, st->panelHostId);
}

// 文字はホストの文字入力から OnUpdate で受け取る（UiTextInput）。
// ここはマウスボタン等の状態を InputState に流すだけ。
static void Sticker_OnKey(void* self, int vk, int down) {
	StickerState* st = (StickerState*)self;
	st->input.OnKey(vk, down != 0);
}

// 倍率を確定した時点で反映する。範囲に収めて書き直し、読めなければ既定に戻す。
// 欄が受け付けるのは数字と小数点だけなので、読めないのは "1..2" のような並びの時。
static void ApplyScaleField(StickerState* st) {
	char* end = nullptr;
	const float v = strtof(st->scaleField.text.c_str(), &end);
	if (end && *end == '\0' && v > 0.0f) {
		char buf[16];
		sprintf_s(buf, "%.4g", (double)Clamp(v, kScaleMin, kScaleMax));
		st->scaleField.text = buf;
		st->message = "倍率 " + st->scaleField.text;
	}
	else {
		st->scaleField.text = "1.0";
		st->message = "倍率が読めません";
	}
	st->scaleField.caret = st->scaleField.text.size();
}

static float CurrentScale(StickerState* st) {
	char* end = nullptr;
	const float v = strtof(st->scaleField.text.c_str(), &end);
	if (!end || *end != '\0' || v <= 0.0f) return 1.0f;
	return Clamp(v, kScaleMin, kScaleMax);
}

static void Sticker_OnUpdate(void* self, double deltaMs) {
	StickerState* st = (StickerState*)self;

	// 貼ってあるものの再生位置を進める。コマ番号の計算は描く時に行う。
	// このDLLはダーティ制御に参加している（plugin.json の updatePolicy = onEvent）ので、
	// 触られない限り起こされない。GIFは次にコマが変わる時刻に起こしてもらう
	// （静止画しか貼っていなければ申請せず、眠ったままになる）。
	int wakeMs = -1;
	for (Placed& p : st->placed) {
		if (p.stickerIndex < 0) continue;
		const Sticker& s = st->stickers[p.stickerIndex];
		if (s.frameCount <= 1) continue;

		p.elapsedMs += deltaMs;
		// ループなので1周分を引いて小さく保つ（浮動小数点で時間を積み続けると、
		// 数日の常駐で精度が落ちてコマ送りが崩れる）
		long long total = 0;
		for (int d : s.delays) total += (d > 0 ? d : 0);
		if (total > 0 && p.elapsedMs >= (double)total)
			p.elapsedMs -= (double)total * (double)(long long)(p.elapsedMs / (double)total);

		const int ms = MsUntilNextFrame(p.elapsedMs, s.delays, 1.0, true);
		if (ms >= 0 && (wakeMs < 0 || ms < wakeMs)) wakeMs = ms;
	}
	if (wakeMs >= 0 && st->host->RequestUpdateAfter)
		st->host->RequestUpdateAfter(st->host->host, wakeMs);
	if (!st->panelVisible) { st->input.Update(deltaMs); return; }

	int mx = 0, my = 0;
	const bool inside = st->host->GetCursorLocal
		&& st->host->GetCursorLocal(st->host->host, st->panelHostId, &mx, &my) != 0;

	// 手前に別のサーフェスがある間は操作を受けない（ランチャーと同じ規則）
	const bool mine = st->host->IsTopmostAt
		&& st->host->IsTopmostAt(st->host->host, st->panelHostId) != 0;

	const bool down = st->input.IsDown(VK_LBUTTON);
	const bool pressed = st->input.IsPressed(VK_LBUTTON);
	const bool released = st->input.IsReleased(VK_LBUTTON);

	if (inside && mine) {
		st->nameField.Update(mx, my, down, pressed, released);
		st->scaleField.Update(mx, my, down, pressed, released);
		st->layoutField.Update(mx, my, down, pressed, released);

		if (st->btnPick.Update(mx, my, down, pressed, released)) PickImage(st);
		if (st->btnCreate.Update(mx, my, down, pressed, released))
			CreateSticker(st, CurrentScale(st));

		st->list.Update(mx, my, pressed);

		// 一覧の上でホイールを回したらスクロール（奥へ回すと下へ進む）
		if (st->host->GetWheel && UiHit(st->list.rect, mx, my)) {
			const int notches = st->host->GetWheel(st->host->host);
			if (notches != 0) st->list.ScrollBy(-notches);
		}

		if (st->btnPlace.Update(mx, my, down, pressed, released))
			PlaceSticker(st, st->list.selected,
				kPanelW + 120, 120 + 24 * (int)st->placed.size(), 1.0f);

		// 触り方を切り替える。描画と判定を分けている基盤の性質を、
		// ユーザーが選べる形にしたもの。
		if (st->btnInteract.Update(mx, my, down, pressed, released)) {
			const int i = st->list.selected;
			if (i >= 0 && i < (int)st->stickers.size()) {
				Sticker& s = st->stickers[i];
				s.interact = (s.interact + 1) % 3;
				for (const Placed& p : st->placed) {
					if (p.stickerIndex != i) continue;
					if (st->host->SetDraggable)
						st->host->SetDraggable(st->host->host, p.hostId,
							s.interact == kDraggable ? 1 : 0);
				}
			}
		}

		if (st->btnSave.Update(mx, my, down, pressed, released))
			SaveLayout(st, st->layoutField.text);
		if (st->btnLoad.Update(mx, my, down, pressed, released))
			LoadLayout(st, st->layoutField.text);
		if (st->btnRemove.Update(mx, my, down, pressed, released)) {
			ClearPlaced(st);
			st->message = "貼ったものを全部外しました";
		}
		if (st->btnDelete.Update(mx, my, down, pressed, released)) DeleteSticker(st);
		if (st->btnRescan.Update(mx, my, down, pressed, released)) RescanStickers(st);
	}

	// 文字入力。カーソルがパネルの外にあっても打てるよう、上の判定の外で回す。
	UiTextField* fields[] = { &st->scaleField, &st->nameField, &st->layoutField };
	st->textInput.Pump(st->host, st->panelHostId, fields, 3, deltaMs);
	if (st->scaleField.TakeResult() == UiTextField::kCommitted) ApplyScaleField(st);
	st->nameField.TakeResult();     // 名前・保存名は確定しても何もしない（使う時に読む）
	st->layoutField.TakeResult();

	st->input.Update(deltaMs);
}

// --- 描画 -------------------------------------------------------------

static void DrawPanel(StickerState* st, const DrawContext* dc) {
	const UiStyle& s = st->style;
	dc->FillRect(dc->impl, RECT{ 0, 0, dc->width, dc->height },
		s.panel.r, s.panel.g, s.panel.b, s.panel.a);

	if (dc->DrawText) dc->DrawText(dc->impl, "ステッカー", 10, 8);

	UiDrawButton(dc, st->btnPick, "画像を選ぶ", s);

	// 元の解像度と倍率を並べて出す。掛けた結果が想像できるように。
	if (dc->DrawText) {
		char buf[64];
		if (st->pickedW > 0) sprintf_s(buf, "%d x %d  ×", st->pickedW, st->pickedH);
		else                 sprintf_s(buf, "画像 未選択  ×");
		dc->DrawText(dc->impl, buf, 12, (int)st->scaleField.rect.top + 4);
	}
	UiDrawTextField(dc, st->scaleField, s);

	UiDrawTextField(dc, st->nameField, s);
	UiDrawButton(dc, st->btnCreate, "作成", s);

	dc->FillRect(dc->impl, st->list.rect, s.item.r, s.item.g, s.item.b, s.item.a * 0.5f);
	for (int i = 0; i < (int)st->stickers.size(); ++i) {
		if (!st->list.RowVisible(i)) continue;
		UiDrawListRow(dc, st->list, i, st->stickers[i].name.c_str(), s);
	}

	UiDrawButton(dc, st->btnPlace, "貼る", s);
	{
		const int i = st->list.selected;
		const int mode = (i >= 0 && i < (int)st->stickers.size())
			? st->stickers[i].interact : kDraggable;
		UiDrawButton(dc, st->btnInteract, kInteractLabel[mode], s);
	}

	UiDrawTextField(dc, st->layoutField, s);
	UiDrawButton(dc, st->btnSave, "保存", s);
	UiDrawButton(dc, st->btnLoad, "読込", s);
	UiDrawButton(dc, st->btnRemove, "全部外す", s);
	UiDrawButton(dc, st->btnDelete, "選択を削除", s);
	UiDrawButton(dc, st->btnRescan, "取り込み直し", s);

	UiDrawScrollbar(dc, st->list.rect, 8,
		st->list.scroll, st->list.VisibleRows(), st->list.count, s);

	if (!st->message.empty() && dc->DrawText)
		dc->DrawText(dc->impl, st->message.c_str(), 10, kPanelH - 22);
}

static void Sticker_OnDraw(void* self, int surfaceId, const DrawContext* dc) {
	StickerState* st = (StickerState*)self;

	if (surfaceId == kPanel) {
		if (st->panelVisible) DrawPanel(st, dc);
		return;
	}

	for (const Placed& p : st->placed) {
		if (p.localId != surfaceId) continue;
		const Sticker& s = st->stickers[p.stickerIndex];
		if (s.tex > 0 && dc->DrawImage) {
			// 静止画は常に0コマ目。アニメは経過時間からコマを引く。
			const int frame = (s.frameCount > 1)
				? FrameAt(p.elapsedMs, s.delays, 1.0, true) : 0;
			dc->DrawImage(dc->impl,
				Placement{ Anchor::TopLeft, 0, 0, dc->width, dc->height }, s.tex, frame);
		}
		else {
			dc->FillRect(dc->impl, RECT{ 0, 0, dc->width, dc->height },
				0.7f, 0.5f, 0.3f, 0.8f);
		}
		return;
	}
}

// 触れないステッカーは、描かれていてもクリックを拾わない。
// 描画と判定を分けてあるから、同じ画像でも触れる／触れないを選べる。
static int Sticker_OnHitTest(void* self, int surfaceId, const HitTestContext* hc) {
	StickerState* st = (StickerState*)self;
	if (surfaceId == kPanel) return st->panelVisible ? 1 : 0;

	for (const Placed& p : st->placed) {
		if (p.localId != surfaceId) continue;
		return (st->stickers[p.stickerIndex].interact == kNoTouch) ? 0 : 1;
	}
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