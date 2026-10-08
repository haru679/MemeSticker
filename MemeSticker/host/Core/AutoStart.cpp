#include "AutoStart.h"
#include "AutoStartRules.h"
#include <windows.h>
#include <string>
#include <vector>

#pragma comment(lib, "advapi32.lib")

namespace
{
	const wchar_t* kRunKey      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
	const wchar_t* kApprovedKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
	const wchar_t* kValueName   = L"MemeSticker";

	std::wstring ExePath() {
		wchar_t buf[MAX_PATH] = {};
		GetModuleFileNameW(nullptr, buf, MAX_PATH);
		return buf;
	}

	bool ReadValue(const wchar_t* key, std::vector<unsigned char>& out) {
		DWORD size = 0;
		if (RegGetValueW(HKEY_CURRENT_USER, key, kValueName, RRF_RT_ANY, nullptr, nullptr, &size) != ERROR_SUCCESS)
			return false;
		out.resize(size);
		if (size == 0) return true;
		return RegGetValueW(HKEY_CURRENT_USER, key, kValueName, RRF_RT_ANY, nullptr, out.data(), &size) == ERROR_SUCCESS;
	}

	void DeleteValue(const wchar_t* key) {
		RegDeleteKeyValueW(HKEY_CURRENT_USER, key, kValueName);   // 無くても構わない
	}
}

bool AutoStart::IsEnabled()
{
	std::vector<unsigned char> run;
	if (!ReadValue(kRunKey, run) || run.size() < sizeof(wchar_t)) return false;
	const std::wstring command((const wchar_t*)run.data(), wcsnlen((const wchar_t*)run.data(), run.size() / sizeof(wchar_t)));
	if (!AutoStartRules::PointsTo(command, ExePath())) return false;

	std::vector<unsigned char> approved;
	if (ReadValue(kApprovedKey, approved) && AutoStartRules::DisabledByUser(approved.data(), approved.size()))
		return false;
	return true;
}

bool AutoStart::SetEnabled(bool on)
{
	if (!on) {
		DeleteValue(kRunKey);
		return true;
	}
	const std::wstring command = AutoStartRules::Command(ExePath());
	const LSTATUS r = RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kValueName, REG_SZ,
		command.c_str(), (DWORD)((command.size() + 1) * sizeof(wchar_t)));
	if (r != ERROR_SUCCESS) return false;
	DeleteValue(kApprovedKey);   // タスクマネージャーで無効にされていたら、その印を消す
	return true;
}

bool AutoStart::LaunchedAtStartup()
{
	return AutoStartRules::HasArg(GetCommandLineW());
}
