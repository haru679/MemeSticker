#include "Presets.h"
#include "../platform/FileUtil.h"
#include "Display.h"
#include "../store/StickerStore.h"
#include "Layouts.h"
#include <cstdio>

//   プリセットは「どのレイアウトを出すか」に名前を付けた物。● で出す／しまう。
//   同時にいくつでも出せる（組み合わせて飾る）。出ているかは、中のレイアウトが全部出ているかで決まる
//   （プリセット自身は出ている印を持たない。レイアウトの ● と食い違わないように）。
static bool PresetHas(const Preset& p, const std::string& layoutName) {
	for (const PresetEntry& e : p.layouts) if (e.name == layoutName) return true;
	return false;
}

// 出ているか：見つかる中身が1つ以上あり、それが全部出ている
bool PresetOn(StickerState* st, const Preset& p) {
	bool any = false;
	for (const PresetEntry& e : p.layouts) {
		const int li = FindLayout(st, e.name);
		if (li < 0) continue;
		any = true;
		if (!st->layouts[li].shown) return false;
	}
	return any;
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
	st->presets.push_back(p);
	st->selPreset = (int)st->presets.size() - 1;
	st->presetNameField.text = p.name;
	SavePresets(st);
	st->message = "今の表示を「" + p.name + "」に残しました。名前は上の欄で変えられます";
}

void OverwritePreset(StickerState* st) {
	Preset* p = SelectedPreset(st);
	if (!p) { st->message = "プリセットを選んでください"; return; }
	Preset now = CaptureShown(st);
	if (now.layouts.empty()) { st->message = "出ているレイアウトがありません"; return; }
	p->layouts = now.layouts;
	SavePresets(st);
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
	st->presets.erase(st->presets.begin() + st->selPreset);
	st->selPreset = -1;
	st->presetNameField.text.clear();
	SavePresets(st);
	st->message = "消しました：" + name;
}

void RenamePreset(StickerState* st) {
	Preset* p = SelectedPreset(st);
	if (!p) return;
	const std::string name = Trim(st->presetNameField.text);
	if (name.empty() || name == p->name) { st->presetNameField.text = p->name; return; }
	p->name = name;
	SavePresets(st);
	st->message = "名前を変えました：" + name;
}

// 並び（ホットキーは上から5つ）を動かす。選んでいる物は付いていく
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

// ● とホットキー：出ていなければ中身を全部出す。出ていればしまう。
// しまう時、ほかの出ているプリセットでも使っているレイアウトは残す（組み合わせが崩れないように）
void TogglePreset(StickerState* st, int index) {
	if (index < 0 || index >= (int)st->presets.size()) return;
	const Preset& p = st->presets[index];
	bool any = false;
	for (const PresetEntry& e : p.layouts) if (FindLayout(st, e.name) >= 0) { any = true; break; }
	if (!any) { st->message = "「" + p.name + "」の中のレイアウトが見つかりません"; return; }

	if (!PresetOn(st, p)) {
		for (const PresetEntry& e : p.layouts) {
			const int li = FindLayout(st, e.name);
			if (li < 0) continue;
			Layout& L = st->layouts[li];
			L.layerMode = e.layerMode;
			SetShown(st, L, true);
			ReapplyLayout(st, L);
		}
	}
	else {
		std::vector<bool> otherOn(st->presets.size(), false);   // しまい始める前に決めておく
		for (size_t k = 0; k < st->presets.size(); ++k)
			otherOn[k] = (int)k != index && PresetOn(st, st->presets[k]);
		for (const PresetEntry& e : p.layouts) {
			const int li = FindLayout(st, e.name);
			if (li < 0) continue;
			bool keep = false;
			for (size_t k = 0; k < st->presets.size(); ++k)
				if (otherOn[k] && PresetHas(st->presets[k], e.name)) { keep = true; break; }
			if (!keep) SetShown(st, st->layouts[li], false);
		}
	}
	SyncVisibility(st);
	SaveState(st);
}

// ホットキーの文字（上から5つだけ。割り当てが無ければ空）
std::string PresetHotkeyText(StickerState* st, int index) {
	if (index < 0 || index >= kPresetHotkeys || !st->host->system->GetHotkeyText) return std::string();
	char id[16], buf[64] = {};
	sprintf_s(id, "preset%d", index + 1);
	if (!st->host->system->GetHotkeyText(st->host->host, "StickerPlugin", id, buf, (int)sizeof(buf))) return std::string();
	return buf;
}
