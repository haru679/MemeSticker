#include "HotkeyManager.h"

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
