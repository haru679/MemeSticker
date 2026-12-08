// ============================================================
//  TutorialPlugin — 基盤の使い方を案内するガイドブック
//
//  ・初回は自動で出る（plugin.json の defaults.autoStart）。最後のページの
//    「次から自動で出さない…」を押すと、基盤の設定画面がこのガイドの「起動時に自動で開始する」の
//    行で開く（SDK 1.6 の OpenSettings）。切って Save するのはユーザー。このDLLは設定を書き換えない。
//  ・ホットキー（停止中でも受ける）で、いつでも出し入れできる。
//    ホットキーで出した時は「早見表」（reference のページ）から始める。
//  ・ページは pages.json から読む。DLLを作り直さずに文面を直せる。
//    本文の {持ち主:id} は、今の割り当てのキーに置き換えて出す。
//  ・各ページは「要点」と「図」。詳しく知りたい人は「詳しく」で本文に切り替える。
//  ・最後のページ以外で✕を押したら、閉じずに最後のページへ飛ぶ
//    （自動で出さない方法を知らずに閉じ、毎回出続けるのを防ぐ）。2回目で閉じる。
//
//  ダーティ制御は段階1（onEvent）。読んでいる間、触らなければ基盤は眠れる。
//  フォルダ走査ではなくファイル1つを読むだけだが、日本語パスのため Windows API を使う。
// ============================================================
#include "Plugin.h"
#include "InputState.h"
#include "UiWidgets.h"
#include "TutorialText.h"
#include "AnimationPlayer.h"
#include <windows.h>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <cstdio>

namespace {
	// 寸法は1か所に集めて、描画と判定がずれないようにする
	const int kPanelW  = 760;
	const int kPanelH  = 540;
	const int kPad     = 16;
	const int kHeaderH = 34;
	const int kFooterH = 34;
	const int kGap     = 10;
	const int kCloseW  = 34;
	const int kNavW    = 96;     // 戻る／次へ
	const int kDetailW = 120;    // 詳しく／図に戻る
	const int kSummaryLines = 2; // 要点は2行まで
	const int kActionW = 300;    // ページのボタン（「次から自動で出さない…」）
	const int kActionH = 44;

	RECT HeaderRect() { return RECT{ kPad, kPad, kPanelW - kPad, kPad + kHeaderH }; }
	RECT CloseRect() {
		const RECT h = HeaderRect();
		return RECT{ h.right - kCloseW, h.top, h.right, h.bottom };
	}
	RECT FooterRect() { return RECT{ kPad, kPanelH - kPad - kFooterH, kPanelW - kPad, kPanelH - kPad }; }
	RECT NextRect() {
		const RECT f = FooterRect();
		return RECT{ f.right - kNavW, f.top, f.right, f.bottom };
	}
	RECT PrevRect() {
		const RECT n = NextRect();
		return RECT{ n.left - kGap - kNavW, n.top, n.left - kGap, n.bottom };
	}
	RECT DetailBtnRect() {
		const RECT f = FooterRect();
		return RECT{ f.left, f.top, f.left + kDetailW, f.bottom };
	}

	std::wstring Wide(const std::string& s) {
		if (s.empty()) return std::wstring();
		const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
		std::wstring w((size_t)(n > 0 ? n : 0), L'\0');
		if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
		return w;
	}
}

struct TutorialState {
	const HostApi* host = nullptr;
	InputState input;
	UiStyle style;

	std::string dir;                   // このDLLのフォルダ（UTF-8）
	std::vector<TutorialPage> pages;   // pages.json の中身（置き換え前）
	int  panelId = 0;                  // ホストのサーフェスID
	int  page = 0;
	bool showDetail = false;           // 図の代わりに本文を出しているか
	bool justStarted = false;          // 起動した直後（ホットキーでの起動を見分ける）

	// 今のページ（置き換え済み）。ページが変わった時だけ作り直す
	int  builtPage = -1;
	std::string title, summary, detail;
	int  imageTex = 0, imageW = 0, imageH = 0;
	// 図は別の作業で読む（動く GIF は大きく、同期で読むと基盤のループごと止まるため）。
	// 大きさはファイルの頭だけ先に読み、欄の形を決めておく。GIF はコマの時間で回す
	bool imageLoading = false;
	std::vector<int> imageDelays;      // コマごとの表示時間。1コマ以下なら静止画
	double imageMs = 0;

