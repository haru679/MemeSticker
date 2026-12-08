//============================================================
// AppVersion — 基盤（MemeSticker 本体）の版
//
//   基盤は 大.小.修正、SDK は 大.小。大きい版は、基盤と SDK で必ず同じ数字にする
//  （SDK の大きい版が上がる＝古いDLLが動かなくなる＝基盤も大きく変わった、とそろえる）。
//   ずれていたらビルドで止める。
//============================================================
#pragma once
#include <cstdio>
#include <string>
#include "Plugin.h"

constexpr int kAppVersionMajor = 1;
constexpr int kAppVersionMinor = 7;
constexpr int kAppVersionPatch = 0;
static_assert(kAppVersionMajor == MEMESTICKER_SDK_MAJOR, "基盤の大きい版は、SDK の大きい版とそろえる");

// 基盤の開発版か。Debug と開発版のビルド（構成 DevRelease）だけ。
// 開発版の基盤は、基盤の hotkey.json の "debug": true の項目を読む（プラグインの開発版と同じ扱い）
#if defined(_DEBUG) || defined(MEMESTICKER_DEV_BUILD)
constexpr bool kAppDevBuild = true;
#else
constexpr bool kAppDevBuild = false;
#endif

// SDK の版の文字（例 "1.1"）
inline std::string SdkVersionText(unsigned int v) {
    char buf[32];
    sprintf_s(buf, "%u.%u", MsSdkMajor(v), MsSdkMinor(v));
    return buf;
}

// 基盤の版の数字だけ（"1.5.0"）。更新の比べ・引き継ぎの記録に使う
inline std::string AppVersionNumber() {
    char buf[32];
    sprintf_s(buf, "%d.%d.%d", kAppVersionMajor, kAppVersionMinor, kAppVersionPatch);
    return buf;
}

// 基盤の版の文字（例 "MemeSticker 1.1.0（SDK 1.1）"）
inline std::string AppVersionText() {
    char buf[64];
    sprintf_s(buf, "MemeSticker %d.%d.%d%s（SDK %s）", kAppVersionMajor, kAppVersionMinor, kAppVersionPatch,
        kAppDevBuild ? " DEV" : "", SdkVersionText(MEMESTICKER_SDK_VERSION).c_str());
    return buf;
}
