//============================================================
// PadInput — ゲームパッドを別の作業（スレッド）で見張る（XInput・DirectInput）
//
//   基盤のループは PC 全体のマウス・キーの見張り（低レベルフック）も回すので、
//   止まると PC ごと固まる。パッドの窓口には重い物がある：
//     ・XInput：つながっていない番号を聞くと、毎回数msかかる
//     ・DirectInput：パッドを探す（EnumDevices）のに数十〜数百msかかることがある
//   なので見張りは別の作業で行い、ループは最後に読めた状態を写すだけにする。
//
//   見張るのは、DLL が GetPad を呼んでいる間だけ。呼ばれなくなって kIdleMs で止まり、
//   次に呼ばれた時にまた始める（パッドを使わない人には何もしない）。
//============================================================
#pragma once
#include <windows.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>
#include "Plugin.h"

class PadInput
{
public:
	PadInput() = default;
	~PadInput() { Stop(); }
	PadInput(const PadInput&) = delete;
	PadInput& operator=(const PadInput&) = delete;

	// DirectInput の協調レベルに使う窓（この作業の窓なら何でもよい）。見張りを始める前に渡す
	void SetWindow(HWND hwnd) { m_hwnd = hwnd; }

	// 今の状態を out に写す。index：0〜＝つながっている順（XInput が先）、-1＝全部を合わせた物。
	// 見張りが止まっていたら始める（始めた直後は、まだ何もつながっていない扱い）。
	// 戻り値：つながっていたか（false の時 out は 0）
	bool Get(int index, MsPadState& out);

	// パッドが抜き差しされた（WM_DEVICECHANGE）。DirectInput のパッドを探し直す
	void DevicesChanged() { m_devicesChanged = true; }

	// 見張りを止めて、終わるまで待つ（基盤を閉じる時）
	void Stop();

private:
	static constexpr ULONGLONG kIdleMs = 5000;        // 呼ばれなくなってから止めるまで
	static constexpr ULONGLONG kXProbeMs = 2000;      // つながっていない XInput の番号を聞き直す間
	static constexpr ULONGLONG kEnumGapMs = 1000;     // DirectInput を探し直す最短の間
	static constexpr DWORD     kPollMs = 4;           // 見張りの間（約250回/秒）
	static constexpr int       kMaxDirect = 4;

	void Run();

	HWND m_hwnd = nullptr;
	std::thread m_thread;
	std::atomic<bool> m_running{ false };
	std::atomic<bool> m_quit{ false };
	std::atomic<bool> m_devicesChanged{ true };
	std::atomic<ULONGLONG> m_lastUse{ 0 };

	std::mutex m_mutex;              // m_pads を守る
	std::vector<MsPadState> m_pads;  // 最後に読めた状態（つながっている物だけ）
};
