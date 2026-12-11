// ============================================================
//  BootIntro — 起動演出
//
//  起動した時に1回だけ演出を流し、終わったら自分で止まる（常駐中の負担を残さない）。
//  「いつ流すか」と「何を流すか」を分けてある。
//    いつ … 手動起動（MemeStickerを自分で開いた時）／自動起動（PCの起動と一緒に開いた時）／
//           再起動（トレイからの再起動・更新や引き継ぎの後）
//    何を … 演出の中身（パッケージ）。data\boot\packages\<名前>\ に package.json と画像・音
//  どの時にどの演出を流すかは data\boot\boot.json の manual / auto / restart で決める。
//  user\data\BootIntro\boot.json があればそちらを使い、user\data\BootIntro\packages\<名前> の
//  パッケージは同梱の物より優先する（ユーザーが自分好みの演出に差し替えられる）。
//
//  演出の型（package.json の type）：
//    stickers … デスクトップにステッカーが貼られていき、びっしり埋まったらロゴが貼られ、
//               カメラが奥へ潜って抜けると元のデスクトップに戻る。貼っている間だけクリックを受ける
//    badge    … 画面の右下で猫と名前を見せ、タスクトレイの方へ入って終わる。クリックは素通し
//  stickers の敷き詰める画像は user\data\BootIntro\fill に置くと、そちらを使う。
//
//  起動演出の役割（QueryInterface の "startupIntro"）に名乗り出る。基盤は起動の後、
//  この演出が終わる（RequestStop）までランチャーを出すのを待つので、演出がランチャーの手前に出ない。
//
//  操作（stickers の間）：クリックか Esc で先へ進む（貼っている途中→ロゴ、ロゴ→潜る）。
//  画面を覆っている間も、操作を待たせるのは1回のクリックまで
//  ホットキー（初期は割り当て無し）：手動起動／自動起動／再起動の演出を流す。
//  見返したい人や撮影のため。どの時に何が流れるかを、起動し直さずに確かめられる
// ============================================================
#include "Plugin.h"
#include "InputState.h"
#include "Json.h"
#include "PluginData.h"
#include "BootLayout.h"
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#include <shellapi.h>   // SHAppBarMessage（タスクバーの位置）
#pragma comment(lib, "shell32.lib")

namespace {
	using namespace boot;

	const float kPi = 3.14159265f;
	float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
	float Ease(float q) { return q * q * (3 - 2 * q); }
	// ばねのように行き過ぎて戻る 0→1（a は経過秒）
	float Spring(float a, float w, float z) { return a <= 0 ? 0 : 1 - std::exp(-a * z) * std::cos(w * a); }

	// 画像1枚（番号と元の大きさ）
	struct Img {
		int tex = 0;
		int w = 1, h = 1;
		float cover = 0.42f;   // 覆える半径 ÷ 大きさ
		std::string stem;      // ファイル名(拡張子なし)。似た見た目の物を見分けるのに使う
	};

	// 鳴らす音（data\boot\se の wav）
	struct Sounds {
		int press[4][3] = {};   // 貼る音：高さ4段（0が低い）×左・中・右
		int pressBig = 0;       // 最初の数枚と文字のロゴ
		int pressSoft = 0;      // 1枚目の押さえ直し
		int air = 0;            // 最初の数枚が近づく音
		int logo = 0;           // しゃもじ猫がドーン＋3音
		int dive = 0;           // 潜る
		int simpleCat = 0, simpleName = 0, simpleTray = 0;   // シンプル版の3音
	};

	enum class Mode { None, Stickers, Badge };   // 演出の型

	struct State {
		const HostApi* host = nullptr;
		int surfaceId = 0;
		int W = 1920, H = 1080;
		float k = 1;                 // 基準の画面（高さ900）からの倍率
		Mode mode = Mode::None;
		float t = 0, prevT = 0;      // 流し始めてからの秒
		bool stopping = false;
		InputState input;

		std::string pluginDir, dataDir;
		std::string pkgName, pkgDir; // 今の演出の名前と、そのフォルダ
		Json pkg;                    // その演出の package.json
		std::vector<Img> imgs;       // 一覧（ステッカー・ロゴ・部品）
		std::vector<Sticker> st;     // 貼るステッカー（貼る順）
		Timeline tl;
		Sticker word, mascot;        // ロゴの文字としゃもじ猫
		int imgDisc = -1, imgStreak = -1, imgIcon = -1;
		int font = 0;
		std::string name = "MemeSticker";
		Sounds se;
		float lastPress = -1;        // 貼る音を間引く（重なりすぎないように）
		bool  ready = false;         // 画像を読み終えて、時間を進め始めたか
		float waited = 0;            // 読み終わりを待った秒
		float shakeX = 0, shakeY = 0;
		// badge の置き場所（画面のピクセル）。OS の画面の倍率（DPI）で大きさを決め、
		// タスクバーの上の右下に出して、タスクトレイ（隠れているアイコンの ^ の所）へ入る
		float dpi = 1;
		float badgeX = 0, badgeY = 0;   // 札の端の位置（alignRight なら右端、でなければ左端）と縦の中心
		bool  alignRight = true;        // 右端をそろえて左へ開く（タスクバーが左にある時だけ左端をそろえて右へ）
		float trayX = 0, trayY = 0;
	};