	// 本文の折り返し。描く時に測るので、ページか幅が変わった時だけ作り直す
	int  wrappedPage = -1;
	std::vector<std::string> summaryLines, detailLines;
	int  detailScroll = 0;
	int  detailVisible = 1;            // 本文の欄に入る行数（描く時に分かる）

	UiButton btnClose, btnPrev, btnNext, btnDetail;
	UiButton btnAction;                // ページのボタン。置き場所は描く時に決まる（要点の高さが文字で変わるため）
};

// 今の割り当てのキーを基盤に問い合わせる
static std::string ExpandKeys(TutorialState* st, const std::string& text)
{
	return TutorialExpandKeys(text, [st](const std::string& owner, const std::string& id,
	                                     std::string& out) {
		if (!st->host->system->GetHotkeyText) return false;
		char buf[64] = {};
		if (!st->host->system->GetHotkeyText(st->host->host, owner.c_str(), id.c_str(), buf, (int)sizeof(buf)))
			return false;
		out = buf;
		return true;
	});
}

static bool IsLastPage(const TutorialState* st) { return st->page >= (int)st->pages.size() - 1; }
static TutorialAction PageAction(const TutorialState* st)
{
	if (st->pages.empty()) return TutorialAction::kNone;
	return TutorialActionOf(st->pages[(size_t)st->page]);
}
static bool HasImage(const TutorialState* st)   { return st->imageTex > 0; }

// ページを開いた時に、置き換えと図の読み込みを済ませる
static void BuildPage(TutorialState* st)
{
	if (st->builtPage == st->page) return;
	st->builtPage = st->page;
	st->wrappedPage = -1;
	st->detailScroll = 0;
	st->imageTex = st->imageW = st->imageH = 0;
	if (st->pages.empty()) return;

	const TutorialPage& p = st->pages[st->page];
	st->title = p.title;
	st->summary = ExpandKeys(st, p.summary);
	st->detail = ExpandKeys(st, p.detail);

	st->imageLoading = false;
	st->imageDelays.clear();
	st->imageMs = 0;
	const MsAssetApi* a = st->host->asset;
	// ファイルが無いページは図なし（画像を撮る前でも本文で読める）
	if (!p.image.empty() && a->GetImageFileInfo
		&& a->GetImageFileInfo(st->host->host, p.image.c_str(), &st->imageW, &st->imageH)) {
		if (a->LoadImageAsync) {
			st->imageTex = a->LoadImageAsync(st->host->host, p.image.c_str());   // 同じ画像は二重に読まれない
			st->imageLoading = st->imageTex > 0;
		}
		else if (a->LoadImage) st->imageTex = a->LoadImage(st->host->host, p.image.c_str());
		if (st->imageTex <= 0) st->imageW = st->imageH = 0;
	}
	// 図が無いページは、最初から本文を出す（空の枠を残さない）
	st->showDetail = !HasImage(st);
}

static void TickImage(TutorialState* st, double deltaMs);

static void GoTo(TutorialState* st, int page)
{
	if (st->pages.empty()) return;
	if (page < 0) page = 0;
	if (page >= (int)st->pages.size()) page = (int)st->pages.size() - 1;
	st->page = page;
	BuildPage(st);
	TickImage(st, 0);   // 前に読んだ図はその場で受け取る（次に起こされるまで「読み込み中」にしない）
}

static void LoadPages(TutorialState* st)
{
	st->pages.clear();
	char buf[MAX_PATH * 3] = {};
	if (!st->host->system->GetPluginDir || !st->host->system->GetPluginDir(st->host->host, buf, (int)sizeof(buf))) return;
	st->dir = buf;

	std::ifstream f(Wide(st->dir + "\\pages.json"), std::ios::binary);
	if (!f) return;
	std::ostringstream ss;
	ss << f.rdbuf();
	st->pages = TutorialParsePages(ss.str());
}

