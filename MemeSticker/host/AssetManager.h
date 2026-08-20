//============================================================
// AssetManager
//   画像アセットの台帳。ファイルパスから読み込みハンドルを発行し、
//   二重ロード防止・解放・有効性チェックを行う（台帳パターン）。
//
//   GPUテクスチャ生成は自身で行わず、外から関数で注入する。
//   本番はRendererが、テストはダミーが提供する＝GPU無しで検証できる。
//   ファイル読み込みも薄いラッパに隔離し、デコード/管理は純粋に保つ。
//
//   現状は静止画1枚のみ。GIF・スプライト・フォントは後続。
//============================================================
#pragma once
#include "ImageDecoder.h"
#include <vector>
#include <string>
#include <functional>

constexpr int kInvalidAsset = 0;   // 0は無効。ハンドルは1から発番

// デコード済み画像 → GPU識別子。失敗時は0を返す約束。
using GpuUploadFn = std::function<int(const DecodedImage&)>;

class AssetManager
{
public:
	explicit AssetManager(GpuUploadFn uploader) : m_upload(std::move(uploader)) {}

	// identity(通常はパス)でロードしハンドルを返す。
	// 既ロードなら既存ハンドル。空identity・デコード失敗・アップロード失敗は kInvalidAsset。
	int Load(const std::string& identity, const uint8_t* data, size_t size);

	// パスのファイルを読んでロードする（identityにはpathを使う）。
	// 読み込み失敗も kInvalidAsset。中身はLoadに委譲。
	int LoadFromFile(const std::string& path);

	// Windowsのワイドパス版。identityはUTF-8化したpathを使う。
	// 日本語や特殊文字を含むパスはこちらを使う（string変換で壊さない）。
	int LoadFromFileW(const std::wstring& path);

	// パスから直接GPU識別子(texIndex)を返す（DLL窓口用の一発ヘルパ）。
	// 内部はLoadFromFileWに委譲。失敗は0。二重ロード防止も効く。
	int LoadTexture(const std::wstring& path) {
		int h = LoadFromFileW(path);
		return (h != kInvalidAsset) ? GpuIdOf(h) : 0;
	}

	// 無効・未知のハンドルは無視。
	void Unload(int handle);

	int  Count() const { return (int)m_entries.size(); }
	bool IsValid(int handle) const;
	int  GpuIdOf(int handle) const;   // 無効なら0

private:
	struct Entry {
		int         handle;
		std::string identity;   // 二重ロード判定の鍵
		int         gpuId;
		int         width;
		int         height;
	};

	GpuUploadFn        m_upload;
	std::vector<Entry> m_entries;
	int                m_nextHandle = 1;

	const Entry* Find(int handle) const;
};