	State g;

	// ---- 小道具 -------------------------------------------------------------
	std::wstring Wide(const std::string& s) {
		const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
		std::wstring w(n > 0 ? n - 1 : 0, L'\0');
		if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
		return w;
	}
	std::string Utf8(const std::wstring& w) {
		const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
		std::string s(n > 0 ? n - 1 : 0, '\0');
		if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
		return s;
	}
	bool ReadText(const std::string& path, std::string& out) {
		FILE* f = nullptr;
		if (_wfopen_s(&f, Wide(path).c_str(), L"rb") != 0 || !f) return false;
		char buf[4096]; size_t n;
		out.clear();
		while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
		fclose(f);
		if (out.size() >= 3 && (uint8_t)out[0] == 0xEF && (uint8_t)out[1] == 0xBB && (uint8_t)out[2] == 0xBF) out.erase(0, 3);
		return true;
	}
	// フォルダの中の png（名前順）
	std::vector<std::string> ListPng(const std::string& dir) {
		std::vector<std::string> out;
		WIN32_FIND_DATAW fd;
		HANDLE h = FindFirstFileW(Wide(dir + "\\*.png").c_str(), &fd);
		if (h == INVALID_HANDLE_VALUE) return out;
		do {
			if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(dir + "\\" + Utf8(fd.cFileName));
		} while (FindNextFileW(h, &fd));
		FindClose(h);
		std::sort(out.begin(), out.end());
		return out;
	}
	std::string FileStem(const std::string& path) {
		const size_t s = path.find_last_of("\\/");
		std::string n = (s == std::string::npos) ? path : path.substr(s + 1);
		const size_t d = n.find_last_of('.');
		return d == std::string::npos ? n : n.substr(0, d);
	}

	// 画像を読んで一覧に足し、番号を返す（読めなければ -1）
	// 画像は基盤の別の作業で読む（LoadImage で何枚も読むと、その間は基盤のループが止まり、
	// 基盤が見張っているPC全体のマウスとキーまで固まるため）。大きさはヘッダだけ先に読む
	int AddImage(const std::string& absPath, float cover = 0.42f) {
		Img im; im.cover = cover; im.stem = FileStem(absPath);
		if (!g.host->asset->GetImageFileInfo(g.host->host, absPath.c_str(), &im.w, &im.h)) return -1;
		im.tex = g.host->asset->LoadImageAsync(g.host->host, absPath.c_str());
		if (im.tex <= 0) return -1;
		if (im.w <= 0) im.w = 1;
		if (im.h <= 0) im.h = 1;
		g.imgs.push_back(im);
		return (int)g.imgs.size() - 1;
	}
	// 頼んだ画像が全部読み終わったか（読めなかった物も終わった扱い）
	bool ImagesReady() {
		for (const Img& im : g.imgs)
			if (g.host->asset->GetImageState(g.host->host, im.tex) == 0) return false;
		return true;
	}
	int Sound(const std::string& rel) {
		return g.host->audio->LoadSound(g.host->host, (g.pkgDir + "\\se\\" + rel).c_str());
	}
	void Play(int handle) { if (handle > 0) g.host->audio->PlaySE(g.host->host, handle); }

	Enter EnterOf(const std::string& s) {
		if (s == "hover") return Enter::Hover;
		if (s == "slide") return Enter::Slide;
		if (s == "slam") return Enter::Slam;
		return Enter::Normal;
	}

	// ---- 準備 ---------------------------------------------------------------
	bool Exists(const std::string& path) {
		return GetFileAttributesW(Wide(path).c_str()) != INVALID_FILE_ATTRIBUTES;
	}

	// どの起動か（boot.json の割り当ての名前）
	enum class Trigger { Manual, Auto, Restart };
	const char* SlotName(Trigger t) { return t == Trigger::Auto ? "auto" : (t == Trigger::Restart ? "restart" : "manual"); }

	// 基盤に付いている起動の指定から見分ける。PCの起動と一緒なら --autostart、
	// トレイからの再起動・更新の後・引き継ぎの後は --after-… が付く
	Trigger LaunchTrigger() {
		const wchar_t* cmd = GetCommandLineW();
		if (wcsstr(cmd, L"--autostart")) return Trigger::Auto;
		if (wcsstr(cmd, L"--after-restart") || wcsstr(cmd, L"--after-update") || wcsstr(cmd, L"--after-import"))
			return Trigger::Restart;
		return Trigger::Manual;
	}

	// その起動の時に、どの演出を流すか（ユーザーの boot.json があればそちら）
	std::string SlotPackage(Trigger t) {
		Json slots;
		std::string text;
		if (ReadText(g.dataDir + "\\boot.json", text) || ReadText(g.pluginDir + "\\boot\\boot.json", text)) slots.Parse(text);
		return slots.GetString(SlotName(t), t == Trigger::Manual ? "sticker_dive" : "badge");
	}

