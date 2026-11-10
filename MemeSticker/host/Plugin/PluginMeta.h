//============================================================
// PluginMeta — plugin.json の「中身の注意」と「許可」を読む・見せる
//
//   contentTags … 苦手な人が避けられるように、作者が中身を申告する（キットの利用規約で必須）。
//                 基盤はタグを見せ、利用者が「読み込まない」と決めたタグのプラグインは読み込まない。
//                 中身そのものを禁止する物ではない。申告しない物を基盤は見分けられない。
//   permissions … 作者が、開発者・利用者にしてよいことを決める（紹介・同梱・改変・動画）。
//                 書いていない項目は「させない」。permissions 自体が無い物（公式など）は見せない。
//   ファイルに触らない計算だけなので、GoogleTestで単体検証できる。
//============================================================
#pragma once
#include <string>
#include <vector>
#include "Json.h"

namespace PluginMeta {

	// 基盤が知っているタグ。並びは設定画面の並び
	struct TagInfo {
		const char* tag;
		const char* label;       // 一覧・詳細に出す名前
		const char* longLabel;   // 設定画面の項目名
		bool blockedByDefault;   // 既定で「読み込まない」
	};
	inline const TagInfo* KnownTags(int& count) {
		static const TagInfo tags[] = {
			{ "sexual",            "性的表現",   "性的表現",                 true  },
			{ "violence",          "暴力・流血", "暴力・流血",               false },
			{ "politics_religion", "政治・宗教", "政治・宗教",               false },
			{ "intense",           "激しい演出", "激しい演出（光・音など）", false },
		};
		count = (int)(sizeof(tags) / sizeof(tags[0]));
		return tags;
	}

	inline std::string Lower(std::string s) {
		for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
		return s;
	}

	// 表示名。知らないタグは書かれた文字のまま
	inline std::string Label(const std::string& tag) {
		int n = 0;
		const TagInfo* t = KnownTags(n);
		for (int i = 0; i < n; ++i) if (tag == t[i].tag) return t[i].label;
		return tag;
	}

	// "contentTags": ["Violence", "intense"] → 小文字にして、重なりと空を除く
	inline std::vector<std::string> ReadTags(const Json& meta) {
		std::vector<std::string> out;
		const int n = meta.ArrayCount("contentTags");
		for (int i = 0; i < n; ++i) {
			const std::string t = Lower(meta.GetString("contentTags." + std::to_string(i)));
			if (t.empty()) continue;
			bool seen = false;
			for (const std::string& o : out) if (o == t) seen = true;
			if (!seen) out.push_back(t);
		}
		return out;
	}

	// tags の中で、blocked に入っている最初の物（無ければ空）
	inline std::string FirstBlocked(const std::vector<std::string>& tags, const std::vector<std::string>& blocked) {
		for (const std::string& t : tags)
			for (const std::string& b : blocked)
				if (t == b) return t;
		return std::string();
	}

	// タグを並べた表示（"暴力・流血　激しい演出"）
	inline std::string JoinLabels(const std::vector<std::string>& tags) {
		std::string s;
		for (const std::string& t : tags) { if (!s.empty()) s += "　"; s += Label(t); }
		return s;
	}

	struct Permissions {
		bool declared = false;   // permissions が書かれていたか（無ければ見せない）
		bool showcase = false, bundle = false, modify = false, video = false;
	};
	inline Permissions ReadPermissions(const Json& meta) {
		Permissions p;
		const char* keys[] = { "permissions.showcase", "permissions.bundle", "permissions.modify", "permissions.video" };
		for (const char* k : keys) if (meta.Has(k)) p.declared = true;
		p.showcase = meta.GetBool("permissions.showcase", false);
		p.bundle   = meta.GetBool("permissions.bundle", false);
		p.modify   = meta.GetBool("permissions.modify", false);
		p.video    = meta.GetBool("permissions.video", false);
		return p;
	}
	// ランチャーの詳細に出す短い表示（"動画○ 改変×"）。
	// 利用者に関係する動画・改変だけ。紹介・同梱は基盤の開発者だけが見る物なので出さない
	inline std::string PermissionsText(const Permissions& p) {
		if (!p.declared) return std::string();
		auto mark = [](bool b) { return b ? "○" : "×"; };
		return std::string("動画") + mark(p.video) + " 改変" + mark(p.modify);
	}

	// 設定に書く形（"sexual,violence"）と、その読み戻し
	inline std::string JoinTags(const std::vector<std::string>& tags) {
		std::string s;
		for (const std::string& t : tags) { if (!s.empty()) s += ","; s += t; }
		return s;
	}
	inline std::vector<std::string> SplitTags(const std::string& text) {
		std::vector<std::string> out;
		std::string cur;
		auto flush = [&]() {
			std::string t = Lower(cur);
			cur.clear();
			while (!t.empty() && t.front() == ' ') t.erase(t.begin());
			while (!t.empty() && t.back() == ' ') t.pop_back();
			if (t.empty()) return;
			for (const std::string& o : out) if (o == t) return;
			out.push_back(t);
		};
		for (char c : text) { if (c == ',') flush(); else cur += c; }
		flush();
		return out;
	}
	// 既定で「読み込まない」タグ
	inline std::vector<std::string> DefaultBlocked() {
		std::vector<std::string> out;
		int n = 0;
		const TagInfo* t = KnownTags(n);
		for (int i = 0; i < n; ++i) if (t[i].blockedByDefault) out.push_back(t[i].tag);
		return out;
	}
}
