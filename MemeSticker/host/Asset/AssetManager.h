//============================================================
// AssetManager
//   画像アセットの台帳。ファイルパスから読み込みハンドルを発行し、
//   二重ロード防止・解放・有効性チェックを行う（台帳パターン）。
//
//   GPUテクスチャ生成は自身で行わず、外から関数で注入する。
//   本番はRendererが、テストはダミーが提供する＝GPU無しで検証できる。
//   ファイル読み込みも薄いラッパに隔離し、デコード/管理は純粋に保つ。
//
//   読み方は2つ。
//   ・同期（Load / LoadFromFileW …）… 読み終わってから戻る。
//   ・別の作業（LoadTextureAsync）… GPU識別子だけ先に返し、ファイル読み・デコード・
//     アルファ掛けは作業スレッドで行う。GPUへ渡すのは PumpAsync（呼んだスレッド）。
//     基盤のループは PC全体の入力の見張りも回すので、重い所をそこに置かないため。
//   台帳（m_entries）に触るのは、いつも同じ1つのスレッド（基盤のループ）だけ。
//   作業スレッドとは、頼む列と終わった列だけを鍵つきで受け渡す。
//============================================================
#pragma once
#include "ImageDecoder.h"
#include <vector>
#include <deque>
#include <string>
#include <functional>
#include <mutex>
#include <condition_variable>
#include <thread>

constexpr int kInvalidAsset = 0;   // 0は無効。ハンドルは1から発番

// GPU識別子の状態（SDK の GetImageState と同じ数）
constexpr int kAssetReady   = 1;    // 描ける
constexpr int kAssetLoading = 0;    // 別の作業で読んでいる途中
constexpr int kAssetFailed  = -1;   // 読めなかった・知らない

// デコード済み画像 → GPU識別子。失敗時は0を返す約束。
using GpuUploadFn = std::function<int(const DecodedImage&)>;
// 別の作業で読む時に使う、GPU側の3つの口（SetAsyncHooks で差す）
using GpuReserveFn = std::function<int()>;                             // 番号だけ取る（0以下=失敗）
using GpuFillFn    = std::function<bool(int gpuId, const DecodedImage&)>;  // 取った番号に中身を入れる
using AsyncNotifyFn = std::function<void()>;   // 作業スレッドから呼ぶ。終わった物ができた印

class AssetManager
{
public:
	explicit AssetManager(GpuUploadFn uploader) : m_upload(std::move(uploader)) {}
	~AssetManager() { StopAsync(); }
	AssetManager(const AssetManager&) = delete;
	AssetManager& operator=(const AssetManager&) = delete;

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

	//--- 別の作業で読む -------------------------------------------------------
	// GPU側の口を差す。作業を始める前（最初の LoadTextureAsync より前）に1回だけ呼ぶ。
	// notify は作業スレッドから呼ばれるので、そこでは印を立てるだけにする（SetEvent など）。
	void SetAsyncHooks(GpuReserveFn reserve, GpuFillFn fill, AsyncNotifyFn notify);

	// パスの画像を別の作業で読むよう頼み、GPU識別子をすぐ返す（0=頼めない）。
	// 同じパスは既存の番号（読み済み・読んでいる途中・読めなかった物も同じ番号）。
	int  LoadTextureAsync(const std::wstring& path);

	// GPU識別子の状態（kAssetReady / kAssetLoading / kAssetFailed）。知らない番号は kAssetFailed
	int  StateOfGpuId(int gpuId) const;

	// 作業スレッドが読み終えた物を、最大 maxCount 件だけGPUへ渡して台帳に反映する。
	// 読めた物も読めなかった物も、GPU識別子を finished に足す。戻り値は取り出した件数。
	// 1件ずつ呼べば、呼ぶ側が時間で区切れる（大きいGIFが続いても、ループを長く止めない）。
	int  PumpAsync(std::vector<int>& finished, int maxCount);

	// 渡し待ちの物が残っているか
	bool HasAsyncResults() const;

	// 作業スレッドを止めて待つ（頼んだまま終わっていない物は捨てる）。何度呼んでもよい
	void StopAsync();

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
		int         state = kAssetReady; // 別の作業で読んでいる間は kAssetLoading
		std::wstring path;               // 別の作業で頼んだ時のパス（同期で読み終える時に使う）
	};

	// 作業スレッドとの受け渡し
	struct Job  { int gpuId = 0; std::wstring path; };
	struct Done { int gpuId = 0; bool ok = false; DecodedImage image; };

	GpuUploadFn        m_upload;
	std::vector<Entry> m_entries;
	int                m_nextHandle = 1;

	GpuReserveFn  m_reserve;
	GpuFillFn     m_fill;
	AsyncNotifyFn m_notify;
	mutable std::mutex      m_mutex;   // m_jobs・m_done・m_quit を守る
	std::condition_variable m_cv;
	std::deque<Job>  m_jobs;
	std::deque<Done> m_done;
	bool             m_quit = false;
	std::thread      m_worker;

	const Entry* Find(int handle) const;
	Entry* FindIdentity(const std::string& identity);
	Entry* FindGpu(int gpuId);
	// 台帳にある物が描けない（読んでいる途中・読めなかった）時、その場で読み終える
	void FinishNow(Entry& e, const uint8_t* data, size_t size);
	// GPUへ渡せた画像の大きさ・コマを写し、描ける印にする
	static void SetReady(Entry& e, const DecodedImage& img);
	void WorkerMain();
};
