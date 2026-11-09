// ============================================================
//  StickerDefs — ステッカーの定数・決まり（キーの文字・ラベル・範囲）と、値の小さな変換
//  ファイル・画面に依らない物だけを置く（どのファイルからでも読めるように）。
// ============================================================
#pragma once
#include "Placement.h"
#include "Plugin.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

// サーフェス番号（このDLLの中の番号）。貼った物は kFirstItemId から
const int kManager = 0;
const int kEditor = 1;
const int kFirstItemId = 100;

const int kManagerW = 360, kManagerH = 560;
const int kEditorW = 500, kEditorH = 800;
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
const char* const kInteractLabel[] = { "無視", "通常", "動かせる" };
const char* const kInteractKey[] = { "none", "click", "drag" };
// 並べて出す順番：通常・無視・動かせる
const int kInteractOrder[3] = { kClickOnly, kNoTouch, kDraggable };

// レイアウト単位の層（表示の設定。state.json に持つ）。規定＝1枚ごとの設定のまま
enum LayerMode { kLayerDefault = 0, kLayerAllOverlay = 1, kLayerAllDesktop = 2 };
const char* const kLayerModeKey[] = { "default", "overlay", "desktop" };
const char* const kLayerModeShort[] = { "Default", "Overlay", "Desktop" };

// ステッカーの機能。「きっかけ → すること」の形で持つ。今のきっかけは「クリックした時」だけで、
// することは「なし／開く」。きっかけ（ドラッグして離した時・いつも など）は、作るタブの機能の枠に行を足して広げる。
// ファイルの形は今の sticker.json の action（開く物）のまま。2つ目のすることを足す時に形を足し、action も読み続ける
enum ClickKind { kClickNone = 0, kClickOpen = 1, kClickKindCount };

// 作るタブのプレビューで見る画面の大きさの数（このPCの画面＋定番の4つ）
const int kMonitorCount = 5;
const char* const kClickKindLabel[] = { "なし", "開く（URL・ファイル）" };

// 受け取った人がどこまで変えてよいか（書き出す時に作者が決める）
enum EditRule { kEditFree = 0, kEditPosition = 1 };
const char* const kEditRuleKey[] = { "free", "position" };

// 基準。並びは Placement.h の Anchor と同じ（左上から右下へ）
const char* const kAnchorKey[9] = {
	"TopLeft", "TopCenter", "TopRight", "MiddleLeft", "Center", "MiddleRight",
	"BottomLeft", "BottomCenter", "BottomRight",
};
const char* const kAnchorLabel[9] = {
	"左上", "上", "右上", "左", "中央", "右", "左下", "下", "右下",
};

// 倍率の範囲。極端な値で画面を埋めたり消えたりしないように。
const float kScaleMin = 0.01f;
const float kScaleMax = 10.0f;

// 起動時に中身を読んでおくレイアウトの数（表示中の物を含む。表示中が多ければ、それは全部読む）
const int kKeepLoaded = 8;
// 最近使ったレイアウトとして覚えておく数
const int kRecentMax = 32;

// プリセット。名前で持ち、増やしたり消したりできる。ホットキーはプリセット1つずつに付けられる。
// キーを付けられるのは kPresetHotkeyMax 個まで（0 個から、付けた分だけキー設定の一覧に並ぶ）
const int kPresetMax = 64;
const int kPresetHotkeyMax = 10;

inline int AnchorIndex(Anchor a) {
	const int i = (int)a;
	return (i >= 0 && i < 9) ? i : 0;
}
inline Anchor AnchorAt(int i) { return (Anchor)((i >= 0 && i < 9) ? i : 0); }
inline Anchor AnchorFromKey(const std::string& k) {
	for (int i = 0; i < 9; ++i) if (k == kAnchorKey[i]) return AnchorAt(i);
	return Anchor::TopLeft;
}
inline int KeyIndex(const std::string& k, const char* const* keys, int n, int def) {
	for (int i = 0; i < n; ++i) if (k == keys[i]) return i;
	return def;
}
inline int LayerModeFromKey(const std::string& k) {
	if (k == "individual") return kLayerDefault;   // 以前の呼び方
	return KeyIndex(k, kLayerModeKey, 3, kLayerDefault);
}

// 基準の成分（0=左/上・1=中央・2=右/下）と、画面座標との行き来。
// 中央の軸は中心からのずれ、右・下の軸は端からの距離（Placement.h の約束）
inline int AbsFromOff(int part, int off, int screen, int size) {
	if (part == 0) return off;
	if (part == 1) return (screen - size) / 2 + off;
	return screen - size - off;
}
inline int OffFromAbs(int part, int abs, int screen, int size) {
	if (part == 0) return abs;
	if (part == 1) return abs - (screen - size) / 2;
	return screen - size - abs;
}

inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// 位置の欄に入れてよい文字（中央基準ではマイナスもありうる）
inline bool AcceptInteger(uint32_t cp) { return (cp >= '0' && cp <= '9') || cp == '-'; }

inline bool ParseInt(const std::string& s, int& out) {
	if (s.empty()) return false;
	char* end = nullptr;
	const long v = strtol(s.c_str(), &end, 10);
	if (!end || *end != '\0') return false;
	out = (int)v;
	return true;
}
inline bool ParseScale(const std::string& s, float& out) {
	char* end = nullptr;
	const float v = strtof(s.c_str(), &end);
	if (!end || *end != '\0' || v <= 0.0f) return false;
	out = Clamp(v, kScaleMin, kScaleMax);
	return true;
}
inline std::string FormatScale(float v) {
	char buf[16];
	sprintf_s(buf, "%.4g", (double)v);
	return buf;
}
