//============================================================
// Hotkey — ホットキーの「キーの組み合わせ」を表す型と、
//          人が読める文字列（"Ctrl+Alt+Q"）との相互変換。
//
//   設定ファイルには文字列で書く（人が編集でき、UIにもそのまま出せる）。
//   判定はコードで行うので、読み込み時に1度だけ変換する。
//
//   記号キーは配列（日本語/英語）で刻印が変わるため、設定には配列に依らない
//   名前（OEM1 / OEMPlus など）で書く。UIに出す時だけ、今の配列での文字に
//   直す（HotkeyDisplayName）。こうすると設定を別の配列の環境へ持って行っても
//   同じ物理キーを指したままになる。
//
//   なお "!" のような文字は独立したキーではなく Shift+1 の結果なので、
//   設定では Shift+1 と書く（キーボードから来るのは常に 1 のキーコード）。
//
//   純粋な文字列・数値処理なので Windows 非依存。単体で検証できる。
//============================================================
#pragma once
#include <string>
#include <cstring>

// 修飾キー。組み合わせるのでビットで持つ。
enum HotkeyMod {
	kHotkeyModNone = 0,
	kHotkeyModCtrl = 1 << 0,
	kHotkeyModAlt = 1 << 1,
	kHotkeyModShift = 1 << 2,
};

// キーの組み合わせ。vk==0 は「割り当て無し」を表す。
struct HotkeyCombo {
	int mods = kHotkeyModNone;
	int vk = 0;

	bool IsAssigned() const { return vk != 0; }
	bool operator==(const HotkeyCombo& o) const { return mods == o.mods && vk == o.vk; }
	bool operator!=(const HotkeyCombo& o) const { return !(*this == o); }
};

//------------------------------------------------------------
// 主キーの名前 ⇔ 仮想キーコード
//   設定に書ける範囲はここで決まる。使う見込みの薄い記号キーまでは持たず、
//   文字・数字・ファンクション・矢印・よく使う特殊キーに絞る。
//------------------------------------------------------------
struct HotkeyKeyName { const char* name; int vk; };

inline const HotkeyKeyName* HotkeyKeyTable(int& count) {
	static const HotkeyKeyName table[] = {
		{ "Space",     0x20 }, { "Enter",  0x0D }, { "Esc",    0x1B },
		{ "Tab",       0x09 }, { "Back",   0x08 }, { "Delete", 0x2E },
		{ "Insert",    0x2D }, { "Home",   0x24 }, { "End",    0x23 },
		{ "PageUp",    0x21 }, { "PageDown", 0x22 },
		{ "Left",      0x25 }, { "Up",     0x26 },
		{ "Right",     0x27 }, { "Down",   0x28 },
		{ "F1",  0x70 }, { "F2",  0x71 }, { "F3",  0x72 }, { "F4",  0x73 },
		{ "F5",  0x74 }, { "F6",  0x75 }, { "F7",  0x76 }, { "F8",  0x77 },
		{ "F9",  0x78 }, { "F10", 0x79 }, { "F11", 0x7A }, { "F12", 0x7B },

		// 記号キー。刻印は配列で変わるので、ここでは物理キーの名前で持つ。
		//   日本語配列 / 英語配列 の順に併記
		{ "OEM1",      0xBA },   // :*  / ;:
		{ "OEMPlus",   0xBB },   // ;+  / =+
		{ "OEMComma",  0xBC },   // ,<  / ,<
		{ "OEMMinus",  0xBD },   // -=  / -_
		{ "OEMPeriod", 0xBE },   // .>  / .>
		{ "OEM2",      0xBF },   // /?  / /?
		{ "OEM3",      0xC0 },   // @`  / `~
		{ "OEM4",      0xDB },   // [{  / [{
		{ "OEM5",      0xDC },   // \\|  / \\|
		{ "OEM6",      0xDD },   // ]}  / ]}
		{ "OEM7",      0xDE },   // ^~  / '"
		{ "OEM102",    0xE2 },   // \\_  （日本語配列のみ）
	};
	count = (int)(sizeof(table) / sizeof(table[0]));
	return table;
}

// 大文字小文字を無視して比べる
inline bool HotkeyEqualsNoCase(const std::string& a, const char* b) {
	size_t i = 0;
	for (; i < a.size() && b[i]; ++i) {
		char x = a[i], y = b[i];
		if (x >= 'a' && x <= 'z') x = (char)(x - 'a' + 'A');
		if (y >= 'a' && y <= 'z') y = (char)(y - 'a' + 'A');
		if (x != y) return false;
	}
	return i == a.size() && b[i] == '\0';
}

