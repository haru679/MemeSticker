//============================================================
// Transition — 亀裂に入る・戻る演出の時間割（どの段にいて、段の中のどこまで進んだか）
//
//   入る：びくっ → 裂けて広がる → 裂け目の奥へ吸い込まれる → 画面を横切る乱れ → 黒
//         → 回収屋の端末が立ち上がる（文字が流れて接続する）→ 古いテレビの電源を入れる
//   戻る：回収を終えて接続が乱れ始める → 古いテレビの電源を切る（横線 → 点）→ 黒のまま一呼吸
//         → 黒が裂けてデスクトップが見える → 入った亀裂が閉じて消える
//   （入る＝データが裂ける、戻る＝ブラウン管が閉じる）
//
//   見た目は dive\DiveView が描く。ここは時間だけを扱い、Windows にも基盤にも触らない。
//   時間と強さは data\transition.json から読む（見ながら調整する）。
//============================================================
#pragma once
#include "Json.h"
#include "../common/SaveCodec.h"   // ReadNonNegInt
#include <string>

struct TransitionTimings {
	// 入る
	int twitchMs = 300;   // びくっとする（2回。コマ止まり＋色のずれが一瞬開く）
	int tearMs   = 480;   // 横に裂けて広がる（スライスがずれ、残像が引きずる）
	int rushMs   = 2700;  // 裂け目の奥へ吸い込まれる（データの筋が手前へ流れてくる）
	int bandsMs  = 300;   // 画面を横切る乱れの帯・走査線
	int blackMs  = 200;   // 黒に染まる
	int bootMs   = 1800;  // 回収屋の端末が立ち上がる（文字が流れ、接続の棒が伸び、「潜行を開始」で少し待つ）
	int crtOnMs  = 1220;  // 横線が伸び、少し光ったまま止まってから、縦に開いて映る
	// 戻る
	int ejectMs  = 920;   // 回収を終えて、接続が乱れ始める
	int crtOffMs = 720;   // 縦に潰れて横線 → 点に縮んで消える
	int holdMs   = 510;   // 黒のまま一呼吸
	int revealMs = 1030;  // 黒が真ん中から裂けて、デスクトップが見える
	int sealMs   = 820;   // 入った亀裂が、元の場所で閉じて消える
	// 強さ
	int tearWidenPct = 100;   // 裂け目の広がる大きさ（100 で画面を覆う）
	int bandCount    = 10;    // 乱れの帯の数
	// 亀裂を選んだ時（1回目のダブルクリック）
	int selectMs     = 220;    // 少し広がる
	int selectHoldMs = 8000;   // 広がったまま待つ。過ぎたら元に戻る
	// 開発用：演出の確認で、潜行の画面を見せてから自動で戻るまでの時間
	int previewHoldMs = 900;
};

namespace Transition {

enum class Enter { Twitch, Tear, Rush, Bands, Black, Boot, CrtOn, Done };
enum class Exit  { Eject, CrtOff, Hold, Reveal, Seal, Done };

template <class P>
struct At {
	P     phase;
	float t;   // 段の中の進み具合 0〜1
};

inline int EnterTotalMs(const TransitionTimings& m) {
	return m.twitchMs + m.tearMs + m.rushMs + m.bandsMs + m.blackMs + m.bootMs + m.crtOnMs;
}
inline int ExitTotalMs(const TransitionTimings& m) { return m.ejectMs + m.crtOffMs + m.holdMs + m.revealMs + m.sealMs; }

namespace detail {
	// 長さ0の段は飛ばす。elapsed がこの段の中なら t を書いて true
	inline bool In(double& elapsed, int len, float& t) {
		if (len <= 0) return false;
		if (elapsed < len) { t = (float)(elapsed / len); return true; }
		elapsed -= len;
		return false;
	}
}

inline At<Enter> EnterAt(const TransitionTimings& m, double elapsedMs) {
	double e = elapsedMs < 0 ? 0 : elapsedMs;
	float t = 0;
	if (detail::In(e, m.twitchMs, t)) return { Enter::Twitch, t };
	if (detail::In(e, m.tearMs, t))   return { Enter::Tear, t };
	if (detail::In(e, m.rushMs, t))   return { Enter::Rush, t };
	if (detail::In(e, m.bandsMs, t))  return { Enter::Bands, t };
	if (detail::In(e, m.blackMs, t))  return { Enter::Black, t };
	if (detail::In(e, m.bootMs, t))   return { Enter::Boot, t };
	if (detail::In(e, m.crtOnMs, t))  return { Enter::CrtOn, t };
	return { Enter::Done, 1.0f };
}

inline At<Exit> ExitAt(const TransitionTimings& m, double elapsedMs) {
	double e = elapsedMs < 0 ? 0 : elapsedMs;
	float t = 0;
	if (detail::In(e, m.ejectMs, t))  return { Exit::Eject, t };
	if (detail::In(e, m.crtOffMs, t)) return { Exit::CrtOff, t };
	if (detail::In(e, m.holdMs, t))   return { Exit::Hold, t };
	if (detail::In(e, m.revealMs, t)) return { Exit::Reveal, t };
	if (detail::In(e, m.sealMs, t))   return { Exit::Seal, t };
	return { Exit::Done, 1.0f };
}

// transition.json を読む。無い項目・おかしな値は既定（各段は 0〜5000ms）
inline TransitionTimings Decode(const std::string& text) {
	Json j;
	j.Parse(text);
	TransitionTimings m;
	auto ms = [&](const char* key, int& v, int maxV) {
		const int x = SaveCodec::ReadNonNegInt(j, key, v);
		if (x <= maxV) v = x;
	};
	ms("twitchMs", m.twitchMs, 5000);
	ms("tearMs", m.tearMs, 5000);
	ms("rushMs", m.rushMs, 5000);
	ms("bandsMs", m.bandsMs, 5000);
	ms("blackMs", m.blackMs, 5000);
	ms("bootMs", m.bootMs, 5000);
	ms("ejectMs", m.ejectMs, 5000);
	ms("sealMs", m.sealMs, 5000);
	ms("crtOnMs", m.crtOnMs, 5000);
	ms("crtOffMs", m.crtOffMs, 5000);
	ms("holdMs", m.holdMs, 5000);
	ms("revealMs", m.revealMs, 5000);
	ms("selectMs", m.selectMs, 5000);
	ms("selectHoldMs", m.selectHoldMs, 600000);
	ms("tearWidenPct", m.tearWidenPct, 400);
	ms("bandCount", m.bandCount, 64);
	ms("previewHoldMs", m.previewHoldMs, 60000);
	return m;
}

} // namespace Transition