static void Tutorial_OnInit(void* self, const HostApi* host)
{
	TutorialState* st = (TutorialState*)self;
	*st = TutorialState();   // 停止して起動し直した時も、初めからにする
	st->host = host;

	LoadPages(st);

	// 画面の中央に1枚。ドラッグで動かせる（基盤の既定）
	st->panelId = host->surface->CreateSurface(host->host, 0, Placement{ Anchor::Center, 0, 0, kPanelW, kPanelH });

	st->btnClose.rect  = CloseRect();
	st->btnPrev.rect   = PrevRect();
	st->btnNext.rect   = NextRect();
	st->btnDetail.rect = DetailBtnRect();

	st->page = 0;
	st->builtPage = -1;
	BuildPage(st);
	st->justStarted = true;
}

static void Tutorial_OnShutdown(void* self) {}

// ホットキー：起動した直後なら「ホットキーで呼ばれた」ので早見表へ。動いている時なら閉じる。
// 停止中に押された時は基盤が起動し、hotkey.json の deliverOnStart でこの通知も続けて届く。
static void Tutorial_OnHotkey(void* self, const char* id)
{
	TutorialState* st = (TutorialState*)self;
	if (!id) return;
	if (st->justStarted) {
		GoTo(st, TutorialReferencePage(st->pages));
		st->justStarted = false;
		return;
	}
	if (st->host->system->RequestStop) st->host->system->RequestStop(st->host->host);
}

static void Tutorial_OnKey(void* self, int vk, int down)
{
	TutorialState* st = (TutorialState*)self;
	st->input.OnKey(vk, down != 0);
}

// 図を受け取り、動く GIF なら次のコマの時刻に起こしてもらう（onEvent なので頼まないと止まる）
static void TickImage(TutorialState* st, double deltaMs)
{
	if (st->imageTex <= 0) return;
	const MsAssetApi* a = st->host->asset;
	if (st->imageLoading) {
		const int state = a->GetImageState ? a->GetImageState(st->host->host, st->imageTex) : 1;
		if (state == 0) return;            // まだ読んでいる。読み終わったら基盤が起こす
		st->imageLoading = false;
		if (state < 0) {                   // 読めなかった：本文に切り替える
			st->imageTex = st->imageW = st->imageH = 0;
			st->showDetail = true;
			return;
		}
		if (a->GetImageSize) a->GetImageSize(st->host->host, st->imageTex, &st->imageW, &st->imageH);
		int frames = 0;
		int delays[512] = {};
		if (a->GetImageFrames && a->GetImageFrames(st->host->host, st->imageTex, &frames, delays, 512) && frames > 1)
			st->imageDelays.assign(delays, delays + (frames < 512 ? frames : 512));
		st->imageMs = 0;
		deltaMs = 0;
	}
	if (st->imageDelays.size() < 2 || st->showDetail) return;
	st->imageMs += deltaMs;
	const int ms = MsUntilNextFrame(st->imageMs, st->imageDelays, 1.0, true);
	if (ms >= 0 && st->host->time->RequestUpdateAfter)
		st->host->time->RequestUpdateAfter(st->host->host, ms > 0 ? ms : 1);
}

