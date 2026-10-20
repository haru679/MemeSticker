#include "FontLibrary.h"
#include <cwctype>

namespace {
	// パスを比べるための形（Windows のパスは大文字小文字を区別しない。区切りも揃える）
	std::wstring KeyOf(const std::wstring& path) {
		std::wstring k = path;
		for (wchar_t& c : k) {
			if (c == L'/') c = L'\\';
			c = (wchar_t)std::towlower(c);
		}
		return k;
	}
}

void FontLibrary::Init(FontManager* hostFont, const std::wstring& hostFontPath, FontUploader uploader, void* user)
{
	m_host = hostFont;
	m_hostPath = hostFontPath;
	m_uploader = uploader;
	m_uploaderUser = user;
}

void FontLibrary::Uninit()
{
	for (Entry& e : m_entries) if (e.font) e.font->Uninit();
	m_entries.clear();
	m_host = nullptr;
}

int FontLibrary::Load(const std::wstring& path, int px)
{
	if (px < kMinPx || px > kMaxPx) return 0;
	const std::wstring file = path.empty() ? m_hostPath : path;
	if (file.empty()) return 0;
	const std::wstring key = KeyOf(file);

	// 読んだ事があれば同じ番号
	for (size_t i = 0; i < m_entries.size(); ++i)
		if (m_entries[i].px == px && m_entries[i].key == key) return (int)i + 1;

	if ((int)m_entries.size() >= kMaxFonts) {
		OutputDebugStringW(L"[MemeSticker] フォントの数が上限。これ以上は読まない\n");
		return 0;
	}
	auto font = std::make_unique<FontManager>();
	if (!font->Init(file, (float)px, m_uploader, m_uploaderUser)) {
		font->Uninit();
		OutputDebugStringW((L"[MemeSticker] フォントが読めない: " + file + L"\n").c_str());
		return 0;
	}
	m_entries.push_back(Entry{ key, px, std::move(font) });
	return (int)m_entries.size();
}

FontManager* FontLibrary::Get(int id) const
{
	if (id >= 1 && id <= (int)m_entries.size()) return m_entries[(size_t)id - 1].font.get();
	return m_host;
}