	// 演出の中身を読む。ユーザーの置いたパッケージを優先する。読めなければ false
	bool LoadPackage(const std::string& name) {
		if (name == g.pkgName && g.mode != Mode::None) return true;   // 同じ物は読み直さない
		const std::string user = g.dataDir + "\\packages\\" + name;
		g.pkgDir = Exists(user + "\\package.json") ? user : g.pluginDir + "\\boot\\packages\\" + name;
		std::string text;
		g.pkg = Json();
		if (!ReadText(g.pkgDir + "\\package.json", text) || !g.pkg.Parse(text)) { g.mode = Mode::None; return false; }
		const std::string type = g.pkg.GetString("type");
		g.mode = type == "stickers" ? Mode::Stickers : (type == "badge" ? Mode::Badge : Mode::None);
		if (g.mode == Mode::None) return false;   // 知らない型（新しい版の演出など）は流さない
		g.pkgName = name;
		g.imgs.clear(); g.st.clear();
		g.se = Sounds();
		g.imgDisc = g.imgStreak = g.imgIcon = -1;

		if (g.mode == Mode::Badge) {
			g.imgDisc = AddImage(g.pkgDir + "\\parts\\disc.png");
			g.imgIcon = AddImage(g.pkgDir + "\\" + g.pkg.GetString("icon", "icon.png"));
			g.name = g.pkg.GetString("name", "MemeSticker");
			g.se.simpleCat = Sound("icon.wav");
			g.se.simpleName = Sound("name.wav");
			g.se.simpleTray = Sound("tray.wav");
			return true;
		}
		g.imgStreak = AddImage(g.pkgDir + "\\parts\\streak.png");
		const char* pan = "LCR";
		for (int p = 0; p < 4; ++p) for (int c = 0; c < 3; ++c) {
			char rel[32]; sprintf_s(rel, "press_%d%c.wav", p, pan[c]);
			g.se.press[p][c] = Sound(rel);
		}
		g.se.pressBig = Sound("press_big.wav");
		g.se.pressSoft = Sound("press_soft.wav");
		g.se.air = Sound("air.wav");
		g.se.logo = Sound("logo.wav");
		g.se.dive = Sound("dive.wav");
		return true;
	}

	// stickers の並べ方を作る（画面の大きさが決まってから）
	void BuildStickers() {
		const std::string base = g.pkgDir + "\\";
		LayoutInput in;
		in.screenW = g.W; in.screenH = g.H;
		in.seed = (uint32_t)g.pkg.GetInt("seed", 1);
		in.randomCount = g.pkg.GetInt("randomCount", 150);
		in.rotRange = g.pkg.GetFloat("rotation", 14.0f) * kPi / 180.0f;

		// 敷き詰める画像：ユーザーが置いた物があればそちら、無ければパッケージの物
		std::vector<std::string> fill = ListPng(g.dataDir + "\\fill");
		const bool userFill = !fill.empty();
		if (!userFill) fill = ListPng(base + g.pkg.GetString("fill", "fill"));
		// よく覆えない形（三角など）は名前で指定する。隙間埋めには使わない
		auto narrow = [&](const std::string& stem) {
			for (int i = 0; i < g.pkg.ArrayCount("narrow"); ++i)
				if (stem.rfind(g.pkg.GetString("narrow." + std::to_string(i)), 0) == 0) return true;
			return false;
		};
		// 覆える半径 ÷ 大きさ。丸や四角は内側の円（少し余裕を見て）、三角などは小さく
		const float kCover = 0.44f, kCoverNarrow = 0.30f;
		for (const std::string& p : fill) {
			const bool nr = !userFill && narrow(FileStem(p));
			const int id = AddImage(p, nr ? kCoverNarrow : kCover);
			if (id < 0) continue;
			in.pool.push_back(id);
			if (!nr) in.gapPool.push_back(id);
		}

		// 最初の数枚
		for (int i = 0; i < g.pkg.ArrayCount("first"); ++i) {
			const std::string p = "first." + std::to_string(i) + ".";
			FirstSpec f;
			const std::string img = g.pkg.GetString(p + "image");
			// 細長い物は、名前で決まる値でも覆いすぎて周りに隙間が出るので、1枚ごとに指定できる
			const float cover = g.pkg.GetFloat(p + "cover", narrow(FileStem(img)) ? kCoverNarrow : kCover);
			f.image = AddImage(base + img, cover);
			if (f.image < 0) continue;
			f.at = g.pkg.GetFloat(p + "at", 1.0f);
			f.x = g.pkg.GetFloat(p + "x", 0.5f);
			f.y = g.pkg.GetFloat(p + "y", 0.5f);
			f.size = g.pkg.GetFloat(p + "size", 200.0f);
			f.enter = EnterOf(g.pkg.GetString(p + "enter", "normal"));
			const std::string from = g.pkg.GetString(p + "from", "right");   // slide で来る元の方向
			f.fromX = from == "left" ? -1.0f : (from == "right" ? 1.0f : 0.0f);
			f.fromY = from == "top" ? -1.0f : (from == "bottom" ? 1.0f : 0.0f);
			in.first.push_back(f);
		}
		for (const Img& im : g.imgs) in.cover.push_back(im.cover);
		// 見た目の仲間：敷き詰める画像のうち、名前の最後の数字が同じ物(色違いの図形)は同じ色なので
		// 近くに並ばないようにまとめる。それ以外は1枚ずつ別
		for (int i = 0; i < (int)g.imgs.size(); ++i) in.look.push_back(1000 + i);
		for (int id : in.pool) {
			const std::string& stem = g.imgs[id].stem;
			if (!stem.empty() && std::isdigit((unsigned char)stem.back())) in.look[id] = stem.back() - '0';
		}

		g.tl = MakeTimeline();
		g.st = BuildLayout(in, g.tl);

		// ロゴ：左に文字、右にしゃもじ猫（全身）。2つ並べて画面の真ん中に
		const int wordImg = AddImage(base + g.pkg.GetString("logo.word", "logo\\word.png"));
		const int catImg = AddImage(base + g.pkg.GetString("logo.mascot", "logo\\cat_full.png"));
		const float wordH = g.pkg.GetFloat("logo.wordHeight", 160.0f) * g.k;
		const float catH = g.pkg.GetFloat("logo.mascotHeight", 330.0f) * g.k;
		auto widthOf = [&](int id, float h) { return id < 0 ? 0.0f : h * g.imgs[id].w / g.imgs[id].h; };
		const float wordW = widthOf(wordImg, wordH), catW = widthOf(catImg, catH), gap = 30 * g.k;
		const float left = g.W / 2.0f - (wordW + gap + catW) / 2;
		g.word = Sticker(); g.mascot = Sticker();
		g.word.image = wordImg;  g.word.x = left + wordW / 2;              g.word.y = g.H / 2.0f + 8 * g.k;
		g.word.size = std::max(wordW, wordH); g.word.rot = -0.035f; g.word.er = 0.1f; g.word.rnd = 0.5f;
		g.word.t = g.tl.logo; g.word.z = 2.85f;
		g.mascot.image = catImg; g.mascot.x = left + wordW + gap + catW / 2; g.mascot.y = g.H / 2.0f - 10 * g.k;
		g.mascot.size = std::max(catW, catH); g.mascot.rot = 0.07f; g.mascot.er = 0.18f; g.mascot.rnd = 0.3f;
		g.mascot.t = g.tl.logo + 0.2f; g.mascot.z = 2.85f; g.mascot.enter = Enter::Slam;
	}

