//============================================================
// AutoStart — PC起動時の自動起動（ユーザーごとのスタートアップ登録）
//
//   HKCU\Software\Microsoft\Windows\CurrentVersion\Run に登録する。管理者権限は要らない。
//   正はレジストリで、config には持たない（タスクマネージャーでも無効にできるため）。
//   有効＝この exe が登録されていて、タスクマネージャーで無効にされていない。
//   別の場所の exe（Debug と Release など）が登録されている時は「無効」と見なす。
//============================================================
#pragma once

namespace AutoStart
{
	bool IsEnabled();
	// 有効にする時は、タスクマネージャーでの無効も解除する。戻り値は成功したか
	bool SetEnabled(bool on);
	// 今回の起動が自動起動か（コマンドラインの --autostart）
	bool LaunchedAtStartup();
}
