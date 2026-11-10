//============================================================
// UpdatePanel — 更新と引き継ぎの画面（確認・進み具合・失敗）
//
//   入口はランチャーの「更新…」と、設定の「更新」「引き継ぎ：書き出す／読み込む」。
//   zip を選ぶのは main（ファイルの窓は基盤の窓を持ち主にして出すため）。ここは選ばれた後を受け持つ。
//
//   更新：調べる → 何が何に変わるかを見せる → 入れ替える
//     ・基盤の物が変わる時：入れ替えて、新しい exe を起動し、自分を閉じる（再起動）
//     ・プラグインの物だけの時：そのプラグインだけ外して入れ替え、読み直す（再起動しない）。
//       動いていた物はもう一度起動する
//   引き継ぎ：書き出す（画面は出さず、終わったら通知）／読み込む（中身を見せて選ばせ、
//     全プラグインを止めてから置き換えて再起動。今の物は backup\ に残す）
//
//   重い物（zip を調べる・出す・書き出す）は別の作業（スレッド）で行う。基盤のループは
//   PC 全体のマウス・キーの見張りも回すので、止めると PC ごと固まるため。
//   色はUIの方針どおり：灰色が基本、変わる物は白、変わらない物は薄く、追加＝青、注意＝橙、だめ＝赤。
//============================================================
#pragma once
#include <windows.h>
#include <atomic>
#include <functional>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "UiWidgets.h"
#include "Updater.h"

class SurfaceManager;
class PluginManager;
class InputState;

class UpdatePanel
{
public:
	struct Hooks {
		std::function<void(const std::string&)> notify;   // 通知を出す
		std::function<void()> reloadPlugins;               // plugins フォルダを読み直す
		std::function<void(const std::wstring& args)> restart;   // 新しい exe を起動して自分を閉じる
		std::function<void()> wake;                        // ループを起こす（別の作業から呼ぶ）
	};

	~UpdatePanel();
	void Create(SurfaceManager& surfaces, PluginManager& plugins, InputState& input,
		const int& cursorX, const int& cursorY, const std::wstring& exeDir, const std::string& appVersion,
		Hooks hooks);

	// 何かをしている途中か（その間は新しく始めない）
	bool IsBusy() const { return m_state != kHidden; }

	void OpenUpdate(const std::wstring& zip);
	void OpenImport(const std::wstring& zip);
	void StartExport(const std::wstring& zip);

	bool Update();   // 毎フレーム。戻り値は再描画が要るか

private:
	enum State {
		kHidden,
		kUpdAnalyzing, kUpdPlan, kUpdStaging,
		kImpAnalyzing, kImpPlan, kImporting,
		kExporting,      // 画面は出さない
		kError,
	};

	void Show(State s);
	void Hide();
	void Fail(const std::string& message);
	void Layout();            // 中身に合わせて高さを変える
	Updater::Installed Installed() const;
	void RunJob(std::function<void()> job);   // 別の作業で動かす
	bool JobFinished();                         // 終わっていたら片付けて true
	void FinishUpdate();      // 出し終えた後（ループで）
	void ApplyPluginOnly();
	void Draw(const DrawContext* dc);
	int  HitTest(const HitTestContext*) { return (m_state != kHidden && m_state != kExporting) ? 1 : 0; }
	static std::string NowText(bool forFile);

	SurfaceManager* m_surfaces = nullptr;
	PluginManager*  m_plugins = nullptr;
	InputState*     m_input = nullptr;
	const int*      m_cursorX = nullptr;
	const int*      m_cursorY = nullptr;
	std::wstring    m_exeDir;
	std::string     m_appVersion;
	Hooks           m_hooks;
	int             m_surfaceId = 0;
	UiStyle         m_style;
	bool            m_dirty = false;

	State m_state = kHidden;
	std::string m_error;

	// 別の作業
	std::thread m_job;
	std::atomic<bool> m_jobDone{ false };
	Updater::Progress m_progress;
	int m_shownDone = -1;
	bool m_jobOk = false;
	std::string m_jobError;

	Updater::Analysis m_upd;
	Updater::TransferAnalysis m_imp;
	std::vector<bool> m_checked;           // 読み込む持ち主（m_imp.owners と同じ並び）
	std::vector<std::string> m_wasRunning; // 読み込みで止めた物（失敗したら起動し直す）
	std::wstring m_exportZip;

	// 部品
	UiButton m_btnClose, m_btnCancel, m_btnOk;
	std::vector<UiButton> m_btnCheck;
	int m_width = 480, m_height = 300;
	int m_rowsTop = 0, m_visibleRows = 0;
};
