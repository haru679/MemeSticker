#include "PadInput.h"
#include "PadCore.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <Xinput.h>
#include <cwchar>

#pragma comment(lib, "xinput.lib")
#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")

namespace {

	// XInput で読めるパッドは DirectInput にも出てくるので、DirectInput からは外す。
	// XInput の物は、デバイスの名前に "IG_" が入る（Microsoft の勧める見分け方）。
	// DirectInput の製品GUIDの Data1 は「製品ID << 16 | 会社ID」なので、それで突き合わせる
	bool IsXInputDevice(const GUID& product)
	{
		UINT count = 0;
		if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || count == 0) return false;
		std::vector<RAWINPUTDEVICELIST> list(count);
		const UINT got = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
		if (got == (UINT)-1) return false;
		for (UINT i = 0; i < got; ++i) {
			if (list[i].dwType != RIM_TYPEHID) continue;
			RID_DEVICE_INFO info{};
			info.cbSize = sizeof(info);
			UINT size = sizeof(info);
			if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &size) == (UINT)-1) continue;
			if ((DWORD)MAKELONG(info.hid.dwVendorId, info.hid.dwProductId) != product.Data1) continue;
			wchar_t name[512] = {};
			UINT len = 512;
			if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, name, &len) == (UINT)-1) continue;
			if (wcsstr(name, L"IG_") || wcsstr(name, L"ig_")) return true;
		}
		return false;
	}

	struct DirectPad {
		IDirectInputDevice8W* dev = nullptr;
		GUID instance{};
	};

	struct EnumCtx {
		IDirectInput8W* di = nullptr;
		HWND hwnd = nullptr;
		std::vector<DirectPad>* pads = nullptr;
		int max = 0;
	};

	BOOL CALLBACK OnEnumDevice(LPCDIDEVICEINSTANCEW inst, LPVOID user)
	{
		EnumCtx* ctx = (EnumCtx*)user;
		if ((int)ctx->pads->size() >= ctx->max) return DIENUM_STOP;
		for (const DirectPad& p : *ctx->pads)
			if (IsEqualGUID(p.instance, inst->guidInstance)) return DIENUM_CONTINUE;   // もう持っている
		if (IsXInputDevice(inst->guidProduct)) return DIENUM_CONTINUE;

		IDirectInputDevice8W* dev = nullptr;
		if (FAILED(ctx->di->CreateDevice(inst->guidInstance, &dev, nullptr)) || !dev) return DIENUM_CONTINUE;
		// 背景でも読み、他のアプリから取り上げない（オーバーレイは前面にいないことが多いため）
		if (FAILED(dev->SetDataFormat(&c_dfDIJoystick2)) ||
			FAILED(dev->SetCooperativeLevel(ctx->hwnd, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE))) {
			dev->Release();
			return DIENUM_CONTINUE;
		}
		// 全部の軸を -1000〜1000 にそろえる（機種ごとの範囲の違いを消す）。軸の無い機種では失敗してよい
		DIPROPRANGE range{};
		range.diph.dwSize = sizeof(range);
		range.diph.dwHeaderSize = sizeof(range.diph);
		range.diph.dwHow = DIPH_DEVICE;
		range.diph.dwObj = 0;
		range.lMin = -1000;
		range.lMax = 1000;
		dev->SetProperty(DIPROP_RANGE, &range.diph);
		dev->Acquire();
		ctx->pads->push_back(DirectPad{ dev, inst->guidInstance });
		return DIENUM_CONTINUE;
	}

	// 1台読む。読めなくなった（抜かれた）ら false
	bool ReadDirect(DirectPad& p, MsPadState& out)
	{
		DIJOYSTATE2 js{};
		HRESULT hr = p.dev->Poll();
		if (SUCCEEDED(hr) || hr == DI_NOEFFECT) hr = p.dev->GetDeviceState(sizeof(js), &js);
		if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
			// 一時的に手放された（スリープからの復帰など）。取り直して1回だけ読み直す
			if (FAILED(p.dev->Acquire())) return false;
			p.dev->Poll();
			hr = p.dev->GetDeviceState(sizeof(js), &js);
		}
		if (FAILED(hr)) return false;
		out = PadCore::FromDirectInput(js.lX, js.lY, js.lZ, js.lRz, js.rgdwPOV[0], js.rgbButtons, 128);
		return true;
	}

	void ReleaseDirect(DirectPad& p)
	{
		if (!p.dev) return;
		p.dev->Unacquire();
		p.dev->Release();
		p.dev = nullptr;
	}
}

