//============================================================
// TutorialText — チュートリアルのページの読み込みと、キーの差し込み
//
//   pages.json（DLLのフォルダに置く。DLLを作り直さずに文面を直せる）
//     { "pages": [
//         { "title": "ランチャー",
//           "summary": "{_host:launcher} で出し入れ。…",   … 要点（1〜2行）
//           "image": "assets/launcher.png",               … 図（任意）
//           "detail": "…",                                … 詳しく（任意・長くてよい）
//           "reference": true,                            … 見返した時に開くページ（任意）
//           "action": "autostart" }                       … そのページに出すボタン（任意。下の TutorialAction）
//     ] }
//
//   {持ち主:id} を、今の割り当てのキーに置き換える。持ち主は "_host"（基盤）か、
//   プラグインの name。ユーザーがキー設定で変えていても、正しいキーを案内できる。
//
//   純粋な文字列処理だけ（キーの問い合わせは呼ぶ側が関数で渡す）。単体で検証できる。
//============================================================
#pragma once
#include <string>
#include <vector>
#include <functional>
#include "Json.h"

struct TutorialPage
{
	std::string title;
	std::string summary;
	std::string image;
	std::string detail;
	bool reference = false;
	std::string action;   // "autostart"＝「次から自動で出さない…」（設定のその項目を開く）。知らない物は出さない
};

// ページのボタンの種類。文は pages.json のまま直せるよう、ボタンの有無だけをここで決める
enum class TutorialAction { kNone, kAutoStart };
inline TutorialAction TutorialActionOf(const TutorialPage& p)
{
	if (p.action == "autostart") return TutorialAction::kAutoStart;
	return TutorialAction::kNone;
}

// pages.json を読む。壊れていても読めた分だけ返す（落とさない）。
inline std::vector<TutorialPage> TutorialParsePages(const std::string& text)
{
	Json j;
	j.Parse(text);
	std::vector<TutorialPage> pages;
	const int n = j.ArrayCount("pages");
	for (int i = 0; i < n; ++i) {
		const std::string base = "pages." + std::to_string(i) + ".";
		TutorialPage p;
		p.title     = j.GetString(base + "title");
		p.summary   = j.GetString(base + "summary");
		p.image     = j.GetString(base + "image");
		p.detail    = j.GetString(base + "detail");
		p.reference = j.GetBool(base + "reference", false);
		p.action    = j.GetString(base + "action");
		if (p.title.empty() && p.summary.empty() && p.detail.empty()) continue;   // 空のページは飛ばす
		pages.push_back(p);
	}
	return pages;
}

// 今の割り当てを問い合わせる関数。割り当てがあれば true と表示用の文字。
using TutorialKeyLookup = std::function<bool(const std::string& owner, const std::string& id,
                                             std::string& out)>;

// {持ち主:id} を今の割り当てに置き換える。
//   割り当て無し・見つからない → 「（割り当て無し）」
//   書き方が崩れているもの（閉じ括弧が無い・: が無い）→ そのまま残す（書き間違いに気づけるように）
inline std::string TutorialExpandKeys(const std::string& text, const TutorialKeyLookup& lookup)
{
	std::string out;
	out.reserve(text.size());
	size_t i = 0;
	while (i < text.size()) {
		if (text[i] != '{') { out += text[i++]; continue; }

		const size_t close = text.find('}', i + 1);
		if (close == std::string::npos) { out.append(text, i, std::string::npos); break; }

		const std::string inner = text.substr(i + 1, close - i - 1);
		const size_t colon = inner.find(':');
		if (colon == std::string::npos || colon == 0 || colon + 1 >= inner.size()) {
			out.append(text, i, close - i + 1);   // 置き換えの書き方ではない
			i = close + 1;
			continue;
		}

		std::string key;
		if (lookup && lookup(inner.substr(0, colon), inner.substr(colon + 1), key) && !key.empty())
			out += key;
		else
			out += "（割り当て無し）";
		i = close + 1;
	}
	return out;
}

// 見返した時に開くページ（reference の付いた最初のページ。無ければ先頭）
inline int TutorialReferencePage(const std::vector<TutorialPage>& pages)
{
	for (size_t i = 0; i < pages.size(); ++i) if (pages[i].reference) return (int)i;
	return 0;
}
