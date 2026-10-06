//============================================================
// HostLayout — 基盤の画面（状態表示・通知）の置き場所の記録と保存
//
//   位置は Anchor（9方向の基準点）と、そこからのずらし量で持つ。
//   ドラッグを離した時に、基盤が AnchorSnap.h で基準を選び直してから記録する。
//   保存先は config/_host/layout.json。離した時にすぐ書く
//   （ウィンドウの位置と同じ扱い。設定画面の Save・破棄とは別）。
//============================================================
#pragma once
#include <windows.h>
#include <string>
#include "Placement.h"
#include "ConfigPaths.h"
#include "Json.h"
#include "JsonWriter.h"

struct PanelPosition
{
	bool   custom = false;           // false = 既定の位置（呼ぶ側が決める）
	Anchor anchor = Anchor::TopLeft;
	int    offX = 0;
	int    offY = 0;
};

//------------------------------------------------------------
// 基盤の画面の置き場所一式（config/_host/layout.json）
//------------------------------------------------------------
struct HostLayout
{
	PanelPosition status;   // 状態表示
	PanelPosition notify;   // 通知

	void Load(const std::wstring& configDir) {
		*this = HostLayout();
		std::string text;
		if (!ConfigReadText(ConfigFilePath(configDir, kHostConfigName, L"layout.json"), text)) return;
		Json j;
		j.Parse(text);
		Read(j, "status", status);
		Read(j, "notify", notify);
	}

	// 両方とも既定ならファイルを消す（手で消したのと同じ状態に揃える）
	void Save(const std::wstring& configDir) const {
		const std::wstring path = ConfigFilePath(configDir, kHostConfigName, L"layout.json");
		if (!status.custom && !notify.custom) { DeleteFileW(path.c_str()); return; }
		ConfigEnsureOwnerDir(configDir, kHostConfigName);
		JsonWriter w;
		w.BeginObject();
		Write(w, "status", status);
		Write(w, "notify", notify);
		w.EndObject();
		ConfigWriteText(path, w.Result());
	}

private:
	static void Read(const Json& j, const std::string& key, PanelPosition& p) {
		if (!j.Has(key + ".anchor")) return;
		const int a = j.GetInt(key + ".anchor", 0);
		if (a < (int)Anchor::TopLeft || a > (int)Anchor::BottomRight) return;   // 壊れた値は既定のまま
		p.custom = true;
		p.anchor = (Anchor)a;
		p.offX = j.GetInt(key + ".x", 0);
		p.offY = j.GetInt(key + ".y", 0);
	}
	static void Write(JsonWriter& w, const char* key, const PanelPosition& p) {
		if (!p.custom) return;
		w.BeginObject(key);
		w.Int("anchor", (int)p.anchor);
		w.Int("x", p.offX);
		w.Int("y", p.offY);
		w.EndObject();
	}
};
