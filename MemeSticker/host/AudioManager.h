//============================================================
// AudioManager
//   音の台帳＋再生（XAudio2）。AssetManager と同じ思想で、
//   パスからロードしてハンドルを発行し、名前(ハンドル)で鳴らす。
//   ・BGM：ループ再生1つ（切り替え式）
//   ・SE ：多重再生（SourceVoiceプールから空きを使う。使い捨てしない）
//
//   1クラスにまとめてあるが内部の関心は分けている
//   （台帳／BGM／SEプール）。肥大化したら AudioPlayer を切り出す。
//   XAudio2 依存のため Windows 専用（デコードは AudioDecoder に分離済み）。
//============================================================
#pragma once
#include <xaudio2.h>
#include <vector>
#include <string>
#include "AudioDecoder.h"

constexpr int kInvalidSound = 0;   // 0は無効。ハンドルは1から発番

class AudioManager
{
public:
	// XAudio2 の初期化・破棄
	bool Init();
	void Uninit();

	// パスの音をロードしてハンドルを返す（遅延ロード・二重ロード防止）。
	// identity はUTF-8化したパス。失敗は kInvalidSound。
	int  LoadFromFileW(const std::wstring& path);

	// BGM：ループ再生。別のBGMが鳴っていたら止めて切り替える。
	void PlayBGM(int handle);
	void StopBGM();

	// SE：多重再生。プールの空きボイスで鳴らす（重なる）。
	void PlaySE(int handle);

private:
	// 1音ぶんの記録。デコード済みPCMとフォーマットを保持（再生時に使う）。
	struct Entry {
		int          handle;
		std::string  identity;    // 二重ロード判定の鍵（UTF-8パス）
		DecodedAudio audio;       // PCM＋フォーマット
		WAVEFORMATEX wfx;         // XAudio2 に渡す形に整えたフォーマット
	};

	const Entry* Find(int handle) const;

	IXAudio2*               m_xaudio = nullptr;
	IXAudio2MasteringVoice* m_master = nullptr;

	std::vector<Entry> m_entries;
	int                m_nextHandle = 1;

	// BGM は専用ボイス1つ（切り替え式）
	IXAudio2SourceVoice* m_bgmVoice = nullptr;

	// SE はボイスのプール（起動時に確保、空きで鳴らす）
	static constexpr int kSePoolSize = 16;   // 同時発音数（後で微調整可）
	IXAudio2SourceVoice* m_sePool[kSePoolSize] = {};
	int m_seNext = 0;   // 次に使うプール位置（一周使い回し）

	// Entry のフォーマットから WAVEFORMATEX を組む
	static WAVEFORMATEX MakeWfx(const DecodedAudio& a);
	// PCM を指定ボイスに積んで再生（loop=trueでループ）
	void Submit(IXAudio2SourceVoice* voice, const Entry& e, bool loop);
};
