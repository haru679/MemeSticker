#include "AssetManager.h"
#include <algorithm>
#include <fstream>
#include <windows.h>   // WideCharToMultiByte（identityのUTF-8化用）

// wstring → UTF-8 string（台帳のidentity用。パスを壊さない正しい変換）
static std::string ToUtf8(const std::wstring& w)
{
	if (w.empty()) return std::string();
	int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
	std::string s(len, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], len, nullptr, nullptr);
	return s;
}

int AssetManager::LoadFromFileW(const std::wstring& path)
{
	// identityはUTF-8化したパス（二重ロード判定の鍵）
	std::string identity = ToUtf8(path);

	// 既ロードなら読み直さず既存ハンドル
	for (const Entry& e : m_entries) {
		if (e.identity == identity) return e.handle;
	}

	// ワイドパスのままifstreamで開く（string変換で壊さない）
	std::ifstream f(path, std::ios::binary | std::ios::ate);
	if (!f) return kInvalidAsset;
	std::streamsize size = f.tellg();
	if (size <= 0) return kInvalidAsset;
	f.seekg(0);

	std::vector<uint8_t> bytes((size_t)size);
	if (!f.read(reinterpret_cast<char*>(bytes.data()), size)) return kInvalidAsset;

	// 読めたら既存のLoadに委譲（デコード・GPU・登録はそちら）
	return Load(identity, bytes.data(), bytes.size());
}

int AssetManager::LoadFromFile(const std::string& path)
{
	// 既ロードなら読み直さず既存ハンドル（無駄なI/Oを避ける）
	for (const Entry& e : m_entries) {
		if (e.identity == path) return e.handle;
	}

	// バイナリで全読み（画像は小さく1回きりなので同期読みで足りる）
	std::ifstream f(path, std::ios::binary | std::ios::ate);
	if (!f) return kInvalidAsset;
	std::streamsize size = f.tellg();
	if (size <= 0) return kInvalidAsset;
	f.seekg(0);

	std::vector<uint8_t> bytes((size_t)size);
	if (!f.read(reinterpret_cast<char*>(bytes.data()), size)) return kInvalidAsset;

	// 読めたら既存のLoadに委譲
	return Load(path, bytes.data(), bytes.size());
}

int AssetManager::Load(const std::string& identity, const uint8_t* data, size_t size)
{
	// identityが同一性の鍵。空は無効
	if (identity.empty()) return kInvalidAsset;

	// 二重ロード防止：同じidentityは既存ハンドルを返す
	for (const Entry& e : m_entries) {
		if (e.identity == identity) return e.handle;
	}

	// デコード（GPU不要）
	DecodedImage img;
	if (!DecodeImage(data, size, img)) return kInvalidAsset;

	// GPUアップロードは注入関数に委譲。0=失敗
	int gpuId = m_upload ? m_upload(img) : 0;
	if (gpuId == 0) return kInvalidAsset;

	// 台帳に登録してハンドル発行
	int handle = m_nextHandle++;
	m_entries.push_back(Entry{ handle, identity, gpuId, img.width, img.height });
	return handle;
}

void AssetManager::Unload(int handle)
{
	// 無効・未知のハンドルは無視（該当だけ消す）
	m_entries.erase(
		std::remove_if(m_entries.begin(), m_entries.end(),
			[handle](const Entry& e) { return e.handle == handle; }),
		m_entries.end());
}

const AssetManager::Entry* AssetManager::Find(int handle) const
{
	for (const Entry& e : m_entries) {
		if (e.handle == handle) return &e;
	}
	return nullptr;
}

bool AssetManager::IsValid(int handle) const
{
	return Find(handle) != nullptr;
}

int AssetManager::GpuIdOf(int handle) const
{
	const Entry* e = Find(handle);
	return e ? e->gpuId : 0;   // 無効なら0
}
