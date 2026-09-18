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

	// スプライトシートとして読み込む（1枚を cols×rows の格子で分割）。
	// 中で「デコード → 分割 → テクスチャ配列化」を行う。静止画/GIFのLoadとは
	// 入口を分けるが、管理する形（Nコマのテクスチャ配列）は同じ。
	// 失敗は kInvalidAsset。identityにはpathを使う。
	int LoadSpriteSheetW(const std::wstring& path, int cols, int rows);

	// パスから直接GPU識別子(texIndex)を返す（DLL窓口用の一発ヘルパ）。
	// 内部はLoadFromFileWに委譲。失敗は0。二重ロード防止も効く。
	int LoadTexture(const std::wstring& path) {
		int h = LoadFromFileW(path);
		return (h != kInvalidAsset) ? GpuIdOf(h) : 0;
	}

	// スプライト版の一発ヘルパ（DLL窓口用）。分割込みでtexIndexを返す。
	int LoadSpriteTexture(const std::wstring& path, int cols, int rows) {
		int h = LoadSpriteSheetW(path, cols, rows);
		return (h != kInvalidAsset) ? GpuIdOf(h) : 0;
	}

	// 無効・未知のハンドルは無視。
	void Unload(int handle);

	int  Count() const { return (int)m_entries.size(); }
	bool IsValid(int handle) const;
	int  GpuIdOf(int handle) const;   // 無効なら0

	// 1コマの大きさ（無効なら0）。縦横比を保って描く時に使う。
	int  WidthOf(int handle) const;
	int  HeightOf(int handle) const;

	// ファイルのヘッダだけを読んで大きさを調べる（デコードもGPU化もしない）。
	// 台帳には登録せず、二重ロード防止の対象にもならない。
	// 幅と高さしか要らない場面のための入口。
	static bool QueryImageSize(const std::wstring& path, int& w, int& h);

	// アニメ情報の取得（無効ハンドルは frameCount=1 / 空 相当）。
	int  FrameCountOf(int handle) const;
	std::vector<int> DelaysOf(int handle) const;
	// GPU識別子(texIndex)から元の大きさを引く。
	// DLLへ渡しているのはhandleではなくgpuIdなので、そちら向けの入口を用意する。
	bool SizeOfGpuId(int gpuId, int& w, int& h) const;

	// GPU識別子(texIndex)からコマ情報を引く。delays は空のこともある
	// （コマ遅延を持たない形式）。SizeOfGpuId と同じくgpuId向けの入口。
	bool FramesOfGpuId(int gpuId, int& frameCount, std::vector<int>& delays) const;
	

private:
	// 1アセットの記録。静止画・GIF・スプライトを同じ形で管理する。
	//   ・静止画   … frameCount=1
	//   ・GIF      … frameCount>1, delays にコマ遅延（デコード由来）
	//   ・スプライト … frameCount>1, delays は空（総時間はClip側で指定するため）
	// 再生側から見れば、どれも「Nコマのテクスチャ配列」で同一に扱える。
	struct Entry {
		int         handle;
		std::string identity;   // 二重ロード判定の鍵
		int         gpuId;
		int         width;      // 1コマの幅（スプライトは分割後）
		int         height;     // 1コマの高さ
		int         frameCount = 1;      // 総コマ数
		std::vector<int> delays;         // 各コマ遅延(ms)。GIF由来、無ければ空
	};

	GpuUploadFn        m_upload;
	std::vector<Entry> m_entries;
	int                m_nextHandle = 1;

	const Entry* Find(int handle) const;
};