// 主キーの名前 → 仮想キーコード（0=不明）
inline int HotkeyVkFromName(const std::string& name) {
	if (name.empty()) return 0;

	// 1文字なら英数字そのもの（A-Z / 0-9）
	if (name.size() == 1) {
		const char c = name[0];
		if (c >= 'a' && c <= 'z') return c - 'a' + 'A';
		if (c >= 'A' && c <= 'Z') return c;
		if (c >= '0' && c <= '9') return c;
		return 0;
	}
	int n = 0;
	const HotkeyKeyName* t = HotkeyKeyTable(n);
	for (int i = 0; i < n; ++i)
		if (HotkeyEqualsNoCase(name, t[i].name)) return t[i].vk;
	return 0;
}

// 仮想キーコード → 主キーの名前（空=不明）
inline std::string HotkeyNameFromVk(int vk) {
	if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
		return std::string(1, (char)vk);
	int n = 0;
	const HotkeyKeyName* t = HotkeyKeyTable(n);
	for (int i = 0; i < n; ++i)
		if (t[i].vk == vk) return t[i].name;
	return std::string();
}

//------------------------------------------------------------
// 文字列 ⇔ 組み合わせ
//   "Ctrl+Alt+Q" のように '+' で繋ぐ。空文字は「割り当て無し」。
//   読めない指定は割り当て無しとして扱う（設定の書き間違いで落とさない）。
//------------------------------------------------------------
inline HotkeyCombo HotkeyParse(const std::string& text) {
	HotkeyCombo c;
	std::string token;

	auto apply = [&](const std::string& t) {
		if (t.empty()) return;
		if (HotkeyEqualsNoCase(t, "Ctrl") || HotkeyEqualsNoCase(t, "Control"))
			c.mods |= kHotkeyModCtrl;
		else if (HotkeyEqualsNoCase(t, "Alt"))
			c.mods |= kHotkeyModAlt;
		else if (HotkeyEqualsNoCase(t, "Shift"))
			c.mods |= kHotkeyModShift;
		else
			c.vk = HotkeyVkFromName(t);   // 主キーは最後のものが残る
		};

	for (char ch : text) {
		if (ch == '+') { apply(token); token.clear(); }
		else if (ch != ' ') token += ch;
	}
	apply(token);

	if (c.vk == 0) c.mods = kHotkeyModNone;   // 主キーが無ければ割り当て無し
	return c;
}

// 組み合わせ → 文字列（割り当て無しなら空文字）
inline std::string HotkeyToString(const HotkeyCombo& c) {
	if (!c.IsAssigned()) return std::string();
	std::string s;
	if (c.mods & kHotkeyModCtrl)  s += "Ctrl+";
	if (c.mods & kHotkeyModAlt)   s += "Alt+";
	if (c.mods & kHotkeyModShift) s += "Shift+";
	const std::string k = HotkeyNameFromVk(c.vk);
	if (k.empty()) return std::string();      // 名前が付かないキーは扱わない
	return s + k;
}

//------------------------------------------------------------
// 表示用の名前
//   設定では配列に依らない名前（OEM1 等）で持つが、人に見せる時は
//   今のキーボードで実際に刻印されている文字に直す。
//   環境に問い合わせるので Windows 専用。純粋な変換部分とは分けてある。
//------------------------------------------------------------
#ifdef _WIN32
#include <windows.h>

// 主キー1つの表示名。記号キーは今の配列での文字にする。
// 取れなければ内部名（OEM1 等）をそのまま返す。
inline std::string HotkeyDisplayKeyName(int vk) {
	const std::string internal = HotkeyNameFromVk(vk);

	// 記号キーだけ、今の配列での文字を問い合わせる
	if (internal.compare(0, 3, "OEM") == 0) {
		const UINT ch = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR);
		// 上位ビットは「デッドキー」の印なので落とす
		const wchar_t w = (wchar_t)(ch & 0x7FFF);
		if (w > 32) {
			char buf[8] = {};
			const int n = WideCharToMultiByte(CP_UTF8, 0, &w, 1, buf, sizeof(buf) - 1,
				nullptr, nullptr);
			if (n > 0) return std::string(buf, n);
		}
	}
	return internal;
}

// 組み合わせ全体の表示名（"Ctrl+Alt+;" など）。
inline std::string HotkeyDisplayString(const HotkeyCombo& c) {
	if (!c.IsAssigned()) return std::string();
	std::string s;
	if (c.mods & kHotkeyModCtrl)  s += "Ctrl+";
	if (c.mods & kHotkeyModAlt)   s += "Alt+";
	if (c.mods & kHotkeyModShift) s += "Shift+";
	const std::string k = HotkeyDisplayKeyName(c.vk);
	if (k.empty()) return std::string();
	return s + k;
}
#endif // _WIN32
