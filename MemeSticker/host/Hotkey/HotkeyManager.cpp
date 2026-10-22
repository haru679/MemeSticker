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
    return LoadFromText(ss.str(), owner);
}

// hotkey.json の中身を読んで一覧へ加える（ファイルを開く所と分けて、テストから呼べるようにした）。
int HotkeyManager::LoadFromText(const std::string& text, int owner)
{
    Json j;
    j.Parse(text);   // 壊れていても読めた分は使う

    const int n = j.ArrayCount("hotkeys");
    int added = 0;
    for (int i = 0; i < n; ++i) {
        const std::string p = "hotkeys." + std::to_string(i) + ".";

        HotkeyEntry e;
        e.owner = owner;
        e.id = j.GetString(p + "id");
        if (e.id.empty()) continue;            // id が無いものは扱えない

        // 開発用の項目は、開発者モードでなければ一覧に入れない
        e.debug = j.GetBool(p + "debug", false);
        if (e.debug && !m_devMode) continue;

        e.name = j.GetString(p + "name");
        if (e.name.empty()) e.name = e.id;     // 表示名が無ければ id で代用
        e.desc = j.GetString(p + "desc");      // 説明は省略できる（無ければ詳細欄に出さない）

        e.defaultCombo = HotkeyParse(j.GetString(p + "key"));
        e.combo = e.defaultCombo;              // 設定の上書きは後で当てる
        e.whileStopped = j.GetBool(p + "whileStopped", false);
        // 既定は流す。同時に鳴ると困る項目だけ作者が exclusive を立てる。
        e.exclusive = j.GetBool(p + "exclusive", false);
        e.deliverOnStart = j.GetBool(p + "deliverOnStart", false);

        Add(e);
        ++added;
    }
    return added;
}

// config を当てる。書かれている項目だけを上書きし、無い項目は既定のまま残す。
int HotkeyManager::ApplyOverrides(const std::wstring& path, int owner)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return 0;                       // 変更されていない＝既定のまま

    std::stringstream ss;
    ss << f.rdbuf();

    Json j;
    j.Parse(ss.str());

    const int n = j.ArrayCount("hotkeys");
    int applied = 0;
    for (int i = 0; i < n; ++i) {
        const std::string p = "hotkeys." + std::to_string(i) + ".";
        const std::string id = j.GetString(p + "id");
        if (id.empty()) continue;

        // "key" が空文字なら「割り当てを消した」。項目が無いのとは意味が違う。
        if (SetCombo(owner, id, HotkeyParse(j.GetString(p + "key")))) ++applied;
    }
    return applied;
}

// 既定と違う項目だけを書き出す。全部が既定ならファイルを作らない。
bool HotkeyManager::SaveOverrides(const std::wstring& path, int owner) const
{
    std::string body;
    for (const HotkeyEntry& e : m_entries) {
        if (e.owner != owner) continue;
        if (e.combo == e.defaultCombo) continue;   // 既定のままなら書かない

        if (!body.empty()) body += ",\n";
        body += "    { \"id\": \"" + e.id + "\", \"key\": \""
              + HotkeyToString(e.combo) + "\" }";
    }

    if (body.empty()) {
        DeleteFileW(path.c_str());   // 全部既定に戻った＝差分は不要
        return true;
    }

    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << "{\n  \"hotkeys\": [\n" << body << "\n  ]\n}\n";
    return true;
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

// 重なり具合を答える。一覧の順（＝owner順、基盤が先頭）で前から見て、
// 自分より前に「止める」項目があれば、自分はもう発動しない。
HotkeyManager::HotkeyConflict HotkeyManager::Conflict(int owner, const std::string& id) const
{
	HotkeyConflict r;
	const HotkeyEntry* self = Find(owner, id);
	if (!self || !self->combo.IsAssigned()) return r;

	bool reachedSelf = false;
	for (const HotkeyEntry& e : m_entries) {
		const bool isSelf = (e.owner == owner && e.id == id);
		if (isSelf) { reachedSelf = true; continue; }
		if (!e.combo.IsAssigned() || !(e.combo == self->combo)) continue;

		r.shared = true;
		// 自分より前にある「止める」項目 → 自分は発動しない
		if (!reachedSelf && e.exclusive && r.blockedBy.empty()) {
			r.blocked = true;
			r.blockedBy = e.name;
		}
	}
	if (r.shared && self->exclusive) r.blocking = true;
	return r;
}
