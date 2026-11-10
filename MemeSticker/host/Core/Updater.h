//============================================================
// Updater — 新しい版の zip で入れ替える（更新）・user\ を書き出す／読み込む（引き継ぎ）
//
//   どれも「呼んだら終わるまで戻らない」関数にしてある。重い物（zip を調べる・展開する・
//   書き出す）は、画面（UpdatePanel）が別の作業（スレッド）で呼ぶ。基盤のループは
//   PC 全体のマウス・キーの見張りも回すので、止めると PC ごと固まるため。
//
//   更新の流れ：
//     Analyze … zip の中身と今のファイルを1つずつ比べて、違う物だけを選ぶ（版の番号ではなく
//               中身で比べる。番号を上げ忘れたパッチも届くように）
//     Stage   … 違う物を _update_new\ に出す（重い。別の作業で）
//     Swap    … 今の物を _update_old\ へ移し、_update_new\ の物を置く（名前の付け替えだけ。速い）。
//               動いている exe・DLL も、名前の付け替えはできる。途中で失敗したら全部元に戻す
//     基盤の物が変わった時は、呼ぶ側が新しい exe を起動して自分を閉じる。
//     プラグインの物だけなら、呼ぶ側がそのプラグインを外してから Swap し、読み直す（再起動しない）
//     _update_old\ は次の起動で消す（動いている間は exe・DLL を消せないため）。
//
//   引き継ぎの流れ：
//     Export          … user\ を丸ごと zip に（transfer.json を添える）
//     AnalyzeTransfer … zip の中の持ち主（基盤・各プラグイン）と大きさを並べる
//     Import          … 今の user\ を backup\ に書き出してから、選んだ持ち主の分だけ置き換える
//
//   ファイルの操作は std::filesystem だけで行い、Windows に依存しない（テストできる）。
//============================================================
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace Updater {

	// 今入っている物（呼ぶ側が PluginManager から集める）
	struct Installed {
		std::string hostVersion;
		struct Plugin { std::string name, displayName, version, folder; };   // folder は plugins\ の下の名前
		std::vector<Plugin> plugins;
	};

	struct PluginRow {
		enum State { kSame, kChanged, kAdded };
		std::string folder, name, displayName, oldVersion, newVersion;
		State state = kSame;
		bool versionNotRaised = false;   // 中身は変わったのに版の番号が同じ
		std::vector<std::string> contentTags;   // 入る側の plugin.json の中身の注意（入れる前に見せる）
	};

	struct Analysis {
		bool ok = false;
		std::string error;
		std::filesystem::path zip;
		std::string zipName;
		bool full = false;                // 基盤の全部入り（false＝プラグイン1つ）
		std::string oldVersion, newVersion;
		bool hostChanged = false;         // 基盤の物（exe・assets…）が変わる＝再起動が要る
		bool older = false;               // 今より古い基盤の版
		bool majorDiffers = false;        // 基盤の大きい版が変わる（入っていないプラグインは動かなくなる）
		bool hostVersionNotRaised = false;
		std::vector<PluginRow> plugins;   // 変わる物を先に
		struct File { unsigned index = 0; std::string target; uint64_t size = 0; };
		std::vector<File> files;          // 置き換える物（exe のフォルダからの相対・'/' 区切り）
		uint64_t bytes = 0;
		// 変わるプラグインのフォルダ（外して読み直す物）
		std::vector<std::string> ChangedFolders() const;
	};

	Analysis Analyze(const std::filesystem::path& zip, const std::filesystem::path& exeDir, const Installed& now);

	// 進み具合（Stage・Import・Export が数える。画面が読む）
	struct Progress {
		std::atomic<int> done{ 0 };
		std::atomic<int> total{ 0 };
	};

	bool Stage(const Analysis& a, const std::filesystem::path& exeDir, Progress* progress, std::string& error);
	bool Swap(const Analysis& a, const std::filesystem::path& exeDir, std::string& error);

	// 前の更新の残り（_update_old・_update_new）を消す。起動した時に呼ぶ
	void CleanupLeftovers(const std::filesystem::path& exeDir);

	//--- 引き継ぎ ------------------------------------------------------------
	bool Export(const std::filesystem::path& userDir, const std::filesystem::path& zip,
		const std::string& appVersion, const std::string& created, Progress* progress, std::string& error);

	struct OwnerRow {
		std::string owner;          // "_host" か プラグインの name
		std::string label;          // 画面に出す名前
		uint64_t    bytes = 0;
		bool        installed = true;   // この PC に入っているか（基盤は常に true）
	};
	struct TransferAnalysis {
		bool ok = false;
		std::string error;
		std::filesystem::path zip;
		std::string zipName, version, created;
		std::vector<OwnerRow> owners;   // 基盤を先頭に
	};
	TransferAnalysis AnalyzeTransfer(const std::filesystem::path& zip, const Installed& now);

	// 選んだ持ち主の分だけ置き換える。先に今の user\ を backupZip に書き出す（失敗したら何もしない）
	bool Import(const TransferAnalysis& a, const std::set<std::string>& owners,
		const std::filesystem::path& userDir, const std::filesystem::path& backupZip,
		const std::string& appVersion, const std::string& created, Progress* progress, std::string& error);
}
