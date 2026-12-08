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
	// SE のボイスは、最初に鳴らす時に形式が決まってから作る（音ごとに形式が違いうるため、ここでは空）
	for (SeVoice& v : m_se) v = SeVoice();
	m_seOrder = 0;

	return true;
}

//=============================================================================
// 破棄：全ボイスを止めて破棄し、XAudio2を解放する
//=============================================================================
void AudioManager::Uninit()
{
	StopBGM();
	if (m_bgmVoice) { m_bgmVoice->DestroyVoice(); m_bgmVoice = nullptr; }

	for (SeVoice& v : m_se) {
		if (v.voice) {
			v.voice->Stop(0);
			v.voice->FlushSourceBuffers();
			v.voice->DestroyVoice();
		}
		v = SeVoice();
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
// SE：多重再生（ボイスを使い回し、数の上限を超えたら重なっている音から譲ってもらう）
//=============================================================================
static bool SameFormat(const WAVEFORMATEX& a, const WAVEFORMATEX& b)
{
	return a.wFormatTag == b.wFormatTag && a.nChannels == b.nChannels &&
		a.nSamplesPerSec == b.nSamplesPerSec && a.wBitsPerSample == b.wBitsPerSample;
}

bool AudioManager::IsPlaying(const SeVoice& v)
{
	if (!v.voice) return false;
	XAUDIO2_VOICE_STATE st{};
	v.voice->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);   // 積んだ数だけ聞く（再生位置は数えない分、軽い）
	return st.BuffersQueued > 0;
}

void AudioManager::StartSE(SeVoice& v, const Entry& e, int owner)
{
	if (v.voice && SameFormat(v.wfx, e.wfx)) {
		// 同じ形式：消さずに使い回す。止めて、残っている分を捨ててから積み直す（どれも待たない）
		v.voice->Stop(0);
		v.voice->FlushSourceBuffers();
	}
	else {
		// 初めて、または形式が違う：作り直す。音の処理のスレッドを待つのはここだけ
		if (v.voice) { v.voice->DestroyVoice(); v.voice = nullptr; }
		if (FAILED(m_xaudio->CreateSourceVoice(&v.voice, &e.wfx))) {
			v = SeVoice();
			return;
		}
		v.wfx = e.wfx;
	}
	v.handle = e.handle;
	v.owner = owner;
	v.order = ++m_seOrder;
	Submit(v.voice, e, false);   // ループしない（撃ちっぱなし）
	v.voice->Start(0);
}

AudioManager::SeVoice* AudioManager::OldestOf(int handle, const bool* playing)
{
	SeVoice* best = nullptr;
	for (int i = 0; i < kSeMaxVoices; ++i) {
		SeVoice& v = m_se[i];
		if (!playing[i] || v.handle != handle) continue;
		if (!best || v.order < best->order) best = &v;
	}
	return best;
}

AudioManager::SeVoice* AudioManager::StealFrom(int owner, const bool* playing)
{
	// 一番重なっている音を探す（同じ数なら、より古い物を持つ音）
	int bestHandle = 0, bestCount = 0;
	unsigned long long bestOldest = 0;
	for (int i = 0; i < kSeMaxVoices; ++i) {
		const SeVoice& v = m_se[i];
		if (!playing[i] || (owner >= 0 && v.owner != owner)) continue;
		int count = 0;
		unsigned long long oldest = v.order;
		for (int j = 0; j < kSeMaxVoices; ++j) {
			const SeVoice& w = m_se[j];
			if (!playing[j] || w.handle != v.handle || (owner >= 0 && w.owner != owner)) continue;
			++count;
			if (w.order < oldest) oldest = w.order;
		}
		if (count > bestCount || (count == bestCount && oldest < bestOldest)) {
			bestHandle = v.handle; bestCount = count; bestOldest = oldest;
		}
	}
	if (!bestCount) return nullptr;
	for (int i = 0; i < kSeMaxVoices; ++i)
		if (playing[i] && m_se[i].handle == bestHandle && m_se[i].order == bestOldest) return &m_se[i];
	return nullptr;
}

void AudioManager::PlaySE(int handle, int owner)
{
	const Entry* e = Find(handle);
	if (!e || !m_xaudio) return;

	// 今鳴っているか・同じ音と同じ持ち主の数・空いているボイスを、1回の見回りで調べる
	bool playing[kSeMaxVoices];
	int sameSound = 0, sameOwner = 0;
	SeVoice* freeSame = nullptr;    // 空いていて形式も同じ（使い回しで待たない）
	SeVoice* freeEmpty = nullptr;   // まだ作っていない
	SeVoice* freeOther = nullptr;   // 空いているが形式が違う（作り直しになる）
	for (int i = 0; i < kSeMaxVoices; ++i) {
		SeVoice& v = m_se[i];
		playing[i] = IsPlaying(v);
		if (playing[i]) {
			if (v.handle == handle) ++sameSound;
			if (v.owner == owner) ++sameOwner;
		}
		else if (!v.voice) { if (!freeEmpty) freeEmpty = &v; }
		else if (SameFormat(v.wfx, e->wfx)) { if (!freeSame) freeSame = &v; }
		else if (!freeOther) freeOther = &v;
	}

	SeVoice* use = nullptr;
	if (sameSound >= kSeMaxPerSound)      use = OldestOf(handle, playing);           // 1. 同じ音がいっぱい
	else if (sameOwner >= kSeMaxPerOwner) use = StealFrom(owner, playing);           // 2. この持ち主がいっぱい
	else if (freeSame)                    use = freeSame;                            // 3. 空き（使い回し）
	else if (freeEmpty)                   use = freeEmpty;                           //    空き（初めて作る）
	else if (freeOther)                   use = freeOther;                           //    空き（作り直し）
	else {                                                                            // 4. 全部鳴っている
		use = StealFrom(owner, playing);
		if (!use) use = StealFrom(-1, playing);
	}
	if (use) StartSE(*use, *e, owner);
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
