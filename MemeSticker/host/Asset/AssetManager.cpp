#include "AssetManager.h"
#include "SpriteSheet.h"   // LoadSpriteSheetWの分割に使う
#include <algorithm>
#include <fstream>
#include <windows.h>   // WideCharToMultiByte（identityのUTF-8化用）
#include <cstdio>      // QueryImageSize のファイル読み
#include "stb_image.h" // QueryImageSize（ヘッダだけ読む stbi_info）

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

	// 台帳に登録してハンドル発行。GIFならコマ数・遅延も保持（統一管理）
	int handle = m_nextHandle++;
	Entry e{ handle, identity, gpuId, img.width, img.height };
	e.frameCount = img.frameCount;
	e.delays = img.frameDelaysMs;
	m_entries.push_back(std::move(e));
	return handle;
}

//------------------------------------------------------------
// スプライトシート読み込み：1枚をデコード → 格子分割 → テクスチャ配列化。
// Load とは入口を分けるが、登録する形（Nコマのテクスチャ配列）は同じ。
int AssetManager::LoadSpriteSheetW(const std::wstring& path, int cols, int rows)
{
	std::string identity = ToUtf8(path);
	if (identity.empty() || cols <= 0 || rows <= 0) return kInvalidAsset;

	// 二重ロード防止（同じパスは既存を返す。分割数違いは今は区別しない）
	for (const Entry& e : m_entries) {
		if (e.identity == identity) return e.handle;
	}

	// ファイル読み
	std::ifstream f(path, std::ios::binary | std::ios::ate);
	if (!f) return kInvalidAsset;
	std::streamsize size = f.tellg();
	if (size <= 0) return kInvalidAsset;
	f.seekg(0);
	std::vector<uint8_t> bytes((size_t)size);
	if (!f.read(reinterpret_cast<char*>(bytes.data()), size)) return kInvalidAsset;

	// デコード（1枚）
	DecodedImage img;
	if (!DecodeImage(bytes.data(), bytes.size(), img)) return kInvalidAsset;

	// 格子分割 → コマ連続バッファ
	SpriteSheet sheet(img.width, img.height, cols, rows);
	if (!sheet.IsValid()) return kInvalidAsset;
	std::vector<uint8_t> frames = sheet.ExtractFrames(img.pixels);
	if (frames.empty()) return kInvalidAsset;

	// 分割済みを「Nコマのデコード画像」の形にして、既存のGPU化経路へ流す。
	// これでGIFと同じ「テクスチャ配列」になり、管理も再生も同一に扱える。
	DecodedImage sprite;
	sprite.width = sheet.FrameWidth();
	sprite.height = sheet.FrameHeight();
	sprite.frameCount = sheet.FrameCount();
	sprite.pixels = std::move(frames);
	// スプライトは遅延情報を持たない（尺は再生側のClipが総時間で決める）

	int gpuId = m_upload ? m_upload(sprite) : 0;
	if (gpuId == 0) return kInvalidAsset;

	int handle = m_nextHandle++;
	Entry e{ handle, identity, gpuId, sprite.width, sprite.height };
	e.frameCount = sprite.frameCount;
	// delays は空（スプライトは総時間指定）
	m_entries.push_back(std::move(e));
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


int AssetManager::WidthOf(int handle) const
{
	for (const Entry& e : m_entries)
		if (e.handle == handle) return e.width;
	return 0;
}

int AssetManager::HeightOf(int handle) const
{
	for (const Entry& e : m_entries)
		if (e.handle == handle) return e.height;
	return 0;
}

bool AssetManager::SizeOfGpuId(int gpuId, int& w, int& h) const
{
	for (const Entry& e : m_entries) {
		if (e.gpuId != gpuId) continue;
		w = e.width;
		h = e.height;
		return true;
	}
	return false;
}

// ヘッダだけを読んで大きさを返す。台帳には触れない（静的関数）。
bool AssetManager::QueryImageSize(const std::wstring& path, int& w, int& h)
{
	FILE* f = nullptr;
	if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;

	int comp = 0;
	const int ok = stbi_info_from_file(f, &w, &h, &comp);
	fclose(f);
	return ok != 0;
}

bool AssetManager::FramesOfGpuId(int gpuId, int& frameCount, std::vector<int>& delays) const
{
	for (const Entry& e : m_entries) {
		if (e.gpuId != gpuId) continue;
		frameCount = e.frameCount;
		delays = e.delays;
		return true;
	}
	return false;
}

int AssetManager::FrameCountOf(int handle) const
{
	const Entry* e = Find(handle);
	return e ? e->frameCount : 1;   // 無効なら1（静止画相当）
}

std::vector<int> AssetManager::DelaysOf(int handle) const
{
	const Entry* e = Find(handle);
	return e ? e->delays : std::vector<int>{};   // 無効なら空
}