static void Tutorial_OnUpdate(void* self, double deltaMs)
{
	TutorialState* st = (TutorialState*)self;
	st->justStarted = false;
	TickImage(st, deltaMs);

	int mx = 0, my = 0;
	const bool inside = st->host->input->GetCursorLocal
		&& st->host->input->GetCursorLocal(st->host->host, st->panelId, &mx, &my) != 0;
	const bool mine = inside && st->host->surface->IsTopmostAt
		&& st->host->surface->IsTopmostAt(st->host->host, st->panelId) != 0;

	const bool down = st->input.IsDown(VK_LBUTTON);
	const bool pressed = st->input.IsPressed(VK_LBUTTON);
	const bool released = st->input.IsReleased(VK_LBUTTON);

	if (!mine) {
		// 手前に何かが重なっている・外にいる：光らせたままにしない
		st->btnClose.hovered = st->btnPrev.hovered = st->btnNext.hovered = st->btnDetail.hovered = false;
		st->btnAction.hovered = false;
		st->input.Update(deltaMs);
		return;
	}

	// 本文はホイールでスクロール
	if (st->showDetail && st->host->input->GetWheel) {
		const int w = st->host->input->GetWheel(st->host->host);
		if (w != 0) {
			const int maxScroll = (int)st->detailLines.size() - st->detailVisible;
			st->detailScroll -= w;
			if (st->detailScroll > maxScroll) st->detailScroll = maxScroll;
			if (st->detailScroll < 0) st->detailScroll = 0;
		}
	}

	// ✕：最後のページ以外では、閉じずに最後のページへ（次から出さない方法を見てもらう）
	if (st->btnClose.Update(mx, my, down, pressed, released)) {
		if (IsLastPage(st)) { if (st->host->system->RequestStop) st->host->system->RequestStop(st->host->host); }
		else GoTo(st, (int)st->pages.size() - 1);
	}
	if (st->page > 0 && st->btnPrev.Update(mx, my, down, pressed, released))
		GoTo(st, st->page - 1);
	if (st->btnNext.Update(mx, my, down, pressed, released)) {
		if (IsLastPage(st)) { if (st->host->system->RequestStop) st->host->system->RequestStop(st->host->host); }
		else GoTo(st, st->page + 1);
	}
	// 「次から自動で出さない…」：設定画面をこのガイドの項目で開く（ガイドは開いたまま。閉じた後に戻れる）
	if (PageAction(st) == TutorialAction::kAutoStart && st->btnAction.Update(mx, my, down, pressed, released)) {
		if (st->host->system->OpenSettings) st->host->system->OpenSettings(st->host->host, "autoStart");
	}
	if (HasImage(st) && st->btnDetail.Update(mx, my, down, pressed, released)) {
		st->showDetail = !st->showDetail;
		st->detailScroll = 0;
		TickImage(st, 0);   // 図に戻った時、止めていたコマ送りの起こしを頼み直す
	}

	st->input.Update(deltaMs);
}

