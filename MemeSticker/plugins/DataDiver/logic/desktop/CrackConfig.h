//============================================================
// CrackConfig — crack.json（亀裂の数値）を CrackRules に読む
//
//   数値をコードから出して、ビルドし直さずに変えられるようにする（確認のために間隔を縮める等）。
//   強化で間隔や枠の数を変える時は、ここで読んだ値を元に、強化の分を掛け合わせて使う。
//   壊れた値・おかしな値は既定に戻す（0以下の間隔、最小より小さい最大など）。
//============================================================
#pragma once
#include "CrackSystem.h"
#include "../common/SaveCodec.h"   // ReadNonNegInt

namespace CrackConfig {

inline CrackRules Decode(const std::string& text) {
	Json j;
	j.Parse(text);
	CrackRules r;   // 既定
	const int sec = SaveCodec::ReadNonNegInt(j, "intervalSec", (int)(r.intervalMs / 1000));
	if (sec >= 1) r.intervalMs = (int64_t)sec * 1000;
	const int slots = SaveCodec::ReadNonNegInt(j, "slots", r.slotCount);
	if (slots >= 1 && slots <= 50) r.slotCount = slots;
	const int reserve = SaveCodec::ReadNonNegInt(j, "reserve", r.reserveCount);
	if (reserve <= 20) r.reserveCount = reserve;
	const int dmin = SaveCodec::ReadNonNegInt(j, "depthMin", r.depthMin);
	const int dmax = SaveCodec::ReadNonNegInt(j, "depthMax", r.depthMax);
	if (dmin >= 1 && dmax >= dmin && dmax <= 99) { r.depthMin = dmin; r.depthMax = dmax; }
	return r;
}

} // namespace CrackConfig