	// badge の置き場所を決める。タスクバーがどの辺にあっても、作業領域（タスクバーを避けた範囲）の
	// うち、通知領域に一番近い角に出す。入る先は通知領域（TrayNotifyWnd）の端＝隠れているアイコンの ^ の辺り。
	// 見つからなければ、タスクバーの辺から決めた角
	void PlaceBadge() {
		g.dpi = GetDpiForSystem() / 96.0f;
		if (g.dpi <= 0) g.dpi = 1;
		const float d = g.dpi, H2 = 48 * d;
		RECT work{ 0, 0, g.W, g.H };
		SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);

		APPBARDATA ab{};
		ab.cbSize = sizeof(ab);
		UINT edge = ABE_BOTTOM;
		if (SHAppBarMessage(ABM_GETTASKBARPOS, &ab)) edge = ab.uEdge;

		// 通知領域の位置（無ければタスクバーの辺の、時計がある側の端）
		RECT tray{};
		bool haveTray = false;
		if (HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr)) {
			HWND notify = FindWindowExW(bar, nullptr, L"TrayNotifyWnd", nullptr);
			haveTray = notify && GetWindowRect(notify, &tray) && tray.right > tray.left;
		}
		const bool vertical = edge == ABE_LEFT || edge == ABE_RIGHT;
		if (haveTray) {
			// 横のタスクバーは通知領域の左端、縦のタスクバーは上端が ^ の辺り
			g.trayX = vertical ? (tray.left + tray.right) / 2.0f : (float)tray.left + 14 * d;
			g.trayY = vertical ? (float)tray.top + 14 * d : (tray.top + tray.bottom) / 2.0f;
		}
		else {
			g.trayX = edge == ABE_LEFT ? (float)work.left - 24 * d : (edge == ABE_RIGHT ? (float)work.right + 24 * d : (float)work.right - 120 * d);
			g.trayY = edge == ABE_TOP ? (float)work.top - 24 * d : (vertical ? (float)work.bottom - 40 * d : (float)work.bottom + 24 * d);
		}

		// 札は作業領域の中で、入る先に近い角へ
		g.alignRight = edge != ABE_LEFT;
		g.badgeX = g.alignRight ? (float)work.right - 16 * d : (float)work.left + 16 * d;
		g.badgeY = edge == ABE_TOP ? (float)work.top + 12 * d + H2 / 2 : (float)work.bottom - 12 * d - H2 / 2;
	}

	// 流し始める（起動時・ホットキー）。流せる演出が無ければ止まる
	void Start(Trigger trigger) {
		if (!LoadPackage(SlotPackage(trigger))) {
			g.stopping = true;
			g.host->system->RequestStop(g.host->host);
			return;
		}
		g.t = 0; g.prevT = 0; g.lastPress = -1; g.stopping = false;
		g.ready = false; g.waited = 0;
		g.host->surface->GetScreenSize(g.host->host, &g.W, &g.H);
		if (g.W <= 0 || g.H <= 0) { g.W = 1920; g.H = 1080; }
		g.k = g.H / 900.0f;
		PlaceBadge();
		// badge の名前の文字（基盤の文字を、OS の画面の倍率に合わせた大きさで）
		g.font = g.host->asset->LoadFont(g.host->host, "", std::max(6, std::min(128, (int)std::lround(20 * g.dpi))));
		if (!g.surfaceId) {
			g.surfaceId = g.host->surface->CreateSurface(g.host->host, 0, Placement{ Anchor::TopLeft, 0, 0, g.W, g.H });
			g.host->surface->SetDraggable(g.host->host, g.surfaceId, 0);
		}
		else {
			g.host->surface->MoveSurface(g.host->host, g.surfaceId, Placement{ Anchor::TopLeft, 0, 0, g.W, g.H });
		}
		// 流し始めにだけ手前へ（後から出る物と争わない）。起動の時はランチャーは基盤が出すのを待っていて、
		// ホットキーで流し直した時は使う人が呼んだ物なので、手前に出してよい（BringToFront の決まり）
		g.host->surface->BringToFront(g.host->host, g.surfaceId);
		if (g.mode == Mode::Stickers && g.st.empty()) BuildStickers();
	}

	// ---- 動き（試作と同じ式）-----------------------------------------------
	struct Pose { float x, y, sc, lift, al, rot; bool vis; };

	float ContactOf(const Sticker& s) { return s.t + ContactTime(s.enter); }

	// 貼られる動き。t は今の時刻
	Pose Stick(const Sticker& s, float t) {
		Pose o{ s.x, s.y, 1, 0, 1, s.rot, false };
		const float a = t - s.t;
		if (a < 0) return o;
		o.vis = true;
		const float c = ContactTime(s.enter), w = 28.0f;
		if (a < c) {
			const float p = a / c;
			switch (s.enter) {
			case Enter::Hover:
				if (p < 0.83f) {   // ゆっくり近づく（影が大きく離れて見える）
					const float q = p / 0.83f, e = 1 - std::pow(1 - q, 3.0f);
					o.sc = 1.9f - 0.75f * e; o.lift = 1 - 0.55f * e; o.al = Clamp01(q * 3);
					o.rot += s.er * (1 - e) + std::sin(a * 6) * 0.03f;
				}
				else {             // ためてから押し付ける
					const float q = (p - 0.83f) / 0.17f, e = q * q;
					o.sc = 1.15f - 0.15f * e; o.lift = 0.45f * (1 - e);
				}
				break;
			case Enter::Slide: {   // 回さずに、決めた向きから滑り込む
				const float e = 1 - std::pow(1 - p, 3.0f);
				o.x += s.fromX * 520 * g.k * (1 - e) + s.fromY * 60 * g.k * (1 - e);
				o.y += s.fromY * 520 * g.k * (1 - e) - std::fabs(s.fromX) * 60 * g.k * (1 - e);
				o.lift = 0.5f * (1 - e); o.sc = 1.1f - 0.1f * e; o.al = Clamp01(p * 5);
				break;
			}
			case Enter::Slam: {    // 高い所から落ちる
				const float e = p * p;
				o.sc = 2.8f - 1.8f * e; o.lift = 1 - e; o.al = Clamp01(p * 3);
				break;
			}
			default: {
				const float e = p * p;
				o.sc = 1.45f - 0.45f * e; o.lift = 1 - e; o.al = Clamp01(p * 4);
				o.rot += s.er * (1 - 0.8f * e);
			}
			}
		}
		else {                     // 貼り付いた後：ばねで少しつぶれて戻る
			const float b = a - c, amp = s.enter == Enter::Slam ? 0.24f : 0.13f;
			const float wob = std::exp(-b * 9) * std::cos(w * b);
			o.sc = 1 - amp * wob;
			if (s.enter == Enter::Normal) o.rot += s.er * 0.2f * wob;
			if (s.enter == Enter::Slam) o.lift = 0.18f * std::fabs(std::sin(b * 9)) * std::exp(-b * 7);
			if (s.enter == Enter::Hover && b > 0.18f && b < 0.5f) {   // 押さえ直し
				const float q = (b - 0.18f) / 0.32f;
				o.lift = 0.12f * std::sin(q * kPi); o.sc *= 1 + 0.02f * std::sin(q * kPi);
			}
		}
		return o;
	}

	// 潜る：カメラが加速しながら奥へ進む量
	float CamZ(float e) { return 2.75f * std::pow(Clamp01(e / g.tl.dive), 1.75f); }

	// 奥行きから、通り過ぎていく見え方に直す。fadeFrom / fadeLen は大きくなってから消えるまで
	void Leave(Pose& o, float z, float fadeFrom, float fadeLen) {
		const float e = g.t - g.tl.leave;
		if (e <= 0) return;
		const float dz = z - CamZ(e);
		if (dz <= 0.06f) { o.vis = false; return; }
		const float m = z / dz;
		o.x = g.W / 2.0f + (o.x - g.W / 2.0f) * m;
		o.y = g.H / 2.0f + (o.y - g.H / 2.0f) * m;
		o.sc *= m; o.lift = 0;
		o.al *= 1 - Clamp01((m - fadeFrom) / fadeLen);
		if (o.al <= 0) o.vis = false;
	}

	// ---- 描く -------------------------------------------------------------
	void DrawImg(const DrawContext* dc, int img, float cx, float cy, float h, float rot, float r, float gg, float b, float a) {
		if (img < 0 || a <= 0.003f) return;
		const Img& im = g.imgs[img];
		dc->DrawImageRotated(dc->impl, cx, cy, h * im.w / im.h, h, rot, im.tex, 0, r, gg, b, Clamp01(a), MS_BLEND_NORMAL);
	}

	// ステッカー1枚（影を2枚重ねて柔らかく見せる。どんな画像でも影が付く）
	void DrawSticker(const DrawContext* dc, const Sticker& s, const Pose& o) {
		if (!o.vis || s.image < 0) return;
		const Img& im = g.imgs[s.image];
		const float hBase = s.size * std::min(1.0f, (float)im.h / im.w);   // 長い辺が size
		const float h = hBase * o.sc;
		const float x = o.x + g.shakeX, y = o.y + g.shakeY;
		const float ox = (6 + o.lift * 34) * g.k, oy = (9 + o.lift * 46) * g.k;
		const float sa = (0.30f - 0.15f * o.lift) * o.al;
		DrawImg(dc, s.image, x + ox, y + oy, h * (1 + o.lift * 0.06f) * 1.05f, o.rot, 0, 0, 0, sa * 0.45f);
		DrawImg(dc, s.image, x + ox, y + oy, h * (1 + o.lift * 0.06f), o.rot, 0, 0, 0, sa);
		DrawImg(dc, s.image, x, y, h, o.rot, 1, 1, 1, o.al);
	}

	// 潜る時の集中線。ロゴが通り過ぎるのと一緒に消える
	void DrawStreaks(const DrawContext* dc) {
		const float e = g.t - g.tl.leave;
		if (e <= 0 || e > g.tl.dive + 0.1f || g.imgStreak < 0) return;
		const float cz = CamZ(e);
		const float mLogo = g.word.z / std::max(0.05f, g.word.z - cz);
		const float sp = std::pow(Clamp01(e / g.tl.dive), 2.0f) * (1 - Clamp01((mLogo - 1.8f) / 2.2f));
		if (sp <= 0) return;
		const float maxR = std::hypot(g.W / 2.0f, g.H / 2.0f) + 140 * g.k;
		for (int i = 0; i < 70; ++i) {
			const float ang = i * 2.39996f, r = ((i * 97) % 700) / 700.0f, w = 0.5f + ((i * 53) % 10) / 10.0f;
			const float r0 = std::fmod(r + cz * 0.55f, 1.0f) * maxR * 0.9f + 40 * g.k;
			const float len = (20 + sp * 260 * w) * g.k;
			const float a = 0.32f * sp * (1 - r0 / maxR);
			const float mid = r0 + len / 2;
			const Img& im = g.imgs[g.imgStreak];
			dc->DrawImageRotated(dc->impl, g.W / 2.0f + std::cos(ang) * mid, g.H / 2.0f + std::sin(ang) * mid,
				len, (1.5f + w * 2) * g.k, ang, im.tex, 0, 1, 1, 1, Clamp01(a), MS_BLEND_NORMAL);
		}
	}

	void DrawFull(const DrawContext* dc) {
		// しゃもじ猫がドーンと来た瞬間だけ、ステッカーの層を揺らす
		const float b = g.t - ContactOf(g.mascot);
		if (b > 0 && b < 0.35f) {
			const float amp = (1 - b / 0.35f) * 14 * g.k;
			g.shakeX = std::sin(b * 90) * amp; g.shakeY = std::cos(b * 73) * amp * 0.6f;
		}
		else { g.shakeX = g.shakeY = 0; }

		for (const Sticker& s : g.st) {
			Pose o = Stick(s, g.t);
			Leave(o, s.z, 2.6f, 2.4f);
			DrawSticker(dc, s, o);
		}
		g.shakeX = g.shakeY = 0;
		for (const Sticker* s : { &g.word, &g.mascot }) {
			Pose o = Stick(*s, g.t);
			if (g.t - g.tl.leave > g.tl.dive) o.vis = false;
			Leave(o, s->z, 2.2f, 2.2f);
			DrawSticker(dc, *s, o);
		}
		DrawStreaks(dc);
	}

	// シンプル版：右下に「猫＋名前」の札が出て、縮みながらタスクトレイの方へ入る
	const float kSCat = 0.2f, kSExp = 0.5f, kSTxt = 0.62f, kSOut = 1.9f, kSOutD = 0.45f, kSEnd = 3.0f;

	void DrawPill(const DrawContext* dc, float cx, float cy, float w, float h, float r, float gg, float b, float a) {
		if (g.imgDisc < 0 || a <= 0) return;
		const Img& d = g.imgs[g.imgDisc];
		const float mid = std::max(0.0f, w - h);
		dc->DrawImageRotated(dc->impl, cx - mid / 2, cy, h, h, 0, d.tex, 0, r, gg, b, a, MS_BLEND_NORMAL);
		dc->DrawImageRotated(dc->impl, cx + mid / 2, cy, h, h, 0, d.tex, 0, r, gg, b, a, MS_BLEND_NORMAL);
		if (mid > 0) {
			RECT rc{ (LONG)std::lround(cx - mid / 2), (LONG)std::lround(cy - h / 2),
					 (LONG)std::lround(cx + mid / 2), (LONG)std::lround(cy + h / 2) };
			dc->FillRect(dc->impl, rc, r, gg, b, a);
		}
	}

	void DrawSimple(const DrawContext* dc) {
		const float t = g.t, d = g.dpi;
		if (t < kSCat) return;
		const float H2 = 48 * d, WMAX = 232 * d;     // 札の高さと、開いた時の幅
		const float tx = g.trayX, ty = g.trayY;
		const float q = Clamp01((t - kSOut) / kSOutD), q1 = Ease(Clamp01(q / 0.4f)), q2 = Ease(Clamp01((q - 0.4f) / 0.6f));

		if (q2 >= 1) {   // 入った所で小さく弾んで消える
			const float since = t - kSOut - kSOutD, p = Clamp01(since / 0.25f);
			const float s = 1 + 0.25f * std::sin(p * kPi), a = 1 - Clamp01((since - 0.5f) / 0.4f);
			DrawImg(dc, g.imgIcon, tx, ty, 22 * d * s, 0, 1, 1, 1, a);
			return;
		}
		float w = H2 + (WMAX - H2) * std::min(1.06f, Spring(t - kSExp, 20, 9));
		w = w + (H2 - w) * q1;
		const float sc = Spring(t - kSCat, 26, 10) * (1 - (1 - 26 * d / H2) * q2);
		const float cxw = g.alignRight ? g.badgeX - w / 2 : g.badgeX + w / 2;   // 端をそろえて、内側へ開く
		const float x = cxw + (tx - cxw) * q2, y = g.badgeY + (ty - g.badgeY) * q2 - std::sin(q2 * kPi) * 30 * d;
		const float a = Clamp01((t - kSCat) / 0.12f);
		const float ww = w * sc, hh = H2 * sc;

		DrawPill(dc, x, y + 3 * d * sc, ww + 3 * d, hh + 3 * d, 0, 0, 0, 0.22f * a);         // 影
		DrawPill(dc, x, y, ww + 4 * d * sc, hh + 4 * d * sc, 1, 1, 1, 0.85f * a);           // 白いふち
		DrawPill(dc, x, y, ww, hh, 0.137f, 0.145f, 0.161f, 0.94f * a);                      // 札
		DrawImg(dc, g.imgIcon, x - ww / 2 + (7 * d + 17 * d) * sc, y, 34 * d * sc, 0, 1, 1, 1, a);

		const float ta = Clamp01((t - kSTxt) / 0.3f) * (1 - q1);
		if (ta > 0 && dc->SetFont && dc->SetClip) {
			dc->SetFont(dc->impl, g.font);
			const RECT clip{ (LONG)(x - ww / 2), (LONG)(y - hh / 2), (LONG)(x + ww / 2), (LONG)(y + hh / 2) };
			dc->SetClip(dc->impl, &clip);
			const int th = dc->TextHeight(dc->impl);
			dc->DrawTextColor(dc->impl, g.name.c_str(), (int)(x - ww / 2 + 50 * d * sc + (1 - ta) * 10 * d),
				(int)(y - th / 2.0f), 1, 1, 1, ta);
			dc->SetClip(dc->impl, nullptr);
		}
	}

	// ---- 音 -----------------------------------------------------------------
	void PressSound(const Sticker& s) {
		// 鳴らすのは1秒に12回まで。基盤の効果音は同時に16個までで、鳴らすたびに作り直すので、
		// 詰めて鳴らすと基盤の負担になる
		if (g.t - g.lastPress < 0.08f) return;
		g.lastPress = g.t;
		// 大きい物ほど低く、左右は置いた位置で
		const float size01 = Clamp01((s.size / g.k - 95) / 140);
		int p = (int)std::lround((1 - size01) * 2 + (s.rnd - 0.5f) * 1.5f);
		p = std::max(0, std::min(3, p));
		const int c = s.x < g.W / 3.0f ? 0 : (s.x > g.W * 2 / 3.0f ? 2 : 1);
		Play(g.se.press[p][c]);
	}

	// 前の時刻から今の時刻までに起きた事の音を鳴らす
	void Events() {
		auto crossed = [](float v) { return g.prevT < v && v <= g.t; };
		if (g.mode == Mode::Badge) {
			if (crossed(kSCat)) Play(g.se.simpleCat);
			if (crossed(kSExp)) Play(g.se.simpleName);
			if (crossed(kSOut + kSOutD * 0.97f)) Play(g.se.simpleTray);
			return;
		}
		for (const Sticker& s : g.st) {
			if (s.first && crossed(s.t)) Play(g.se.air);
			if (crossed(ContactOf(s))) { if (s.first) Play(g.se.pressBig); else PressSound(s); }
			if (s.enter == Enter::Hover && crossed(ContactOf(s) + 0.34f)) Play(g.se.pressSoft);
		}
		if (crossed(ContactOf(g.word))) Play(g.se.pressBig);
		if (crossed(ContactOf(g.mascot))) Play(g.se.logo);
		if (crossed(g.tl.leave)) Play(g.se.dive);
	}

	float EndTime() { return g.mode == Mode::Badge ? kSEnd + 0.5f : g.tl.end; }

	// クリックか Esc で先へ進む。貼っている途中ならロゴの直前へ、ロゴが出ていれば潜り始めへ
	void Advance() {
		if (g.t < g.tl.logo - 0.1f) {
			g.t = g.tl.logo - 0.1f;
			g.prevT = g.t;                 // 飛ばした間の貼る音は鳴らさない
		}
		else {
			g.t = g.tl.leave;
			g.prevT = g.tl.leave - 0.001f; // 潜る音は鳴らす
		}
	}

	// ---- 基盤から呼ばれる関数 ------------------------------------------------
	void OnInit(void* self, const HostApi* host) {
		g = State();
		g.host = host;
		char dir[1024] = {};
		if (host->system->GetPluginDir(host->host, dir, sizeof(dir))) g.pluginDir = dir;
		g.dataDir = MsDataDir(host, g.pluginDir);
		Start(LaunchTrigger());
	}

	void OnShutdown(void* self) {}

	void OnKey(void* self, int vk, int down) { g.input.OnKey(vk, down != 0); }

	void OnHotkey(void* self, const char* id) {
		if (!id) return;
		const std::string s = id;
		if (s == "replay_manual") Start(Trigger::Manual);
		else if (s == "replay_auto") Start(Trigger::Auto);
		else if (s == "replay_restart") Start(Trigger::Restart);
	}

	void OnUpdate(void* self, double deltaMs) {
		if (g.stopping) return;
		// 読み込み直後などで間が空いても、演出が飛ばないように1回で進める量を抑える
		const float dt = (float)std::min(deltaMs, 50.0) / 1000.0f;
		// 画像が読み終わるまでは時間を進めない（3秒待っても終わらなければ、読めた物だけで始める）
		if (!g.ready) {
			g.waited += dt;
			if (!ImagesReady() && g.waited < 3.0f) return;
			g.ready = true;
		}
		g.prevT = g.t;
		g.t += dt;

		const bool advance = g.mode == Mode::Stickers && g.t < g.tl.leave &&
			(g.input.IsPressed(VK_LBUTTON) || g.input.IsPressed(VK_ESCAPE));
		g.input.Update(deltaMs);
		if (advance) Advance();
		Events();

		if (g.t >= EndTime()) {
			g.stopping = true;
			g.host->system->RequestStop(g.host->host);   // 流し終えたら常駐から降りる
		}
	}

	void OnDraw(void* self, int surfaceId, const DrawContext* dc) {
		if (!dc->DrawImageRotated || g.stopping || !g.ready) return;
		if (g.mode == Mode::Stickers) DrawFull(dc);
		else if (g.mode == Mode::Badge) DrawSimple(dc);
	}

	// stickers の画面を覆っている間だけクリックを受ける（見えない下のアプリを誤って触らないように。
	// 受けたクリックは先へ進むのに使う）。潜り始めたら、badge はずっと、下のアプリへ素通し
	int OnHitTest(void* self, int surfaceId, const HitTestContext* hc) {
		return (g.mode == Mode::Stickers && g.t < g.tl.leave) ? 1 : 0;
	}

	// 起動演出の役割に名乗り出る。答える表は DLL が読み込まれている間ずっと同じ物
	const MsStartupIntro kStartupIntro = { (int)sizeof(MsStartupIntro) };

	void* QueryInterface(void* self, const char* featureName) {
		if (featureName && std::strcmp(featureName, MS_FEATURE_STARTUP_INTRO) == 0)
			return (void*)&kStartupIntro;
		return nullptr;
	}
}

extern "C" __declspec(dllexport)
int MemeStickerCreatePlugin(IPlugin* out) {
	out->self = &g;
	out->OnInit = OnInit;
	out->OnShutdown = OnShutdown;
	out->OnUpdate = OnUpdate;
	out->OnDraw = OnDraw;
	out->OnHitTest = OnHitTest;
	out->OnKey = OnKey;
	out->OnHotkey = OnHotkey;
	out->QueryInterface = QueryInterface;
	return 0;
}

extern "C" __declspec(dllexport)
unsigned int MemeStickerSdkVersion() { return MEMESTICKER_SDK_VERSION; }

// 開発版でビルドした時だけ、開発版の印を付ける（Plugin.h の MEMESTICKER_DEV_MARK）
MEMESTICKER_DEV_MARK