static void Tutorial_OnDraw(void* self, int surfaceId, const DrawContext* dc)
{
	TutorialState* st = (TutorialState*)self;
	UiDrawPanel(dc, RECT{ 0, 0, dc->width, dc->height }, st->style);

	if (st->pages.empty()) {
		UiDrawTextIn(dc, HeaderRect(), "pages.json が見つかりません", st->style.padX);
		UiDrawButton(dc, st->btnClose, "\xC3\x97", st->style);
		return;
	}

	const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 20;

	// 見出し：タイトルと何ページ目か
	char pos[32];
	sprintf_s(pos, "%d / %d", st->page + 1, (int)st->pages.size());
	const RECT head = HeaderRect();
	const int posW = dc->TextWidth ? dc->TextWidth(dc->impl, pos) : 60;
	const RECT titleBox{ head.left, head.top, CloseRect().left - kGap - posW - kGap, head.bottom };
	const RECT posBox{ titleBox.right + kGap, head.top, CloseRect().left - kGap, head.bottom };
	UiDrawTextClipped(dc, titleBox, st->title.c_str(), st->style.padX);
	UiDrawTextIn(dc, posBox, pos, 0);
	UiDrawButton(dc, st->btnClose, "\xC3\x97", st->style);

	// 要点：帯で目立たせる（文字の大きさは変えられないので、背景で区切る）
	const LONG sumTop = head.bottom + kGap;
	const RECT sumBox{ kPad, sumTop, kPanelW - kPad, sumTop + lh * kSummaryLines + 16 };
	dc->FillRect(dc->impl, sumBox, st->style.selected.r, st->style.selected.g,
		st->style.selected.b, st->style.selected.a * 0.6f);

	// 中身の欄：図か本文。ボタンのあるページは、欄の下にボタンを置き、本文はその上まで
	RECT body{ kPad, sumBox.bottom + kGap, kPanelW - kPad, FooterRect().top - kGap };
	const bool hasAction = PageAction(st) != TutorialAction::kNone;
	if (hasAction) {
		st->btnAction.rect = RECT{ body.left + 8, body.bottom - kActionH, body.left + 8 + kActionW, body.bottom };
		body.bottom = st->btnAction.rect.top - kGap;
	}
	else st->btnAction.rect = RECT{ 0, 0, 0, 0 };
	const int textW = (int)(body.right - body.left) - 16;

	// 折り返しは、ページが変わった時だけ作り直す（測るのが重いので毎回はしない）
	if (st->wrappedPage != st->page) {
		st->wrappedPage = st->page;
		st->summaryLines = UiWrapText(dc, st->summary.c_str(), (int)(sumBox.right - sumBox.left) - 16, kSummaryLines);
		st->detailLines = UiWrapText(dc, st->detail.c_str(), textW, 1000);
	}
	for (size_t i = 0; i < st->summaryLines.size(); ++i)
		dc->DrawText(dc->impl, st->summaryLines[i].c_str(), (int)sumBox.left + 8, (int)sumBox.top + 8 + (int)i * lh);

	if (st->showDetail) {
		st->detailVisible = lh > 0 ? (int)(body.bottom - body.top) / lh : 1;
		if (st->detailVisible < 1) st->detailVisible = 1;
		for (int i = 0; i < st->detailVisible; ++i) {
			const int k = st->detailScroll + i;
			if (k >= (int)st->detailLines.size()) break;
			dc->DrawText(dc->impl, st->detailLines[(size_t)k].c_str(), (int)body.left + 8, (int)body.top + i * lh);
		}
		UiDrawScrollbar(dc, body, 8, st->detailScroll, st->detailVisible,
			(int)st->detailLines.size(), st->style);
	}
	else if (HasImage(st) && st->imageLoading) {
		UiDrawTextColored(dc, "図を読み込んでいます…", (int)body.left + 8, (int)body.top + 8, st->style.faint);
	}
	else if (HasImage(st) && dc->DrawImage) {
		// 縦横比を保って欄に収める。動く GIF は今のコマ
		const RECT fit = UiFitRect(body, st->imageW, st->imageH);
		const int frame = st->imageDelays.size() > 1 ? FrameAt(st->imageMs, st->imageDelays, 1.0, true) : 0;
		dc->DrawImage(dc->impl, Placement{ Anchor::TopLeft, (int)fit.left, (int)fit.top,
			(int)(fit.right - fit.left), (int)(fit.bottom - fit.top) }, st->imageTex, frame);
	}

	if (hasAction) UiDrawButton(dc, st->btnAction, "次から自動で出さない…", st->style);

	// 下段：詳しく／図、戻る・次へ（最後は閉じる）
	if (HasImage(st) && !st->detail.empty())
		UiDrawButton(dc, st->btnDetail, st->showDetail ? "図に戻る" : "詳しく", st->style);
	if (st->page > 0) UiDrawButton(dc, st->btnPrev, "戻る", st->style);
	UiDrawButton(dc, st->btnNext, IsLastPage(st) ? "閉じる" : "次へ", st->style);
}

// パネル全体でクリックを拾う（読んでいる間に下のウィンドウを誤って触らないように）
static int Tutorial_OnHitTest(void* self, int surfaceId, const HitTestContext* hc)
{
	return 1;
}

extern "C" __declspec(dllexport)
int MemeStickerCreatePlugin(IPlugin* out)
{
	static TutorialState state;
	out->self = &state;
	out->OnInit = Tutorial_OnInit;
	out->OnShutdown = Tutorial_OnShutdown;
	out->OnUpdate = Tutorial_OnUpdate;
	out->OnDraw = Tutorial_OnDraw;
	out->OnHitTest = Tutorial_OnHitTest;
	out->OnKey = Tutorial_OnKey;
	out->OnHotkey = Tutorial_OnHotkey;
	out->QueryInterface = nullptr;
	return 0;
}

// sdkのverを答える。ホストはこれを見て、合わないDLLは読み込まない。
extern "C" __declspec(dllexport)
unsigned int MemeStickerSdkVersion() { return MEMESTICKER_SDK_VERSION; }

// 開発版でビルドした時だけ、開発版の印を付ける（Plugin.h の MEMESTICKER_DEV_MARK）
MEMESTICKER_DEV_MARK
