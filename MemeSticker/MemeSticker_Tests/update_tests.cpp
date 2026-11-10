#include "gtest/gtest.h"
#include "UpdateCore.h"
#include "Updater.h"
#include "ZipFile.h"
#include <chrono>
#include <fstream>

// 更新と引き継ぎ。要件は
//   ・zip の中の名前で、exe のフォルダの外や user\ に書かせない
//   ・中身で比べて、違う物だけを入れ替える（基盤の物が変わったかで、再起動が要るか決まる）
//   ・入れ替えの途中で失敗したら、全部元に戻す
//   ・引き継ぎは、選んだ持ち主の分だけ置き換え、先に今の物を残す

namespace fs = std::filesystem;
using namespace UpdateCore;

namespace {
	// テストごとの作業フォルダ（終わったら消す）
	struct TempDir {
		fs::path path;
		TempDir() {
			const auto t = std::chrono::steady_clock::now().time_since_epoch().count();
			path = fs::temp_directory_path() / ("ms_update_test_" + std::to_string(t));
			fs::create_directories(path);
		}
		~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
	};

	void WriteFile(const fs::path& p, const std::string& text) {
		fs::create_directories(p.parent_path());
		std::ofstream f(p, std::ios::binary);
		f << text;
	}
	std::string ReadFile(const fs::path& p) {
		std::ifstream f(p, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
	}

	// zip を作る（名前 → 中身）
	void MakeZip(const fs::path& zip, const std::vector<std::pair<std::string, std::string>>& files) {
		ZipWriter w;
		ASSERT_TRUE(w.Create(zip));
		for (const auto& [name, text] : files) ASSERT_TRUE(w.AddText(name, text));
		ASSERT_TRUE(w.Finish());
	}

	const char* kRelease =
		"{ \"app\": \"MemeSticker\", \"version\": \"1.6.0\", \"plugins\": [ { \"name\": \"DataDiver\", \"version\": \"0.2.0\" } ] }";

	// 今入っている物：基盤 1.5.0、DataDiver 0.1.0、ShieldGuard 0.3.0
	Updater::Installed Installed() {
		Updater::Installed now;
		now.hostVersion = "1.5.0";
		now.plugins.push_back({ "DataDiver", "DataDiver", "0.1.0", "DataDiver" });
		now.plugins.push_back({ "ShieldGuard", "シールド", "0.3.0", "ShieldGuard" });
		return now;
	}
	void MakeExeDir(const fs::path& d) {
		WriteFile(d / "MemeSticker.exe", "exe-1.5.0");
		WriteFile(d / "plugins/DataDiver/DataDiver.dll", "dd-0.1.0");
		WriteFile(d / "plugins/DataDiver/plugin.json", "{ \"name\": \"DataDiver\", \"version\": \"0.1.0\" }");
		WriteFile(d / "plugins/ShieldGuard/ShieldGuard.dll", "sg");
		WriteFile(d / "plugins/ShieldGuard/plugin.json", "{ \"name\": \"ShieldGuard\", \"displayName\": \"シールド\", \"version\": \"0.3.0\" }");
		WriteFile(d / "user/data/DataDiver/saves/slot1.json", "my-save");
	}
}

TEST(UpdateCore, NormalizeRejectsEscapes) {
	std::string out;
	EXPECT_TRUE(Normalize("a\\b/c.txt", out));
	EXPECT_EQ(out, "a/b/c.txt");
	EXPECT_TRUE(Normalize("plugins/", out));
	EXPECT_EQ(out, "plugins");
	EXPECT_FALSE(Normalize("../evil.dll", out));
	EXPECT_FALSE(Normalize("a/../../evil.dll", out));
	EXPECT_FALSE(Normalize("/abs.txt", out));
	EXPECT_FALSE(Normalize("C:/Windows/x.dll", out));
	EXPECT_FALSE(Normalize("a//b", out));
	EXPECT_FALSE(Normalize("./a", out));
	EXPECT_FALSE(Normalize("", out));
}

TEST(UpdateCore, FindRootPrefersRelease) {
	// 全部入り：中のプラグインの plugin.json より release.json
	Root r = FindRoot({ "MemeSticker/release.json", "MemeSticker/MemeSticker.exe", "MemeSticker/plugins/A/plugin.json" });
	EXPECT_EQ(r.kind, kFull);
	EXPECT_EQ(r.prefix, "MemeSticker/");
	// プラグイン1つ（直下）
	r = FindRoot({ "plugin.json", "A.dll" });
	EXPECT_EQ(r.kind, kPlugin);
	EXPECT_EQ(r.prefix, "");
	// 深すぎる所は根にしない
	r = FindRoot({ "a/b/plugin.json" });
	EXPECT_EQ(r.kind, kNone);
}

TEST(UpdateCore, ProtectedAndPluginFolder) {
	EXPECT_TRUE(IsProtected("user/config/_host/config.json"));
	EXPECT_TRUE(IsProtected("User/data/x"));
	EXPECT_TRUE(IsProtected("config/_host/hotkey.json"));
	EXPECT_TRUE(IsProtected("_update_old/MemeSticker.exe"));
	EXPECT_TRUE(IsProtected("release.json"));
	EXPECT_FALSE(IsProtected("plugins/DataDiver/DataDiver.dll"));
	EXPECT_EQ(PluginFolderOf("plugins/DataDiver/assets/a.png"), "DataDiver");
	EXPECT_EQ(PluginFolderOf("Plugins/X/x.dll"), "X");
	EXPECT_EQ(PluginFolderOf("plugins/readme.txt"), "");
	EXPECT_EQ(PluginFolderOf("MemeSticker.exe"), "");
}

TEST(UpdateCore, CompareVersionIsNumeric) {
	EXPECT_LT(CompareVersion("1.9.0", "1.10.0"), 0);
	EXPECT_GT(CompareVersion("2.0", "1.99.99"), 0);
	EXPECT_EQ(CompareVersion("1.5", "1.5.0"), 0);
	EXPECT_EQ(MajorOf("1.6.0"), 1);
}

TEST(UpdateCore, TransferOwner) {
	EXPECT_EQ(TransferOwnerOf("user/config/_host/hotkey.json"), "_host");
	EXPECT_EQ(TransferOwnerOf("user/data/StickerPlugin/stickers/cat/cat.png"), "StickerPlugin");
	EXPECT_EQ(TransferOwnerOf("user/config/host_hotkey.json"), "");   // 持ち主のフォルダの外
	EXPECT_EQ(TransferOwnerOf("plugins/x/y"), "");
}

// 全部入り：変わった物だけ選ばれ、user\ は入っていても触らない。基盤の物が変われば再起動
TEST(Updater, AnalyzeFullPackage) {
	TempDir t;
	const fs::path exe = t.path / "app";
	MakeExeDir(exe);
	const fs::path zip = t.path / "MemeSticker_1.6.0.zip";
	MakeZip(zip, {
		{ "MemeSticker/release.json", kRelease },
		{ "MemeSticker/MemeSticker.exe", "exe-1.6.0" },
		{ "MemeSticker/plugins/DataDiver/DataDiver.dll", "dd-0.2.0" },
		{ "MemeSticker/plugins/DataDiver/plugin.json", "{ \"name\": \"DataDiver\", \"version\": \"0.2.0\" }" },
		{ "MemeSticker/plugins/ShieldGuard/ShieldGuard.dll", "sg" },
		{ "MemeSticker/plugins/ShieldGuard/plugin.json", "{ \"name\": \"ShieldGuard\", \"displayName\": \"シールド\", \"version\": \"0.3.0\" }" },
		{ "MemeSticker/plugins/NewGame/NewGame.dll", "new" },
		{ "MemeSticker/plugins/NewGame/plugin.json", "{ \"name\": \"NewGame\", \"version\": \"1.0.0\" }" },
		{ "MemeSticker/user/data/DataDiver/saves/slot1.json", "someone-else" },
	});
	const Updater::Analysis a = Updater::Analyze(zip, exe, Installed());
	ASSERT_TRUE(a.ok) << a.error;
	EXPECT_TRUE(a.full);
	EXPECT_EQ(a.oldVersion, "1.5.0");
	EXPECT_EQ(a.newVersion, "1.6.0");
	EXPECT_TRUE(a.hostChanged);
	EXPECT_FALSE(a.older);
	for (const auto& f : a.files) EXPECT_FALSE(IsProtected(f.target)) << f.target;
	// exe・DataDiver の2つ・NewGame の2つ（シールドは同じ）
	EXPECT_EQ(a.files.size(), 5u);
	ASSERT_EQ(a.plugins.size(), 3u);
	EXPECT_EQ(a.plugins[0].state, Updater::PluginRow::kChanged);   // 変わる物が先
	EXPECT_EQ(a.plugins.back().state, Updater::PluginRow::kSame);
	EXPECT_EQ(a.plugins.back().displayName, "シールド");
	bool added = false;
	for (const auto& p : a.plugins) if (p.name == "NewGame") added = p.state == Updater::PluginRow::kAdded;
	EXPECT_TRUE(added);
}

// プラグインだけ変わった：再起動しない。版の番号を上げ忘れたら分かる
TEST(Updater, AnalyzePluginOnlyChange) {
	TempDir t;
	const fs::path exe = t.path / "app";
	MakeExeDir(exe);
	const fs::path zip = t.path / "u.zip";
	MakeZip(zip, {
		{ "release.json", "{ \"app\": \"MemeSticker\", \"version\": \"1.5.0\" }" },
		{ "MemeSticker.exe", "exe-1.5.0" },
		{ "plugins/DataDiver/DataDiver.dll", "dd-fixed" },
		{ "plugins/DataDiver/plugin.json", "{ \"name\": \"DataDiver\", \"version\": \"0.1.0\" }" },
	});
	const Updater::Analysis a = Updater::Analyze(zip, exe, Installed());
	ASSERT_TRUE(a.ok) << a.error;
	EXPECT_FALSE(a.hostChanged);
	ASSERT_EQ(a.files.size(), 1u);
	EXPECT_EQ(a.files[0].target, "plugins/DataDiver/DataDiver.dll");
	ASSERT_EQ(a.ChangedFolders().size(), 1u);
	ASSERT_FALSE(a.plugins.empty());
	EXPECT_TRUE(a.plugins[0].versionNotRaised);
}

// プラグイン1つの zip：入っているフォルダへ置く
TEST(Updater, AnalyzeSinglePluginZip) {
	TempDir t;
	const fs::path exe = t.path / "app";
	MakeExeDir(exe);
	const fs::path zip = t.path / "dd.zip";
	MakeZip(zip, {
		{ "DataDiver/plugin.json", "{ \"name\": \"DataDiver\", \"version\": \"0.2.0\" }" },
		{ "DataDiver/DataDiver.dll", "dd-0.2.0" },
	});
	const Updater::Analysis a = Updater::Analyze(zip, exe, Installed());
	ASSERT_TRUE(a.ok) << a.error;
	EXPECT_FALSE(a.full);
	EXPECT_FALSE(a.hostChanged);
	ASSERT_EQ(a.files.size(), 2u);
	for (const auto& f : a.files) EXPECT_EQ(PluginFolderOf(f.target), "DataDiver");
}

// 入る側の plugin.json の中身の注意を、入れる前に見せられるように拾う
TEST(Updater, AnalyzeReadsContentTags) {
	TempDir t;
	const fs::path exe = t.path / "app";
	MakeExeDir(exe);
	const fs::path zip = t.path / "horror.zip";
	MakeZip(zip, {
		{ "Horror/plugin.json", "{ \"name\": \"Horror\", \"version\": \"0.1.0\", \"contentTags\": [\"Violence\", \"intense\"] }" },
		{ "Horror/Horror.dll", "h" },
	});
	const Updater::Analysis a = Updater::Analyze(zip, exe, Installed());
	ASSERT_TRUE(a.ok) << a.error;
	ASSERT_EQ(a.plugins.size(), 1u);
	EXPECT_EQ(a.plugins[0].state, Updater::PluginRow::kAdded);
	ASSERT_EQ(a.plugins[0].contentTags.size(), 2u);
	EXPECT_EQ(a.plugins[0].contentTags[0], "violence");
	EXPECT_EQ(a.plugins[0].contentTags[1], "intense");
}

TEST(Updater, RejectsUnsafeOrForeignZip) {
	TempDir t;
	const fs::path exe = t.path / "app";
	MakeExeDir(exe);
	const fs::path evil = t.path / "evil.zip";
	MakeZip(evil, { { "release.json", kRelease }, { "../outside.dll", "x" } });
	EXPECT_FALSE(Updater::Analyze(evil, exe, Installed()).ok);
	const fs::path other = t.path / "other.zip";
	MakeZip(other, { { "readme.txt", "hello" } });
	EXPECT_FALSE(Updater::Analyze(other, exe, Installed()).ok);
	EXPECT_FALSE(Updater::Analyze(t.path / "missing.zip", exe, Installed()).ok);
}

TEST(Updater, StageAndSwapKeepUserData) {
	TempDir t;
	const fs::path exe = t.path / "app";
	MakeExeDir(exe);
	const fs::path zip = t.path / "u.zip";
	MakeZip(zip, {
		{ "MemeSticker/release.json", kRelease },
		{ "MemeSticker/MemeSticker.exe", "exe-1.6.0" },
		{ "MemeSticker/plugins/DataDiver/DataDiver.dll", "dd-0.2.0" },
	});
	const Updater::Analysis a = Updater::Analyze(zip, exe, Installed());
	ASSERT_TRUE(a.ok) << a.error;
	std::string err;
	Updater::Progress pr;
	ASSERT_TRUE(Updater::Stage(a, exe, &pr, err)) << err;
	EXPECT_EQ(pr.done.load(), pr.total.load());
	ASSERT_TRUE(Updater::Swap(a, exe, err)) << err;
	EXPECT_EQ(ReadFile(exe / "MemeSticker.exe"), "exe-1.6.0");
	EXPECT_EQ(ReadFile(exe / "plugins/DataDiver/DataDiver.dll"), "dd-0.2.0");
	EXPECT_EQ(ReadFile(exe / "_update_old/MemeSticker.exe"), "exe-1.5.0");   // 次の起動で消す
	EXPECT_EQ(ReadFile(exe / "user/data/DataDiver/saves/slot1.json"), "my-save");
	Updater::CleanupLeftovers(exe);
	EXPECT_FALSE(fs::exists(exe / "_update_old"));
	EXPECT_FALSE(fs::exists(exe / "_update_new"));
}

// 入れ替えの途中で失敗したら、入れ替えた分も元に戻す
TEST(Updater, SwapRollsBackOnFailure) {
	TempDir t;
	const fs::path exe = t.path / "app";
	MakeExeDir(exe);
	const fs::path zip = t.path / "u.zip";
	MakeZip(zip, {
		{ "release.json", kRelease },
		{ "MemeSticker.exe", "exe-1.6.0" },
		{ "plugins/DataDiver/DataDiver.dll", "dd-0.2.0" },
	});
	const Updater::Analysis a = Updater::Analyze(zip, exe, Installed());
	ASSERT_TRUE(a.ok) << a.error;
	ASSERT_EQ(a.files.size(), 2u);
	std::string err;
	ASSERT_TRUE(Updater::Stage(a, exe, nullptr, err)) << err;
	// 2つ目の出した物を消して、途中で失敗させる
	fs::remove(exe / "_update_new" / fs::path(a.files[1].target));
	EXPECT_FALSE(Updater::Swap(a, exe, err));
	EXPECT_FALSE(err.empty());
	EXPECT_EQ(ReadFile(exe / "MemeSticker.exe"), "exe-1.5.0");
	EXPECT_EQ(ReadFile(exe / "plugins/DataDiver/DataDiver.dll"), "dd-0.1.0");
}

// 引き継ぎ：書き出し → 選んだ持ち主だけ読み込み。日本語の名前も通る。先に今の物を残す
TEST(Updater, TransferRoundTrip) {
	TempDir t;
	const fs::path oldPc = t.path / "old" / "user";
	WriteFile(oldPc / "config/_host/hotkey.json", "old-keys");
	WriteFile(oldPc / ZipPathFromUtf8("data/StickerPlugin/stickers/ねこ/ねこ.png"), "cat-png");
	WriteFile(oldPc / "data/DataDiver/saves/slot1.json", "old-save");
	WriteFile(oldPc / "data/WordShot/x.json", "ws");
	const fs::path zip = t.path / ZipPathFromUtf8("MemeSticker_引き継ぎ.zip");
	std::string err;
	Updater::Progress pr;
	ASSERT_TRUE(Updater::Export(oldPc, zip, "1.5.0", "2026-11-10 21:30", &pr, err)) << err;
	EXPECT_EQ(pr.total.load(), 4);

	const fs::path newPc = t.path / "new" / "user";
	WriteFile(newPc / "config/_host/hotkey.json", "new-keys");
	WriteFile(newPc / "data/DataDiver/saves/slot1.json", "new-save");
	WriteFile(newPc / "data/StickerPlugin/state.json", "stale");

	Updater::Installed now = Installed();
	now.plugins.push_back({ "StickerPlugin", "ステッカー", "1.0.0", "StickerPlugin" });
	const Updater::TransferAnalysis a = Updater::AnalyzeTransfer(zip, now);
	ASSERT_TRUE(a.ok) << a.error;
	EXPECT_EQ(a.created, "2026-11-10 21:30");
	ASSERT_EQ(a.owners.size(), 4u);
	EXPECT_EQ(a.owners[0].owner, "_host");
	EXPECT_FALSE(a.owners.back().installed);   // WordShot はこの PC に無い（後ろ）
	EXPECT_EQ(a.owners.back().owner, "WordShot");

	const fs::path backup = t.path / "new" / "backup" / "user_test.zip";
	ASSERT_TRUE(Updater::Import(a, { "_host", "StickerPlugin" }, newPc, backup, "1.5.0", "now", nullptr, err)) << err;
	EXPECT_EQ(ReadFile(newPc / "config/_host/hotkey.json"), "old-keys");
	EXPECT_EQ(ReadFile(newPc / ZipPathFromUtf8("data/StickerPlugin/stickers/ねこ/ねこ.png")), "cat-png");
	EXPECT_FALSE(fs::exists(newPc / "data/StickerPlugin/state.json"));   // 置き換え（混ぜない）
	EXPECT_EQ(ReadFile(newPc / "data/DataDiver/saves/slot1.json"), "new-save");   // 選ばなかった物は残る
	EXPECT_FALSE(fs::exists(newPc / "data/WordShot"));
	EXPECT_TRUE(fs::exists(backup));
}

TEST(Updater, TransferRejectsOtherZip) {
	TempDir t;
	const fs::path zip = t.path / "x.zip";
	MakeZip(zip, { { "user/config/_host/hotkey.json", "keys" } });   // transfer.json が無い
	EXPECT_FALSE(Updater::AnalyzeTransfer(zip, Installed()).ok);
}
