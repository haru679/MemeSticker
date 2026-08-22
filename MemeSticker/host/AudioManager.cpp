#include "AudioManager.h"
#include <fstream>
#include <windows.h>

// wstring → UTF-8（台帳のidentity用。パスを壊さない）
static std::string ToUtf8(const std::wstring& w)
{
	if (w.empty()) return std::string();
	int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
	std::string s(len, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], len, nullptr, nullptr);
	return s;
}

//=============================================================================
// 初期化：XAudio2本体・マスタリングボイス・SEプールを用意する
//=============================================================================
bool AudioManager::Init()
{
	// COM初期化（XAudio2はCOM）。既に別で初期化済みでも害はない
	CoInitializeEx(nullptr, COINIT_MULTITHREADED);

	if (FAILED(XAudio2Create(&m_xaudio, 0))) {
		CoUninitialize();
		return false;
	}
	if (FAILED(m_xaudio->CreateMasteringVoice(&m_master))) {
		if (m_xaudio) { m_xaudio->Release(); m_xaudio = nullptr; }
		CoUninitialize();
		return false;
	}
	// SEプールのボイスは、最初の再生時にフォーマットが決まってから作る
	// （音ごとにフォーマットが違いうるため、ここでは空で用意）。
	for (int i = 0; i < kSePoolSize; ++i) m_sePool[i] = nullptr;
	m_seNext = 0;

	return true;
}

//=============================================================================
// 破棄：全ボイスを止めて破棄し、XAudio2を解放する
//=============================================================================
void AudioManager::Uninit()
{
	StopBGM();
	if (m_bgmVoice) { m_bgmVoice->DestroyVoice(); m_bgmVoice = nullptr; }

	for (int i = 0; i < kSePoolSize; ++i) {
		if (m_sePool[i]) {
			m_sePool[i]->Stop(0);
			m_sePool[i]->FlushSourceBuffers();
			m_sePool[i]->DestroyVoice();
			m_sePool[i] = nullptr;
		}
	}
	if (m_master) { m_master->DestroyVoice(); m_master = nullptr; }
	if (m_xaudio) { m_xaudio->Release(); m_xaudio = nullptr; }

	CoUninitialize();
}

//=============================================================================
// ロード：ファイル読み → デコード → 台帳に登録（二重ロード防止）
//=============================================================================
int AudioManager::LoadFromFileW(const std::wstring& path)
{
	std::string identity = ToUtf8(path);
	if (identity.empty()) return kInvalidSound;

	// 既ロードなら既存ハンドル
	for (const Entry& e : m_entries) {
		if (e.identity == identity) return e.handle;
	}

	// ファイル読み（ワイドパスのまま）
	std::ifstream f(path, std::ios::binary | std::ios::ate);
	if (!f) return kInvalidSound;
	std::streamsize size = f.tellg();
	if (size <= 0) return kInvalidSound;
	f.seekg(0);
	std::vector<uint8_t> bytes((size_t)size);
	if (!f.read(reinterpret_cast<char*>(bytes.data()), size)) return kInvalidSound;

	// デコード（WAV。mp3は AudioDecoder 側の席）
	DecodedAudio audio;
	if (!DecodeAudio(bytes, audio)) return kInvalidSound;

	Entry e;
	e.handle = m_nextHandle++;
	e.identity = identity;
	e.audio = std::move(audio);
	e.wfx = MakeWfx(e.audio);
	m_entries.push_back(std::move(e));
	return m_entries.back().handle;
}

//=============================================================================
// BGM：ループ再生（切り替え式）
//=============================================================================
void AudioManager::PlayBGM(int handle)
{
	const Entry* e = Find(handle);
	if (!e || !m_xaudio) return;

	// 今のBGMを止めて作り直す（フォーマットが曲ごとに違いうるため）
	StopBGM();
	if (m_bgmVoice) { m_bgmVoice->DestroyVoice(); m_bgmVoice = nullptr; }

	if (FAILED(m_xaudio->CreateSourceVoice(&m_bgmVoice, &e->wfx))) {
		m_bgmVoice = nullptr;
		return;
	}
	Submit(m_bgmVoice, *e, true);   // ループ
	m_bgmVoice->Start(0);
}

void AudioManager::StopBGM()
{
	if (m_bgmVoice) {
		m_bgmVoice->Stop(0);
		m_bgmVoice->FlushSourceBuffers();
	}
}

//=============================================================================
// SE：多重再生（プールの空きボイスで鳴らす）
//=============================================================================
void AudioManager::PlaySE(int handle)
{
	const Entry* e = Find(handle);
	if (!e || !m_xaudio) return;

	// プールを一周使い回す。今の位置のボイスを再利用する。
	IXAudio2SourceVoice*& slot = m_sePool[m_seNext];
	m_seNext = (m_seNext + 1) % kSePoolSize;

	// このスロットのボイスを、今の音のフォーマットで作り直す
	// （SEごとにフォーマットが違いうるため。同フォーマットが多ければ
	//   将来フォーマット別プールにして作り直しを減らせる＝微調整の余地）。
	if (slot) {
		slot->Stop(0);
		slot->FlushSourceBuffers();
		slot->DestroyVoice();
		slot = nullptr;
	}
	if (FAILED(m_xaudio->CreateSourceVoice(&slot, &e->wfx))) {
		slot = nullptr;
		return;
	}
	Submit(slot, *e, false);   // ループしない（撃ちっぱなし）
	slot->Start(0);
}

//=============================================================================
// 補助
//=============================================================================
const AudioManager::Entry* AudioManager::Find(int handle) const
{
	for (const Entry& e : m_entries) {
		if (e.handle == handle) return &e;
	}
	return nullptr;
}

WAVEFORMATEX AudioManager::MakeWfx(const DecodedAudio& a)
{
	WAVEFORMATEX w{};
	w.wFormatTag = a.formatTag;          // PCM(1)
	w.nChannels = a.channels;
	w.nSamplesPerSec = a.samplesPerSec;
	w.wBitsPerSample = a.bitsPerSample;
	w.nBlockAlign = a.blockAlign ? a.blockAlign : (a.channels * a.bitsPerSample / 8);
	w.nAvgBytesPerSec = a.avgBytesPerSec ? a.avgBytesPerSec : (w.nSamplesPerSec * w.nBlockAlign);
	w.cbSize = 0;
	return w;
}

void AudioManager::Submit(IXAudio2SourceVoice* voice, const Entry& e, bool loop)
{
	if (!voice) return;
	XAUDIO2_BUFFER buf{};
	buf.AudioBytes = (UINT32)e.audio.pcm.size();
	buf.pAudioData = e.audio.pcm.data();   // Entryが実体を保持し続ける（消さない）
	buf.Flags = XAUDIO2_END_OF_STREAM;
	buf.LoopCount = loop ? XAUDIO2_LOOP_INFINITE : 0;
	voice->SubmitSourceBuffer(&buf);
}
