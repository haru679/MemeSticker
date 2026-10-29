//============================================================
// HostTextApi — 基盤の画面の文字入力の欄を、UiTextInput に繋ぐ窓口
//
//   UiTextInput（sdk/UiWidgets.h）は HostApi（プラグインの窓口）で文字入力を頼む。
//   基盤の画面（キー設定・設定の検索の欄）にはその窓口が無いので、基盤の文字入力（TextInput）を
//   「基盤の持ち主」として呼ぶ関数を、同じ形で差した HostApi を作る。
//   プラグインと同じ欄・同じ入力の仕組み（IME・クリップボード・点滅）をそのまま使うため。
//   host には TextInput* を入れる。差すのは文字入力の表（text）だけ。他の表は使わないので nullptr のまま。
//============================================================
#pragma once
#include "Plugin.h"
#include "TextInput.h"

namespace HostTextApi {

inline TextInput* TextOf(void* host) { return static_cast<TextInput*>(host); }

inline void Begin(void* host, int surfaceId, int x, int y, int h, int ime) {
	TextOf(host)->Begin(MEMESTICKER_HOST_PLUGINID, surfaceId, x, y, h, ime != 0);
}
inline void End(void* host) { TextOf(host)->End(MEMESTICKER_HOST_PLUGINID); }
inline int IsActive(void* host, int surfaceId) {
	return TextOf(host)->IsActive(MEMESTICKER_HOST_PLUGINID, surfaceId) ? 1 : 0;
}
inline int Poll(void* host, MsTextEvent* out) {
	return (out && TextOf(host)->Poll(MEMESTICKER_HOST_PLUGINID, *out)) ? 1 : 0;
}
// クリップボードは文字入力の持ち主の時だけ（プラグインの窓口と同じ決まり）
inline int GetClip(void* host, char* out, int size) {
	if (!out || size <= 0) return 0;
	out[0] = '\0';
	if (TextOf(host)->Owner() != MEMESTICKER_HOST_PLUGINID) return 0;
	return TextOf(host)->GetClipboardUtf8(out, size);
}
inline void SetClip(void* host, const char* utf8) {
	if (TextOf(host)->Owner() == MEMESTICKER_HOST_PLUGINID) TextOf(host)->SetClipboardUtf8(utf8);
}
inline int Blink(void*) { return TextInput::CaretBlinkMs(); }

// 文字入力の表（基盤の画面で共通）
inline const MsTextApi kTable = {
	.size = sizeof(MsTextApi),
	.BeginTextInput = &Begin,
	.EndTextInput = &End,
	.IsTextInputActive = &IsActive,
	.PollTextEvent = &Poll,
	.GetClipboardText = &GetClip,
	.SetClipboardText = &SetClip,
	.GetCaretBlinkMs = &Blink,
};

// 窓口を作る（text が無ければ何も差さない）。文字入力以外の表は nullptr のまま
inline void Init(HostApi& api, TextInput* text) {
	api = HostApi{};
	if (!text) return;
	api.size = sizeof(HostApi);
	api.host = text;
	api.text = &kTable;
}

} // namespace HostTextApi
