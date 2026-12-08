//============================================================
// AudioManager
//   音の台帳＋再生（XAudio2）。AssetManager と同じ思想で、
//   パスからロードしてハンドルを発行し、名前(ハンドル)で鳴らす。
//   ・BGM：ループ再生1つ（切り替え式）
//   ・SE ：多重再生。ボイスは鳴り終わっても消さずに取っておき、次の音に使い回す。
//          同時に鳴らす数には上限があり、超えた時は重なっている音から譲ってもらう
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

	// SE：多重再生。owner は鳴らした持ち主（プラグインID。基盤自身は 0）。
	// 鳴らす数の上限と、超えた時の譲り方：
	//   1. 同じ音が kSeMaxPerSound 個鳴っていたら、その音の一番古いものを止めて鳴らし直す
	//   2. その持ち主の音が kSeMaxPerOwner 個鳴っていたら、自分の音のうち一番重なっている音の、一番古いものを譲る
	//   3. 空いているボイスがあれば使う（同じ形式なら作り直さずに使い回す）
	//   4. 全部鳴っていたら、自分の音（無ければ全体）のうち一番重なっている音の、一番古いものを譲る
	// 同じ音にボイスを取られて別の音が鳴らない、1つのプラグインが使い切って他のプラグインが鳴らない、を防ぐ。
	void PlaySE(int handle, int owner = 0);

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

	// SE のボイス1つ分。鳴り終わっても消さずに取っておき、同じ形式の次の音に使い回す
	//（作り直し＝DestroyVoice / CreateSourceVoice は音の処理のスレッドを待つので、
	//  鳴らすたびに作り直すと、詰めて鳴らした時に基盤のループが止まる）
	struct SeVoice {
		IXAudio2SourceVoice* voice = nullptr;
		WAVEFORMATEX wfx{};            // このボイスを作った時の形式（同じ形式の音だけ使い回せる）
		int handle = 0;                // 最後に鳴らした音
		int owner = 0;                 // 最後に鳴らした持ち主
		unsigned long long order = 0;  // 鳴らした順（小さいほど古い）
	};

	// 同時に鳴らす数の上限。既存の音の仕組みの既定を目安にした
	static constexpr int kSeMaxVoices   = 64;   // 全体：FMOD の同時に鳴らす数の既定と同じ
	static constexpr int kSeMaxPerOwner = 32;   // 1つの持ち主：全体の半分（2つ以上のプラグインが同時に鳴らせる）
	static constexpr int kSeMaxPerSound = 8;    // 同じ音：Unreal の同時再生の既定（16）の半分（全体を他の音と分け合うため）
	SeVoice m_se[kSeMaxVoices];
	unsigned long long m_seOrder = 0;

	// 今鳴っているか（積んだ音が残っているか）
	static bool IsPlaying(const SeVoice& v);
	// v で e を鳴らす（同じ形式なら使い回し、違えば作り直す）
	void StartSE(SeVoice& v, const Entry& e, int owner);
	// 鳴っている物の中から譲ってもらう1つを選ぶ。
	//   OldestOf … その音の一番古いもの
	//   StealFrom … owner の音（owner < 0 なら全部）のうち、一番重なっている音の一番古いもの
	SeVoice* OldestOf(int handle, const bool* playing);
	SeVoice* StealFrom(int owner, const bool* playing);

	// Entry のフォーマットから WAVEFORMATEX を組む
	static WAVEFORMATEX MakeWfx(const DecodedAudio& a);
	// PCM を指定ボイスに積んで再生（loop=trueでループ）
	void Submit(IXAudio2SourceVoice* voice, const Entry& e, bool loop);
};
