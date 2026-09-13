#include "HotkeyManager.h"
#include "Json.h"
#include <fstream>
#include <sstream>

HotkeyEntry* HotkeyManager::Find(int owner, const std::string& id)
{
	for (HotkeyEntry& e : m_entries)
		if (e.owner == owner && e.id == id) return &e;
	return nullptr;
}

const HotkeyEntry* HotkeyManager::Find(int owner, const std::string& id) const
{
	for (const HotkeyEntry& e : m_entries)
		if (e.owner == owner && e.id == id) return &e;
	return nullptr;
}

void HotkeyManager::Add(const HotkeyEntry& e)
{
	if (HotkeyEntry* p = Find(e.owner, e.id)) { *p = e; return; }
	m_entries.push_back(e);
}

// hotkey.json を読んで一覧へ加える。
// 「このファイルがあるかどうか」でホットキーの有無を判定するので、
// 無い場合は何もせず 0 を返す（走査の対象から外れる）。
int HotkeyManager::LoadFromFile(const std::wstring& path, int owner)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return 0;

    std::stringstream ss;
    ss << f.rdbuf();

    Json j;
    j.Parse(ss.str());   // 壊れていても読めた分は使う

    const int n = j.ArrayCount("hotkeys");
    int added = 0;
    for (int i = 0; i < n; ++i) {
        const std::string p = "hotkeys." + std::to_string(i) + ".";

        HotkeyEntry e;
        e.owner = owner;
        e.id = j.GetString(p + "id");
        if (e.id.empty()) continue;            // id が無いものは扱えない

        e.name = j.GetString(p + "name");
        if (e.name.empty()) e.name = e.id;     // 表示名が無ければ id で代用

        e.defaultCombo = HotkeyParse(j.GetString(p + "key"));
        e.combo = e.defaultCombo;              // 設定の上書きは後で当てる
        e.whileStopped = j.GetBool(p + "whileStopped", false);

        Add(e);
        ++added;
    }
    return added;
}

void HotkeyManager::RemoveByOwner(int owner)
{
	for (size_t i = 0; i < m_entries.size(); ) {
		if (m_entries[i].owner == owner) m_entries.erase(m_entries.begin() + i);
		else ++i;
	}
}

std::vector<HotkeyFired> HotkeyManager::TakeFired()
{
	std::vector<HotkeyFired> out;
	out.swap(m_fired);
	return out;
}

bool HotkeyManager::SetCombo(int owner, const std::string& id, const HotkeyCombo& c)
{
	HotkeyEntry* p = Find(owner, id);
	if (!p) return false;
	p->combo = c;
	return true;
}

bool HotkeyManager::ResetCombo(int owner, const std::string& id)
{
	HotkeyEntry* p = Find(owner, id);
	if (!p) return false;
	p->combo = p->defaultCombo;
	return true;
}

bool HotkeyManager::IsConflicting(int owner, const std::string& id) const
{
	const HotkeyEntry* self = Find(owner, id);
	if (!self || !self->combo.IsAssigned()) return false;

	for (const HotkeyEntry& e : m_entries) {
		if (e.owner == owner && e.id == id) continue;   // 自分は数えない
		if (e.combo.IsAssigned() && e.combo == self->combo) return true;
	}
	return false;
}
