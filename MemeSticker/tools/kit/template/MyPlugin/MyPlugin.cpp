// ============================================================
//  MyPlugin — MemeSticker のプラグインの雛形
//
//  画面に小さな窓を1枚出し、ボタンを押した回数を数えて、保存データの置き場所に残す。
//  窓は基盤のマウスでドラッグして動かせる。ここを書き換えて、自分のプラグインにしてください。
//
//  プラグインは「基盤から呼ばれる関数」を IPlugin に入れて渡すだけ（一番下）。
//    OnInit     … 起動した時。窓（サーフェス）を作る
//    OnUpdate   … 毎フレーム。時間で動く物は deltaMs（前回からの実時間）で動かす
//    OnDraw     … 窓ごとに描く（座標はその窓の左上が 0,0）
//    OnHitTest  … その点でクリックを拾うか（1=拾う / 0=下のアプリへ素通し）
//    OnKey      … キーとマウスのボタン（キーの宛先＝フォーカスを持っている時だけ届く）
//    OnHotkey   … hotkey.json に書いたキー（どこにいても届く）
//    OnShutdown … 止まる時。保存はここで
//  基盤の機能は host->surface / input / asset / audio / time / system から呼ぶ。
//  全部の説明は sdk\Plugin.h のコメントにある。
// ============================================================
#include "Plugin.h"       // 基盤との窓口（これだけは必ず）
#include "InputState.h"   // ボタン・キーの「押した瞬間」「押している間」
#include "UiWidgets.h"    // ボタンなど（基盤の画面と同じ見た目）
#include "PluginData.h"   // 保存データの置き場所
#include "BinaryData.h"   // 保存（型付きのバイナリ）
#include <cstdio>
#include <string>
#include <vector>

namespace {
	const int kW = 300, kH = 150;   // 窓の大きさ

	struct State {
		const HostApi* host = nullptr;
		int surfaceId = 0;
		InputState input;
		UiStyle style;
		UiButton button;
		int count = 0;
		std::string dataDir;
	};

	std::wstring Wide(const std::string& s) {
		const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
		std::wstring w(n > 0 ? n - 1 : 0, L'\0');
		if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
		return w;
	}

	// --- 保存（user\data\<name>\save.bin）--------------------------------
	std::wstring SavePath(State* st) { return Wide(st->dataDir + "\\save.bin"); }

	void Load(State* st) {
		FILE* f = nullptr;
		if (_wfopen_s(&f, SavePath(st).c_str(), L"rb") != 0 || !f) return;
		std::vector<uint8_t> bytes;
		uint8_t buf[256];
		size_t n = 0;
		while ((n = fread(buf, 1, sizeof(buf), f)) > 0) bytes.insert(bytes.end(), buf, buf + n);
		fclose(f);
		BinReader r;
		if (r.Parse(bytes.data(), bytes.size(), "MYPL") == BinReader::kOk) st->count = r.GetInt("count");
	}

	void Save(State* st) {
		BinWriter w;
		w.Int("count", st->count);
		const std::vector<uint8_t> bytes = w.Result("MYPL", 1);
		FILE* f = nullptr;
		if (_wfopen_s(&f, SavePath(st).c_str(), L"wb") != 0 || !f) return;
		fwrite(bytes.data(), 1, bytes.size(), f);
		fclose(f);
	}

	// --- 基盤から呼ばれる関数 ------------------------------------------------
	void OnInit(void* self, const HostApi* host) {
		State* st = (State*)self;
		*st = State();          // 止めて起動し直した時も、初めから
		st->host = host;

		// 保存データの置き場所（無ければプラグインのフォルダ）
		char dir[1024] = {};
		if (host->system->GetPluginDir(host->host, dir, sizeof(dir))) st->dataDir = MsDataDir(host, dir);
		Load(st);

		// 窓を1枚。画面の真ん中に
		st->surfaceId = host->surface->CreateSurface(host->host, 0, Placement{ Anchor::Center, 0, 0, kW, kH });
		st->button.rect = RECT{ 20, 90, kW - 20, 128 };
	}

	void OnShutdown(void* self) {
		Save((State*)self);
	}

	void OnKey(void* self, int vk, int down) {
		((State*)self)->input.OnKey(vk, down != 0);
	}

	// hotkey.json の "toggle"：動いている時に押したら閉じる（止まっている時は基盤が起動する）
	void OnHotkey(void* self, const char* id) {
		State* st = (State*)self;
		if (id && std::string(id) == "toggle" && st->host->system->RequestStop)
			st->host->system->RequestStop(st->host->host);
	}

	void OnUpdate(void* self, double deltaMs) {
		State* st = (State*)self;
		// カーソルの位置（窓の左上が 0,0）とボタンの状態で、押されたかを決める
		int mx = -1, my = -1;
		st->host->input->GetCursorLocal(st->host->host, st->surfaceId, &mx, &my);
		if (st->button.Update(mx, my, st->input.IsDown(VK_LBUTTON),
			st->input.IsPressed(VK_LBUTTON), st->input.IsReleased(VK_LBUTTON))) {
			++st->count;
		}
		st->input.Update(deltaMs);   // 判定を読んだ後に呼ぶ（押した瞬間を消す）
	}

	void OnDraw(void* self, int surfaceId, const DrawContext* dc) {
		State* st = (State*)self;
		UiDrawPanel(dc, RECT{ 0, 0, dc->width, dc->height }, st->style);   // 背景
		UiDrawTitle(dc, RECT{ 16, 12, kW - 16, 40 }, "マイプラグイン", st->style);
		char text[64];
		sprintf_s(text, "押した回数：%d", st->count);
		dc->DrawText(dc->impl, text, 20, 52);
		UiDrawButton(dc, st->button, "押す", st->style);
	}

	// 窓の全部でクリックを拾う。透明な所を素通しにしたい時は、そこで 0 を返す
	int OnHitTest(void* self, int surfaceId, const HitTestContext* hc) {
		return 1;
	}
}

// 基盤が最初に呼ぶ。関数を入れて渡す（使わない物は nullptr のままでよい）
extern "C" __declspec(dllexport)
int MemeStickerCreatePlugin(IPlugin* out) {
	static State state;
	out->self = &state;
	out->OnInit = OnInit;
	out->OnShutdown = OnShutdown;
	out->OnUpdate = OnUpdate;
	out->OnDraw = OnDraw;
	out->OnHitTest = OnHitTest;
	out->OnKey = OnKey;
	out->OnHotkey = OnHotkey;
	return 0;
}

// 作った SDK の版を答える。基盤はこれを見て、合わない DLL は読み込まない
extern "C" __declspec(dllexport)
unsigned int MemeStickerSdkVersion() { return MEMESTICKER_SDK_VERSION; }

// 開発版でビルドした時だけ、開発版の印を付ける（Plugin.h の MEMESTICKER_DEV_MARK）
MEMESTICKER_DEV_MARK
