#include "Presets.h"
#include "../platform/FileUtil.h"
#include "Display.h"
#include "../store/StickerStore.h"
#include "Layouts.h"
#include <cstdio>

//   プリセットは「どのレイアウトを出すか」に名前を付けた物。1つずつ切り替える。
//   ● を押すと、そのプリセットのレイアウトだけを出し、ほかのレイアウトはしまう。
//   今のプリセットは名前で1つだけ持つ（activePreset）。表示から逆算はしない
//   （中身が重なる2つのプリセットが、両方「出ている」に見えないように）。
static bool PresetHas(const Preset& p, const std::string& layoutName) {
	for (const PresetEntry& e : p.layouts) if (e.name == layoutName) return true;
	return false;
}

// 今のプリセットか
bool PresetOn(StickerState* st, const Preset& p) {
	return !st->activePreset.empty() && p.name == st->activePreset;
}

// 今のプリセットを出した後に、レイアウトを手で出し入れしたか（一覧で名前に「*」を付ける）
bool PresetChanged(StickerState* st, const Preset& p) {
	if (!PresetOn(st, p)) return false;
	for (const PresetEntry& e : p.layouts) {
		const int li = FindLayout(st, e.name);
		if (li >= 0 && !st->layouts[li].shown) return true;
	}
	for (const Layout& L : st->layouts)
		if (!L.draft && L.shown && !PresetHas(p, L.name)) return true;
	return false;
}

static Preset CaptureShown(StickerState* st) {
	Preset p;
	for (const Layout& L : st->layouts)
		if (!L.draft && L.shown) p.layouts.push_back(PresetEntry{ L.name, L.layerMode });
	return p;
}

Preset* SelectedPreset(StickerState* st) {
	const int i = st->selPreset;
	return (i >= 0 && i < (int)st->presets.size()) ? &st->presets[i] : nullptr;
}

// ホットキーの id（名前を変えても、並べ替えても変わらない番号から作る）
static std::string PresetHotkeyId(const Preset& p) {
	return "preset." + std::to_string(p.hk);
}

// 基盤に知らせておく（足し直すと名前だけ入れ替わり、付いているキーはそのまま）。
// キーが付くまではキー設定の一覧に出さない：「キーを付ける」で付けた物だけが並ぶ
static void RegisterPresetHotkey(StickerState* st, const Preset& p) {
	if (!st->host->system->AddHotkey) return;
	const std::string name = "ステッカー：" + p.name;
	const std::string desc = "ステッカーのプリセット「" + p.name + "」に切り替えます。今のプリセットなら、しまいます。";
	st->host->system->AddHotkey(st->host->host, PresetHotkeyId(p).c_str(), name.c_str(), desc.c_str(), "",
		MS_HOTKEY_HIDE_UNASSIGNED);
}

void RegisterPresetHotkeys(StickerState* st) {
	for (const Preset& p : st->presets) RegisterPresetHotkey(st, p);
}

void OpenPresetHotkey(StickerState* st, int index) {
	if (index < 0 || index >= (int)st->presets.size()) return;
	// 新しく付けるなら、付いている数を確かめる（変えるだけなら数は増えない）
	if (PresetHotkeyText(st, index).empty()) {
		int used = 0;
		for (int i = 0; i < (int)st->presets.size(); ++i) if (!PresetHotkeyText(st, i).empty()) ++used;
		if (used >= kPresetHotkeyMax) {
			st->message = "プリセットのキーは " + std::to_string(kPresetHotkeyMax) + " 個までです（使わないキーをキー設定で Clear してください）";
			return;
		}
	}
	if (!st->host->system->OpenHotkeySettings
		|| !st->host->system->OpenHotkeySettings(st->host->host, PresetHotkeyId(st->presets[index]).c_str()))
		st->message = "キー設定を開けませんでした（基盤のキー設定から付けられます）";
}

int PresetIndexOfHotkey(StickerState* st, const char* id) {
	if (!id) return -1;
	for (int i = 0; i < (int)st->presets.size(); ++i)
		if (PresetHotkeyId(st->presets[i]) == id) return i;
	return -1;
}

static std::string UniquePresetName(StickerState* st, const std::string& base) {
	auto used = [&](const std::string& n) {
		for (const Preset& p : st->presets) if (p.name == n) return true;
		return false;
	};
	std::string name = base;
	for (int n = 2; used(name); ++n) name = base + " " + std::to_string(n);
	return name;
}

