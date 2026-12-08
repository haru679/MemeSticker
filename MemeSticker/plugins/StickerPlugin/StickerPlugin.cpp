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
//
//  ファイルの分け方（このファイルはプラグインの入口：コールバックと、毎フレームの流れだけ）
//    StickerDefs.h / StickerState.h … 定数・決まりと、データ・状態
//    platform/FileUtil.h            … 日本語のパスで読み書きするファイル操作
//    store/StickerStore             … ファイルとの行き来（sticker.json・layout.json・state.json・presets.json）
//    logic/Display                  … 貼った物のサーフェスの出し入れと重なり順
//    logic/Library                  … 自分のステッカー（作る・取り込む・消す）と、クリックした時の機能
//    logic/Editing                  … レイアウトの編集（貼る・外す・動かす・保存）
//    logic/Canvas                   … 画面に貼った物を押した・離した時
//    logic/Layouts / logic/Presets  … 管理画面のレイアウト・プリセットの操作
//    ui/PanelParts                  … 2つのパネルで使う見た目と操作の部品
//    ui/ManagerPanel / ui/EditorPanel … 「ステッカー」と「作る・貼る」の画面（配置・操作・描画）
//  ui は部品の配置・押された時の受け付け・描画、logic は押された後の処理（ui から呼ぶ）。
// ============================================================
#include "platform/FileUtil.h"
#include "PluginData.h"
#include "store/StickerStore.h"
#include "logic/Display.h"
#include "logic/Editing.h"
#include "logic/Canvas.h"
#include "logic/Presets.h"
#include "ui/ManagerPanel.h"
#include "ui/EditorPanel.h"
#include "AnimationPlayer.h"
#include <cstring>

#pragma comment(lib, "shell32.lib")

// 自動起動か、ランチャーなどからの起動かを見分けるため。
// 自動起動では、基盤がDLLを読んだ直後（MemeStickerCreatePlugin の直後）に最初の OnInit が来る
static const ULONGLONG kAutoStartWindowMs = 3000;
static ULONGLONG s_createdMs = 0;       // MemeStickerCreatePlugin が呼ばれた時刻
static bool      s_initedOnce = false;  // 一度でも OnInit が来たか
// 起動と同時に管理画面を開いた直後か。最初の OnUpdate までの間だけ true（ホットキーでの起動を見分ける）
static bool      s_openedOnStart = false;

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
	st->editSticker = -1;
	st->previewPath.clear();
	st->previewTex = 0;
	st->previewLoading = false;
	st->armed = nullptr;
	st->panelDrag[0] = st->panelDrag[1] = -1;

	// 作ったステッカー・レイアウト・書き出した物・設定は全部ユーザーの物なので、保存データの置き場所に置く
	// （著作権のある画像が、配る物に混ざらないように）。前の版でプラグインのフォルダに置いていた分は移す
	char buf[1024] = {};
	if (host->system->GetPluginDir && host->system->GetPluginDir(host->host, buf, sizeof(buf))) {
		st->dir = MsDataDir(host, buf);
		MsMoveToDataDir(buf, st->dir, { "stickers", "layouts", "exports", "imported", "state.json", "presets.json" });
	}

	st->managerHostId = host->surface->CreateSurface(host->host, kManager, Placement{ Anchor::TopLeft, 60, 60, kManagerW, kManagerH });
	st->editorHostId = host->surface->CreateSurface(host->host, kEditor, Placement{ Anchor::TopLeft, 60 + kManagerW + 20, 60, kEditorW, kEditorH });

	// 文字の大きさの役割（基盤の画面と同じ：見出し 20・読ませる文 16・補足 14。本文は基盤の文字の 18）
	if (host->asset->LoadFont) {
		st->style.fontTitle = host->asset->LoadFont(host->host, "", 20);
		st->style.fontText  = host->asset->LoadFont(host->host, "", 16);
		st->style.fontSmall = host->asset->LoadFont(host->host, "", 14);
	}

	LayoutManagerPanel(st);

	LayoutEditorPanel(st);

	// パネルは題の行を掴んだ時だけ動かす（中の一覧の並べ替え・欄の選択と取り合わないように）
	if (host->surface->SetDraggable) {
		host->surface->SetDraggable(host->host, st->managerHostId, 0);
		host->surface->SetDraggable(host->host, st->editorHostId, 0);
		st->panelDrag[0] = st->panelDrag[1] = 0;
	}

	MakeDir(StickersRoot(st));
	LoadStickersIn(st, StickersRoot(st), "");
	MigrateImported(st);
	LoadAllLayouts(st);
	RestoreState(st);
	LoadPresets(st);
	RegisterPresetHotkeys(st);   // 基盤は足した物を覚えていないので、起動のたびに足す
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

	// ランチャーから起動した時は、管理画面も一緒に開く（ホットキーを知らなくても触れるように）。
	// 基盤の起動時の自動起動では開かない（出しっぱなしは邪魔）
	const bool autoStarted = !s_initedOnce && GetTickCount64() - s_createdMs < kAutoStartWindowMs;
	s_initedOnce = true;
	s_openedOnStart = !autoStarted;
	if (s_openedOnStart) {
		st->managerVisible = true;
		BringPanel(st, kManager);
	}
}

