//============================================================
// UpdateCore — 更新と引き継ぎの決まり（ファイルに触らない計算だけ）
//
//   ・zip の中の名前を、安全な相対パスにそろえる（".." や絶対パスで外へ出させない）
//   ・zip の根を探す（全部入り＝release.json のある所／プラグイン1つ＝plugin.json のある所）
//   ・置かない物（user・前の版の config・更新の作業場所・backup）を見分ける
//   ・置き先がどのプラグインの物か（plugins/<フォルダ>/…）を見分ける
//   ・release.json を読む、版を比べる
//   ・引き継ぎの zip の中の名前から、持ち主（_host か プラグインの name）を出す
//   GoogleTestで単体検証できる。
//============================================================
#pragma once
#include <cstdlib>
#include <string>
#include <vector>
#include "Json.h"

namespace UpdateCore {

	inline std::string Lower(std::string s) {
		for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
		return s;
	}

	// zip の中の名前を '/' 区切りの相対パスにそろえる。外へ出る物・絶対パスは false。
	// フォルダの印（末尾の '/'）は取る
	inline bool Normalize(const std::string& raw, std::string& out) {
		std::string s = raw;
		for (char& c : s) if (c == '\\') c = '/';
		while (!s.empty() && s.back() == '/') s.pop_back();
		if (s.empty() || s[0] == '/' || s.find(':') != std::string::npos) return false;
		size_t start = 0;
		while (start <= s.size()) {
			const size_t end = s.find('/', start);
			const std::string part = s.substr(start, end == std::string::npos ? std::string::npos : end - start);
			if (part.empty() || part == "." || part == "..") return false;
			if (end == std::string::npos) break;
			start = end + 1;
		}
		out = s;
		return true;
	}

	inline std::string FirstPart(const std::string& rel) {
		const size_t p = rel.find('/');
		return p == std::string::npos ? rel : rel.substr(0, p);
	}

	// zip の根。kFull＝基盤の全部入り（release.json）、kPlugin＝プラグイン1つ（plugin.json）
	enum Kind { kNone, kFull, kPlugin };
	struct Root { Kind kind = kNone; std::string prefix; };   // prefix は "" か "MemeSticker/"

	// 根は浅い所（zip の直下か、その下の1段）だけ探す（中のプラグインの plugin.json を拾わないように）
	inline Root FindRoot(const std::vector<std::string>& names) {
		Root best;
		int bestDepth = 99;
		for (const std::string& n : names) {
			const size_t slash = n.rfind('/');
			const std::string file = slash == std::string::npos ? n : n.substr(slash + 1);
			const std::string dir = slash == std::string::npos ? std::string() : n.substr(0, slash + 1);
			int depth = 0;
			for (char c : dir) if (c == '/') ++depth;
			if (depth > 1) continue;
			const std::string lf = Lower(file);
			Kind k = kNone;
			if (lf == "release.json") k = kFull;
			else if (lf == "plugin.json") k = kPlugin;
			else continue;
			// 全部入りを優先（同じ深さに両方あれば release.json）
			if (depth < bestDepth || (depth == bestDepth && k == kFull && best.kind != kFull)) {
				best.kind = k;
				best.prefix = dir;
				bestDepth = depth;
			}
		}
		return best;
	}

	// 更新で置かない物。ユーザーの物と、更新・引き継ぎの作業場所
	inline bool IsProtected(const std::string& target) {
		const std::string first = Lower(FirstPart(target));
		return first == "user" || first == "config" || first == "backup"
			|| first == "_update_new" || first == "_update_old"
			|| Lower(target) == "release.json";
	}

	// 置き先がプラグインの物なら、そのフォルダ名（plugins/<これ>/…）。基盤の物なら ""
	inline std::string PluginFolderOf(const std::string& target) {
		if (Lower(FirstPart(target)) != "plugins") return std::string();
		const std::string rest = target.substr(target.find('/') + 1);
		if (rest.find('/') == std::string::npos) return std::string();   // plugins 直下のファイルは基盤の物
		return FirstPart(rest);
	}

	// プラグインのフォルダ名に使える名前か（区切り・親フォルダを含まない）
	inline bool SafeFolderName(const std::string& s) {
		if (s.empty() || s == "." || s == "..") return false;
		for (char c : s) if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') return false;
		return true;
	}

	struct Release {
		std::string app, version;
		struct Plugin { std::string name, version; };
		std::vector<Plugin> plugins;
	};
	inline bool ParseRelease(const std::string& text, Release& out) {
		Json j;
		j.Parse(text);
		out.app = j.GetString("app");
		out.version = j.GetString("version");
		out.plugins.clear();
		const int n = j.ArrayCount("plugins");
		for (int i = 0; i < n; ++i) {
			const std::string k = "plugins." + std::to_string(i) + ".";
			out.plugins.push_back({ j.GetString(k + "name"), j.GetString(k + "version") });
		}
		return out.app == "MemeSticker" && !out.version.empty();
	}

	// 版を比べる（"1.10.0" > "1.9.0"）。数でない所は 0。a<b なら負
	inline int CompareVersion(const std::string& a, const std::string& b) {
		size_t i = 0, j = 0;
		while (i < a.size() || j < b.size()) {
			long x = 0, y = 0;
			while (i < a.size() && a[i] != '.') { if (a[i] >= '0' && a[i] <= '9') x = x * 10 + (a[i] - '0'); ++i; }
			while (j < b.size() && b[j] != '.') { if (b[j] >= '0' && b[j] <= '9') y = y * 10 + (b[j] - '0'); ++j; }
			if (x != y) return x < y ? -1 : 1;
			if (i < a.size()) ++i;
			if (j < b.size()) ++j;
		}
		return 0;
	}

	inline int MajorOf(const std::string& v) { return std::atoi(v.c_str()); }

	// 引き継ぎの zip の中の名前（user/…）から持ち主を出す。
	//   user/config/<o>/… → o（基盤は "_host"）　user/data/<o>/… → o　それ以外 → ""
	inline std::string TransferOwnerOf(const std::string& rel) {
		std::string s = rel;
		if (Lower(FirstPart(s)) != "user") return std::string();
		s = s.find('/') == std::string::npos ? std::string() : s.substr(s.find('/') + 1);
		const std::string kind = Lower(FirstPart(s));
		if (kind != "config" && kind != "data") return std::string();
		if (s.find('/') == std::string::npos) return std::string();
		s = s.substr(s.find('/') + 1);
		if (s.find('/') == std::string::npos) return std::string();   // 持ち主のフォルダの中の物だけ
		return FirstPart(s);
	}
}