bool PadInput::Get(int index, MsPadState& out)
{
	const unsigned int size = out.size;
	out = MsPadState{};
	out.size = size;
	m_lastUse = GetTickCount64();

	if (!m_running) {
		if (m_thread.joinable()) m_thread.join();   // 止まった後の作業を片付ける（もう終わっている）
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_pads.clear();
		}
		m_quit = false;
		m_devicesChanged = true;
		m_running = true;
		m_thread = std::thread([this]() { Run(); });
		return false;
	}

	std::lock_guard<std::mutex> lock(m_mutex);
	if (m_pads.empty()) return false;
	MsPadState s{};
	if (index < 0) s = PadCore::Merge(m_pads.data(), (int)m_pads.size());
	else if (index < (int)m_pads.size()) s = m_pads[index];
	else return false;
	s.size = size;
	out = s;
	return true;
}

void PadInput::Stop()
{
	m_quit = true;
	if (m_thread.joinable()) m_thread.join();
	m_running = false;
}

void PadInput::Run()
{
	IDirectInput8W* di = nullptr;
	if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W,
		(void**)&di, nullptr))) di = nullptr;

	std::vector<DirectPad> direct;
	bool xConnected[XUSER_MAX_COUNT] = {};
	ULONGLONG xNextProbe[XUSER_MAX_COUNT] = {};
	ULONGLONG nextEnum = 0;
	std::vector<MsPadState> pads;

	while (!m_quit) {
		const ULONGLONG now = GetTickCount64();
		const ULONGLONG lastUse = m_lastUse;     // 読んだ後に Get が新しくすることがあるので、先に写す
		if (now > lastUse && now - lastUse > kIdleMs) break;   // 誰も使っていない

		pads.clear();

		// XInput：つながっている番号は毎回、つながっていない番号はたまに聞く（聞くと重いため）
		for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
			if (!xConnected[i] && now < xNextProbe[i]) continue;
			XINPUT_STATE xs{};
			if (XInputGetState(i, &xs) == ERROR_SUCCESS) {
				xConnected[i] = true;
				const XINPUT_GAMEPAD& g = xs.Gamepad;
				pads.push_back(PadCore::FromXInput(g.wButtons, g.bLeftTrigger, g.bRightTrigger,
					g.sThumbLX, g.sThumbLY, g.sThumbRX, g.sThumbRY));
			}
			else {
				xConnected[i] = false;
				xNextProbe[i] = now + kXProbeMs;
			}
		}

		// DirectInput：抜き差しがあった時だけ探し直す（探すのが重いため）
		if (di && m_devicesChanged && now >= nextEnum) {
			m_devicesChanged = false;
			nextEnum = now + kEnumGapMs;
			EnumCtx ctx{ di, m_hwnd, &direct, kMaxDirect };
			if (m_hwnd) di->EnumDevices(DI8DEVCLASS_GAMECTRL, OnEnumDevice, &ctx, DIEDFL_ATTACHEDONLY);
		}
		for (size_t i = 0; i < direct.size();) {
			MsPadState s{};
			if (ReadDirect(direct[i], s)) { pads.push_back(s); ++i; }
			else { ReleaseDirect(direct[i]); direct.erase(direct.begin() + i); }
		}

		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_pads = pads;
		}
		Sleep(kPollMs);
	}

	for (DirectPad& p : direct) ReleaseDirect(p);
	if (di) di->Release();
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_pads.clear();
	}
	m_running = false;
}