static void Sticker_OnShutdown(void* self) {
	StickerState* st = (StickerState*)self;
	st->layouts.clear();     // サーフェスは基盤が片付ける
	st->stickers.clear();
	st->presets.clear();
}

// ホットキー：preset.<番号> はそのプリセットの切り替え。それ以外は「使う時」の入口＝管理画面の出し入れ
static void Sticker_OnHotkey(void* self, const char* id) {
	StickerState* st = (StickerState*)self;
	if (!id) return;
	// 止まっている時にホットキーで起動すると、OnInit の直後にここへ来る。
	// OnInit で開いた分を戻してから、押されたキーの通りにする（開いてすぐ閉じないように）
	if (s_openedOnStart) {
		s_openedOnStart = false;
		st->managerVisible = false;
	}
	if (std::strncmp(id, "preset.", 7) == 0) {
		const int i = PresetIndexOfHotkey(st, id);
		if (i >= 0) TogglePreset(st, i);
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
	const bool inside = st->host->input->GetCursorLocal && st->host->input->GetCursorLocal(st->host->host, hostId, &mx, &my) != 0;
	const bool mine = st->host->surface->IsTopmostAt && st->host->surface->IsTopmostAt(st->host->host, hostId) != 0;
	return inside && mine;
}

// パネルを基盤のマウスで動かせるのは、題の行（ボタンを除く）にカーソルがある時だけ。
// 基盤は押した瞬間の設定を見て掴むので、押していない間に、カーソルの位置に合わせて切り替えておく
static void UpdatePanelGrab(StickerState* st, int panel, bool down) {
	if (down || !st->host->surface->SetDraggable || !st->host->input->GetCursorLocal) return;
	const int hostId = panel == kManager ? st->managerHostId : st->editorHostId;
	int mx = -1, my = -1;
	const bool inside = st->host->input->GetCursorLocal(st->host->host, hostId, &mx, &my) != 0;
	bool want = inside && my < kTitleBottom;
	const RECT a = panel == kManager ? st->btnMgrClose.rect : st->btnCloseEditor.rect;
	const RECT b = panel == kManager ? st->btnOpenEditor.rect : st->btnFold.rect;
	if (UiHit(a, mx, my) || UiHit(b, mx, my)) want = false;   // 題の行のボタンは押せるように
	if ((want ? 1 : 0) == st->panelDrag[panel]) return;
	st->panelDrag[panel] = want ? 1 : 0;
	st->host->surface->SetDraggable(st->host->host, hostId, want ? 1 : 0);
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

// パネルの外を押したら、その外のパネルの欄は確定して抜ける（2つのパネルで文字入力を取り合わないように）
static void LeaveFields(UiTextField* const* fields, int count, bool down, bool pressed, bool released) {
	for (int i = 0; i < count; ++i) fields[i]->Update(-100000, -100000, down, pressed, released);
}

static void Sticker_OnUpdate(void* self, double deltaMs) {
	StickerState* st = (StickerState*)self;
	s_openedOnStart = false;   // ここまでホットキーが来なければ、ランチャーなどからの起動

	// 基盤が読み終えた画像を受け取る（GIF のコマも分かるので、アニメの前に）
	bool texReady = PollTextures(st);
	if (st->previewLoading && st->host->asset->GetImageState
		&& st->host->asset->GetImageState(st->host->host, st->previewTex) != 0) {
		st->previewLoading = false;   // 選んだ画像のプレビューが読み終わった
		texReady = true;
	}
	if (texReady && st->host->time->RequestRedraw) st->host->time->RequestRedraw(st->host->host);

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
	if (st->pressHostId && down && st->host->surface->GetSurfaceRect) {
		Placement pl{};
		if (st->host->surface->GetSurfaceRect(st->host->host, st->pressHostId, &pl))
			st->canvasDragging = pl.offX != st->pressPl.offX || pl.offY != st->pressPl.offY || pl.anchor != st->pressPl.anchor;
		if (wakeMs < 0 || wakeMs > 16) wakeMs = 16;   // 離すまで見張る
	}
	if (wasDragging != st->canvasDragging && st->host->time->RequestRedraw) st->host->time->RequestRedraw(st->host->host);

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
	if (wakeMs >= 0 && st->host->time->RequestUpdateAfter) st->host->time->RequestUpdateAfter(st->host->host, wakeMs);

	st->input.Update(deltaMs);
}

// 貼った1枚を描く。編集中に選んでいる物は目立つ色の枠で囲む（どれを触っているか分かるように）
static void DrawItem(StickerState* st, const Layout& L, const Item& it, const DrawContext* dc) {
	const Sticker& s = st->stickers[it.sticker];
	if (s.texLoading) {
		// 読み終わるまで何も描かない（仮の四角が一瞬だけ出て、ちらつかないように）
	}
	else if (s.tex > 0 && dc->DrawImage) {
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
	s_createdMs = GetTickCount64();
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
unsigned int MemeStickerSdkVersion() { return MEMESTICKER_SDK_VERSION; }

// 開発版でビルドした時だけ、開発版の印を付ける（Plugin.h の MEMESTICKER_DEV_MARK）
MEMESTICKER_DEV_MARK