void AddPreset(StickerState* st) {
	if ((int)st->presets.size() >= kPresetMax) { st->message = "プリセットは " + std::to_string(kPresetMax) + " 個までです"; return; }
	Preset p = CaptureShown(st);
	if (p.layouts.empty()) { st->message = "出ているレイアウトがありません。レイアウトのタブで ● を押して出してから残してください"; return; }
	p.name = UniquePresetName(st, "プリセット " + std::to_string(st->presets.size() + 1));
	for (const Preset& q : st->presets) if (q.hk > p.hk) p.hk = q.hk;
	++p.hk;   // 使ったことの無い番号（消した物の番号は使い回さない。付けたキーが別の物に移らないように）
	st->presets.push_back(p);
	RegisterPresetHotkey(st, p);
	st->selPreset = (int)st->presets.size() - 1;
	st->presetNameField.text = p.name;
	st->activePreset = p.name;   // 今の表示そのものなので、今のプリセットになる
	SavePresets(st);
	SaveState(st);
	st->message = "今の表示を「" + p.name + "」に残しました。名前は上の欄で変えられます";
}

void OverwritePreset(StickerState* st) {
	Preset* p = SelectedPreset(st);
	if (!p) { st->message = "プリセットを選んでください"; return; }
	Preset now = CaptureShown(st);
	if (now.layouts.empty()) { st->message = "出ているレイアウトがありません"; return; }
	p->layouts = now.layouts;
	st->activePreset = p->name;  // 今の表示で上書きしたので、今のプリセットになる
	SavePresets(st);
	SaveState(st);
	st->message = "今の表示で「" + p->name + "」を上書きしました";
}

void DeletePreset(StickerState* st) {
	Preset* p = SelectedPreset(st);
	if (!p) { st->message = "プリセットを選んでください"; return; }
	const std::string name = p->name;
	if (!ArmOrFire(st, st->btnPresetDelete, st->managerHostId)) {
		st->message = "もう一度押すと「" + name + "」を消します（中のレイアウトは消えません）";
		return;
	}
	if (st->host->system->RemoveHotkey) st->host->system->RemoveHotkey(st->host->host, PresetHotkeyId(*p).c_str());
	st->presets.erase(st->presets.begin() + st->selPreset);
	st->selPreset = -1;
	st->presetNameField.text.clear();
	if (st->activePreset == name) st->activePreset.clear();   // 出ているレイアウトはそのまま
	SavePresets(st);
	SaveState(st);
	st->message = "消しました：" + name;
}

void RenamePreset(StickerState* st) {
	Preset* p = SelectedPreset(st);
	if (!p) return;
	const std::string name = Trim(st->presetNameField.text);
	if (name.empty() || name == p->name) { st->presetNameField.text = p->name; return; }
	if (st->activePreset == p->name) st->activePreset = name;
	p->name = name;
	RegisterPresetHotkey(st, *p);   // キー設定の一覧の名前も変える
	SavePresets(st);
	SaveState(st);
	st->message = "名前を変えました：" + name;
}

// 並びを動かす。選んでいる物は付いていく（ホットキーはプリセットに付いているので動かない）
void MovePresetOrder(StickerState* st, int from, int to) {
	const int n = (int)st->presets.size();
	if (from == to || from < 0 || to < 0 || from >= n || to >= n) return;
	int& i = st->selPreset;
	if (i == from) i = to;
	else if (from < i && i <= to) --i;
	else if (to <= i && i < from) ++i;
	UiMoveItem(st->presets, from, to);
	SavePresets(st);
}

// ● とホットキー：今のプリセットでなければ、そのプリセットに切り替える（中身だけを出し、ほかはしまう）。
// 今のプリセットなら、中身をしまって、どれでもない状態にする
void TogglePreset(StickerState* st, int index) {
	if (index < 0 || index >= (int)st->presets.size()) return;
	const Preset& p = st->presets[index];
	bool any = false;
	for (const PresetEntry& e : p.layouts) if (FindLayout(st, e.name) >= 0) { any = true; break; }
	if (!any) { st->message = "「" + p.name + "」の中のレイアウトが見つかりません"; return; }

	if (PresetOn(st, p)) {
		for (const PresetEntry& e : p.layouts) {
			const int li = FindLayout(st, e.name);
			if (li >= 0) SetShown(st, st->layouts[li], false);
		}
		st->activePreset.clear();
	}
	else {
		for (Layout& L : st->layouts)
			if (!L.draft && L.shown && !PresetHas(p, L.name)) SetShown(st, L, false);
		for (const PresetEntry& e : p.layouts) {
			const int li = FindLayout(st, e.name);
			if (li < 0) continue;
			Layout& L = st->layouts[li];
			L.layerMode = e.layerMode;
			SetShown(st, L, true);
			ReapplyLayout(st, L);
		}
		st->activePreset = p.name;
	}
	SyncVisibility(st);
	SaveState(st);
}

// ホットキーの文字（割り当てが無ければ空）
std::string PresetHotkeyText(StickerState* st, int index) {
	if (index < 0 || index >= (int)st->presets.size() || !st->host->system->GetHotkeyText) return std::string();
	char buf[64] = {};
	const std::string id = PresetHotkeyId(st->presets[index]);
	if (!st->host->system->GetHotkeyText(st->host->host, "StickerPlugin", id.c_str(), buf, (int)sizeof(buf))) return std::string();
	return buf;
}
